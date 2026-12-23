#include "syncserver.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QMetaObject>
#include <QPointer>
#include <QTcpSocket>

namespace sn {

static constexpr qint64 kMaxMessage = 300ll * 1024 * 1024;
static constexpr qint64 kBeforeHello = 1024 * 1024; // all a stranger may send
static constexpr qint64 kBacklog = 256 * 1024;      // the next message waits until the socket has drained to this

static QByteArray compact(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
static QByteArray array(const QList<QByteArray> &parts) { return '[' + parts.join(',') + ']'; }

// A "batch" or "changes" message put together from records that are already text.
static QByteArray records(const char *type, const QList<QByteArray> &items, const QList<QByteArray> &docs,
                          const QList<QByteArray> &files, qint64 rev = -1) {
    QByteArray m = "{\"t\":\"" + QByteArray(type) + "\",\"items\":" + array(items) + ",\"docs\":" + array(docs)
                   + ",\"files\":" + array(files);
    if (rev >= 0) m += ",\"rev\":" + QByteArray::number(rev);
    return m + '}';
}

SyncServer::SyncServer(Library *lib, QObject *parent)
    : QObject(parent), m_lib(lib), m_ws(QStringLiteral("Shadow Note"), QWebSocketServer::NonSecureMode) {
    m_worker.setMaxThreadCount(1);
    connect(&m_tcp, &QTcpServer::newConnection, this, &SyncServer::onTcp);
    connect(&m_ws, &QWebSocketServer::newConnection, this, &SyncServer::onSocket);

    // names and order go out at once; pages ~4 s after writing stops
    m_itemTimer.setSingleShot(true);
    m_itemTimer.setInterval(250);
    m_docTimer.setSingleShot(true);
    m_docTimer.setInterval(4000);
    connect(&m_itemTimer, &QTimer::timeout, this, &SyncServer::broadcastPending);
    connect(&m_docTimer, &QTimer::timeout, this, &SyncServer::broadcastPending);
    connect(lib, &Library::localChanged, this, [this](Kind k, const QString &id) {
        if (k == Kind::Item) { m_items.insert(id); if (!m_itemTimer.isActive()) m_itemTimer.start(); }
        else { m_docs.insert(id); m_docTimer.start(); }
    });
    connect(lib, &Library::localFile, this, [this](const QString &id) {
        m_files.insert(id);
        m_itemTimer.start();
    });

    m_ping.setInterval(30000);
    connect(&m_ping, &QTimer::timeout, this, [this] {
        const auto sockets = m_peers.keys();
        for (QWebSocket *ws : sockets) {
            auto it = m_peers.find(ws);
            if (it == m_peers.end()) continue;
            if (!it->alive) { ws->abort(); continue; }
            it->alive = false;
            ws->ping();
        }
    });
}

SyncServer::~SyncServer() {
    m_worker.waitForDone();
    stop();
}

bool SyncServer::start(quint16 port) {
    stop();
    if (!m_tcp.listen(QHostAddress::AnyIPv4, port)) {
        m_error = m_tcp.errorString();
        return false;
    }
    m_error.clear();
    m_ping.start();
    return true;
}

void SyncServer::stop() {
    m_ping.stop();
    disconnectAll();
    m_tcp.close();
}

void SyncServer::disconnectAll() {
    const auto sockets = m_peers.keys();
    for (QWebSocket *ws : sockets) ws->abort();
}

QStringList SyncServer::devices() const {
    QStringList out;
    for (const Peer &p : m_peers)
        if (p.authed) out << p.dev;
    return out;
}

QStringList SyncServer::addresses() {
    QStringList out;
    const auto all = QNetworkInterface::allAddresses();
    for (const QHostAddress &a : all)
        if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback() && !a.isLinkLocal())
            out << a.toString();
    return out;
}

// A plain GET gets the status page; a WebSocket upgrade is handed to the WebSocket server.
// The request is only peeked at, so the handshake is still there to be read.
void SyncServer::onTcp() {
    while (QTcpSocket *s = m_tcp.nextPendingConnection()) {
        auto decide = [this, s] {
            const QByteArray head = s->peek(16384);
            if (!head.contains("\r\n\r\n")) {
                if (head.size() >= 16384) s->abort();
                return;
            }
            QObject::disconnect(s, &QTcpSocket::readyRead, this, nullptr);
            s->setProperty("decided", true);
            if (head.toLower().contains("upgrade: websocket")) {
                QObject::disconnect(s, &QTcpSocket::disconnected, s, nullptr); // the WebSocket owns it now
                m_ws.handleConnection(s);
                emit s->readyRead();
            } else {
                s->readAll();
                const QByteArray body = statusPage();
                s->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                         "Access-Control-Allow-Origin: *\r\nConnection: close\r\nContent-Length: "
                         + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                s->disconnectFromHost();
            }
        };
        connect(s, &QTcpSocket::readyRead, this, decide);
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        // connections that never send a request are dropped
        QTimer::singleShot(10000, s, [s] { if (!s->property("decided").toBool()) s->abort(); });
    }
}

void SyncServer::onSocket() {
    while (QWebSocket *ws = m_ws.nextPendingConnection()) {
        ws->setMaxAllowedIncomingFrameSize(kBeforeHello);
        ws->setMaxAllowedIncomingMessageSize(kBeforeHello);
        m_peers.insert(ws, {});
        connect(ws, &QWebSocket::textMessageReceived, this, [this, ws](const QString &t) { onMessage(ws, t); });
        connect(ws, &QWebSocket::binaryMessageReceived, this,
                [this, ws](const QByteArray &b) { onMessage(ws, QString::fromUtf8(b)); });
        connect(ws, &QWebSocket::pong, this, [this, ws] {
            auto it = m_peers.find(ws);
            if (it != m_peers.end()) it->alive = true;
        });
        connect(ws, &QWebSocket::bytesWritten, this, [this, ws] {
            auto it = m_peers.find(ws);
            if (it == m_peers.end()) return;
            it->alive = true; // taking a large file is a sign of life: its pong waits behind the file
            pump(ws);
        });
        connect(ws, &QWebSocket::disconnected, this, [this, ws] {
            const Peer p = m_peers.take(ws);
            ws->deleteLater();
            if (p.authed) {
                emit activity(QStringLiteral("Device left (%1)").arg(p.dev));
                emit devicesChanged();
            }
        });
        // a connection that never gives the code is not kept
        QTimer::singleShot(15000, ws, [this, ws] {
            const auto it = m_peers.constFind(ws);
            if (it != m_peers.constEnd() && !it->authed) ws->abort();
        });
    }
}

// ---------------------------------------------------------------- sending

void SyncServer::post(QWebSocket *ws, const Outgoing &out) {
    auto it = m_peers.find(ws);
    if (it == m_peers.end()) return;
    it->queue << out;
    pump(ws);
}

void SyncServer::post(QWebSocket *ws, const QByteArray &message) {
    post(ws, Outgoing{[message] { return message; }});
}

// One message at a time for each device: the queue keeps their order, the socket's backlog stays small,
// and the window gets a turn between two of them.
void SyncServer::pump(QWebSocket *ws) {
    auto it = m_peers.find(ws);
    if (it == m_peers.end() || it->busy || it->queue.isEmpty() || ws->state() != QAbstractSocket::ConnectedState) return;
    if (ws->bytesToWrite() > kBacklog) return; // bytesWritten comes back here
    const Outgoing out = it->queue.takeFirst();
    it->busy = true;
    auto deliver = [this, to = QPointer<QWebSocket>(ws)](const QString &text) {
        if (!to) return;
        if (!text.isEmpty() && to->state() == QAbstractSocket::ConnectedState) to->sendTextMessage(text);
        auto p = m_peers.find(to.data());
        if (p == m_peers.end()) return;
        p->busy = false;
        if (!p->queue.isEmpty()) QTimer::singleShot(0, this, [this, to] { if (to) pump(to); });
    };
    if (!out.heavy) {
        deliver(QString::fromUtf8(out.make()));
        return;
    }
    m_worker.start([this, deliver, make = out.make] {
        const QString text = QString::fromUtf8(make());
        QMetaObject::invokeMethod(this, [deliver, text] { deliver(text); }, Qt::QueuedConnection);
    });
}

bool SyncServer::anyoneBut(QWebSocket *except) const {
    for (auto it = m_peers.constBegin(); it != m_peers.constEnd(); ++it)
        if (it.key() != except && it->authed) return true;
    return false;
}

void SyncServer::broadcast(const QByteArray &message, QWebSocket *except) {
    QList<QWebSocket *> to;
    for (auto it = m_peers.constBegin(); it != m_peers.constEnd(); ++it)
        if (it.key() != except && it->authed) to << it.key();
    for (QWebSocket *ws : std::as_const(to)) post(ws, message); // one copy of the text, shared
}

void SyncServer::sendSince(QWebSocket *ws, qint64 since) {
    const qint64 rev = m_lib->rev(); // what this answer brings the device up to
    const QStringList items = m_lib->idsChangedSince(Kind::Item, since);
    for (qsizetype i = 0; i < items.size(); i += 200) {
        post(ws, Outgoing{[this, part = items.mid(i, 200)] {
            QList<QByteArray> out;
            for (const QString &id : part) out << compact(m_lib->item(id));
            return records("batch", out, {}, {});
        }});
    }
    // pages, a few megabytes to a message
    QStringList part;
    qint64 bytes = 0;
    auto flush = [&] {
        if (part.isEmpty()) return;
        post(ws, Outgoing{[this, part] {
            QList<QByteArray> out;
            for (const QString &id : part)
                if (const QByteArray doc = m_lib->docJson(id); !doc.isEmpty()) out << doc;
            return out.isEmpty() ? QByteArray() : records("batch", {}, out, {});
        }});
        part.clear();
        bytes = 0;
    };
    for (const QString &id : m_lib->idsChangedSince(Kind::Doc, since)) {
        part << id;
        bytes += m_lib->docSize(id);
        if (bytes >= 4 * 1024 * 1024 || part.size() >= 60) flush();
    }
    flush();
    QList<QByteArray> files;
    for (const QString &id : m_lib->filesChangedSince(since)) files << compact(m_lib->fileMeta(id));
    if (!files.isEmpty()) post(ws, records("batch", {}, {}, files));
    post(ws, "{\"t\":\"welcome\",\"rev\":" + QByteArray::number(rev) + '}');
}

// ---------------------------------------------------------------- receiving

void SyncServer::onMessage(QWebSocket *ws, const QString &text) {
    QPointer<QWebSocket> from(ws);
    m_worker.start([this, from, text] {
        QJsonObject m = QJsonDocument::fromJson(text.toUtf8()).object();
        QHash<QString, QByteArray> blobs;
        QList<QByteArray> docs;
        if (m.value("t").toString() == "push") {
            QJsonArray files = m.value("files").toArray();
            for (int i = 0; i < files.size(); ++i) {
                QJsonObject f = files[i].toObject();
                if (!f.value("data").isString()) continue;
                blobs.insert(f.value("id").toString(), QByteArray::fromBase64(f.value("data").toString().toLatin1()));
                f.remove("data");
                files[i] = f;
            }
            m.insert("files", files);
            // the pages are written out as text here too: a heavy one takes a moment
            for (const QJsonValue &v : m.value("docs").toArray()) docs << compact(v.toObject());
        }
        QMetaObject::invokeMethod(this, [this, from, m, blobs, docs] { if (from) handle(from, m, blobs, docs); },
                                  Qt::QueuedConnection);
    });
}

void SyncServer::handle(QWebSocket *ws, const QJsonObject &m, const QHash<QString, QByteArray> &blobs,
                        const QList<QByteArray> &docTexts) {
    auto peer = m_peers.find(ws);
    if (peer == m_peers.end() || peer->refused) return;
    const QString t = m.value("t").toString();

    if (!peer->authed) {
        if (t == "hello" && m.value("code").toString() == m_lib->code()) {
            peer->authed = true;
            peer->dev = m.value("dev").toString("?").left(60);
            const QString dev = peer->dev;
            ws->setMaxAllowedIncomingFrameSize(kMaxMessage);
            ws->setMaxAllowedIncomingMessageSize(kMaxMessage);
            emit activity(QStringLiteral("Device connected (%1)").arg(dev));
            emit devicesChanged();
            // a `since` from before a reset of this server is larger than ours: send everything
            qint64 since = qint64(m.value("since").toDouble());
            if (since > m_lib->rev()) since = 0;
            sendSince(ws, since);
        } else {
            peer->refused = true; // one guess to a connection
            post(ws, QByteArray("{\"t\":\"error\",\"msg\":\"Wrong pairing code\"}"));
            QPointer<QWebSocket> p(ws);
            // a short wait slows down guessing
            QTimer::singleShot(1000, this, [p] { if (p) p->close(); });
        }
        return;
    }

    const QString dev = peer->dev; // sending can end the connection, and the entry with it
    if (t == "push") {
        emit aboutToReceive(); // open pages are saved first, so the newer copy wins fairly
        // announce our own changes now: the revision in the ack must not jump over them
        m_docTimer.stop();
        broadcastPending();
        QList<QByteArray> accItems, accDocs, files, newerItems, newerDocs;
        QJsonArray doneItems, doneDocs, doneFiles;
        // files first, so a page never arrives before the PDF it shows
        for (const QJsonValue &v : m.value("files").toArray()) {
            const QJsonObject f = v.toObject();
            const QString id = f.value("id").toString();
            if (!isSafeId(id) || !blobs.contains(id)) continue;
            if (m_lib->addFile(id, f.value("name").toString("file"), f.value("type").toString("application/octet-stream"),
                               blobs.value(id), false))
                files << compact(m_lib->fileMeta(id));
            if (m_lib->hasFile(id)) doneFiles << id; // acknowledged only once it is really stored
        }
        auto take = [this](Kind k, const QJsonArray &in, const QList<QByteArray> &texts, QList<QByteArray> &acc,
                           QJsonArray &done, QList<QByteArray> &newer) {
            for (qsizetype i = 0; i < in.size(); ++i) {
                const QJsonObject rec = in.at(i).toObject();
                const QString id = rec.value("id").toString();
                if (!isSafeId(id)) continue;
                const QByteArray text = i < texts.size() ? texts.at(i) : compact(rec);
                if (m_lib->saveRemote(k, rec, text)) {
                    acc << text;
                    done << id;
                    continue;
                }
                if (!m_lib->has(k, id)) continue; // could not be written: the device keeps it pending
                done << id;
                const QJsonObject cur = k == Kind::Item ? m_lib->item(id) : m_lib->doc(id);
                if (!cur.isEmpty() && cur != rec) newer << compact(cur);
            }
        };
        take(Kind::Item, m.value("items").toArray(), {}, accItems, doneItems, newerItems);
        take(Kind::Doc, m.value("docs").toArray(), docTexts, accDocs, doneDocs, newerDocs);
        post(ws, "{\"t\":\"ack\",\"done\":"
                     + compact({{"items", doneItems}, {"docs", doneDocs}, {"files", doneFiles}})
                     + ",\"newer\":{\"items\":" + array(newerItems) + ",\"docs\":" + array(newerDocs)
                     + "},\"rev\":" + QByteArray::number(m_lib->rev()) + '}');
        if (!accItems.isEmpty() || !accDocs.isEmpty() || !files.isEmpty()) {
            if (anyoneBut(ws)) broadcast(records("changes", accItems, accDocs, files, m_lib->rev()), ws);
            emit activity(QStringLiteral("%1: %2 items, %3 pages, %4 files")
                              .arg(dev).arg(accItems.size()).arg(accDocs.size()).arg(files.size()));
        }
    } else if (t == "getfile") {
        const QString id = m.value("id").toString();
        if (!isSafeId(id) || !m_lib->hasFile(id)) return;
        QJsonObject head = m_lib->fileMeta(id);
        head.insert("t", "file");
        post(ws, Outgoing{[head = compact(head), path = m_lib->filePath(id)] {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return QByteArray();
            QByteArray out = head.left(head.size() - 1) + ",\"data\":\"";
            out.reserve(out.size() + (f.size() + 2) / 3 * 4 + 2);
            while (!f.atEnd()) {
                const QByteArray part = f.read(3 * 256 * 1024); // thirds join up into one base64 text
                if (part.isEmpty()) return QByteArray();
                out += part.toBase64();
            }
            out += "\"}";
            return out;
        }, true});
    }
}

void SyncServer::broadcastPending() {
    // while a page is still being written its timer keeps running; names do not wait for it
    const bool docsToo = !m_docTimer.isActive();
    const QSet<QString> items = std::exchange(m_items, {}), files = std::exchange(m_files, {});
    const QSet<QString> docs = docsToo ? std::exchange(m_docs, {}) : QSet<QString>();
    if ((items.isEmpty() && docs.isEmpty() && files.isEmpty()) || !anyoneBut(nullptr)) return;
    QList<QByteArray> i, d, f;
    for (const QString &id : items) i << compact(m_lib->item(id));
    for (const QString &id : docs)
        if (const QByteArray text = m_lib->docJson(id); !text.isEmpty()) d << text;
    for (const QString &id : files) f << compact(m_lib->fileMeta(id));
    // while local pages are unannounced, the revision a device remembers must stay behind them
    broadcast(records("changes", i, d, f, m_docs.isEmpty() ? m_lib->rev() : -1), nullptr);
}

QByteArray SyncServer::statusPage() const {
    return QStringLiteral(
               "<!doctype html><meta name=viewport content=\"width=device-width\"><title>Shadow Note sync</title>"
               "<body style=\"font:16px system-ui;background:#0b0b0d;color:#eee;padding:24px\">"
               "<h2>Shadow Note sync server is running</h2><p>%1 items, %2 pages, %3 files stored.</p>"
               "<p>%4 device(s) connected.</p><p style=\"color:#999\">Enter this server's address and the pairing "
               "code in Shadow Note &rarr; Settings &rarr; Sync.</p></body>")
        .arg(m_lib->ids(Kind::Item).size())
        .arg(m_lib->ids(Kind::Doc).size())
        .arg(m_lib->fileIds().size())
        .arg(devices().size())
        .toUtf8();
}

} // namespace sn
