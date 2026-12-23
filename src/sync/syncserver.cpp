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
        ws->setMaxAllowedIncomingFrameSize(kMaxMessage);
        ws->setMaxAllowedIncomingMessageSize(kMaxMessage);
        m_peers.insert(ws, {});
        connect(ws, &QWebSocket::textMessageReceived, this, [this, ws](const QString &t) { onMessage(ws, t); });
        connect(ws, &QWebSocket::binaryMessageReceived, this,
                [this, ws](const QByteArray &b) { onMessage(ws, QString::fromUtf8(b)); });
        connect(ws, &QWebSocket::pong, this, [this, ws] {
            auto it = m_peers.find(ws);
            if (it != m_peers.end()) it->alive = true;
        });
        connect(ws, &QWebSocket::disconnected, this, [this, ws] {
            const Peer p = m_peers.take(ws);
            ws->deleteLater();
            if (p.authed) {
                emit activity(QStringLiteral("Device left (%1)").arg(p.dev));
                emit devicesChanged();
            }
        });
    }
}

void SyncServer::send(QWebSocket *ws, const QJsonObject &msg) {
    if (ws->state() == QAbstractSocket::ConnectedState)
        ws->sendTextMessage(QString::fromUtf8(QJsonDocument(msg).toJson(QJsonDocument::Compact)));
}

void SyncServer::broadcast(const QJsonObject &msg, QWebSocket *except) {
    for (auto it = m_peers.constBegin(); it != m_peers.constEnd(); ++it)
        if (it.key() != except && it->authed) send(it.key(), msg);
}

void SyncServer::sendSince(QWebSocket *ws, qint64 since) {
    QJsonArray items, docs, files;
    int weight = 0;
    auto flush = [&] {
        if (items.isEmpty() && docs.isEmpty() && files.isEmpty()) return;
        send(ws, {{"t", "batch"}, {"items", items}, {"docs", docs}, {"files", files}});
        items = {}; docs = {}; files = {};
        weight = 0;
    };
    for (const QString &id : m_lib->idsChangedSince(Kind::Item, since)) {
        items << m_lib->item(id);
        if (++weight >= 120) flush();
    }
    for (const QString &id : m_lib->idsChangedSince(Kind::Doc, since)) {
        const QJsonObject d = m_lib->doc(id);
        if (d.isEmpty()) continue;
        docs << d;
        if ((weight += 2) >= 120) flush();
    }
    for (const QString &id : m_lib->filesChangedSince(since)) files << m_lib->fileMeta(id);
    flush();
    send(ws, {{"t", "welcome"}, {"rev", m_lib->rev()}});
}

void SyncServer::onMessage(QWebSocket *ws, const QString &text) {
    QPointer<QWebSocket> from(ws);
    m_worker.start([this, from, text] {
        QJsonObject m = QJsonDocument::fromJson(text.toUtf8()).object();
        QHash<QString, QByteArray> blobs;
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
        }
        QMetaObject::invokeMethod(this, [this, from, m, blobs] { if (from) handle(from, m, blobs); }, Qt::QueuedConnection);
    });
}

void SyncServer::handle(QWebSocket *ws, const QJsonObject &m, const QHash<QString, QByteArray> &blobs) {
    auto peer = m_peers.find(ws);
    if (peer == m_peers.end()) return;
    const QString t = m.value("t").toString();

    if (!peer->authed) {
        if (t == "hello" && m.value("code").toString() == m_lib->code()) {
            peer->authed = true;
            peer->dev = m.value("dev").toString("?").left(60);
            emit activity(QStringLiteral("Device connected (%1)").arg(peer->dev));
            emit devicesChanged();
            // a `since` from before a reset of this server is larger than ours: send everything
            qint64 since = qint64(m.value("since").toDouble());
            if (since > m_lib->rev()) since = 0;
            sendSince(ws, since);
        } else {
            send(ws, {{"t", "error"}, {"msg", "Wrong pairing code"}});
            QPointer<QWebSocket> p(ws);
            // a short wait slows down guessing
            QTimer::singleShot(1000, this, [p] { if (p) p->close(); });
        }
        return;
    }

    if (t == "push") {
        emit aboutToReceive(); // open pages are saved first, so the newer copy wins fairly
        // announce our own changes now: the revision in the ack must not jump over them
        m_docTimer.stop();
        broadcastPending();
        QJsonArray accItems, accDocs, files, doneItems, doneDocs, doneFiles, newerItems, newerDocs;
        // files first, so a page never arrives before the PDF it shows
        for (const QJsonValue &v : m.value("files").toArray()) {
            const QJsonObject f = v.toObject();
            const QString id = f.value("id").toString();
            if (!isSafeId(id) || !blobs.contains(id)) continue;
            if (m_lib->addFile(id, f.value("name").toString("file"), f.value("type").toString("application/octet-stream"),
                               blobs.value(id), false))
                files << m_lib->fileMeta(id);
            if (m_lib->hasFile(id)) doneFiles << id; // acknowledged only once it is really stored
        }
        auto take = [this](Kind k, const QJsonArray &in, QJsonArray &acc, QJsonArray &done, QJsonArray &newer) {
            for (const QJsonValue &v : in) {
                const QJsonObject rec = v.toObject();
                const QString id = rec.value("id").toString();
                if (!isSafeId(id)) continue;
                if (m_lib->saveRemote(k, rec)) {
                    acc << rec;
                    done << id;
                    continue;
                }
                if (!m_lib->has(k, id)) continue; // could not be written: the device keeps it pending
                done << id;
                const QJsonObject cur = k == Kind::Item ? m_lib->item(id) : m_lib->doc(id);
                if (!cur.isEmpty() && cur != rec) newer << cur;
            }
        };
        take(Kind::Item, m.value("items").toArray(), accItems, doneItems, newerItems);
        take(Kind::Doc, m.value("docs").toArray(), accDocs, doneDocs, newerDocs);
        send(ws, {{"t", "ack"},
                  {"done", QJsonObject{{"items", doneItems}, {"docs", doneDocs}, {"files", doneFiles}}},
                  {"newer", QJsonObject{{"items", newerItems}, {"docs", newerDocs}}},
                  {"rev", m_lib->rev()}});
        if (!accItems.isEmpty() || !accDocs.isEmpty() || !files.isEmpty()) {
            broadcast({{"t", "changes"}, {"items", accItems}, {"docs", accDocs}, {"files", files}, {"rev", m_lib->rev()}}, ws);
            emit activity(QStringLiteral("%1: %2 items, %3 pages, %4 files")
                              .arg(peer->dev).arg(accItems.size()).arg(accDocs.size()).arg(files.size()));
        }
    } else if (t == "getfile") {
        const QString id = m.value("id").toString();
        if (!isSafeId(id) || !m_lib->hasFile(id)) return;
        QPointer<QWebSocket> to(ws);
        QJsonObject out = m_lib->fileMeta(id);
        out.insert("t", "file");
        m_worker.start([this, to, out, path = m_lib->filePath(id)]() mutable {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return;
            out.insert("data", QString::fromLatin1(f.readAll().toBase64()));
            const QString text = QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact));
            QMetaObject::invokeMethod(this, [to, text] {
                if (to && to->state() == QAbstractSocket::ConnectedState) to->sendTextMessage(text);
            }, Qt::QueuedConnection);
        });
    }
}

void SyncServer::broadcastPending() {
    // while a page is still being written its timer keeps running; names do not wait for it
    const bool docsToo = !m_docTimer.isActive();
    QJsonArray items, docs, files;
    for (const QString &id : std::as_const(m_items)) items << m_lib->item(id);
    m_items.clear();
    for (const QString &id : std::as_const(m_files)) files << m_lib->fileMeta(id);
    m_files.clear();
    if (docsToo) {
        for (const QString &id : std::as_const(m_docs)) docs << m_lib->doc(id);
        m_docs.clear();
    }
    if (items.isEmpty() && docs.isEmpty() && files.isEmpty()) return;
    // while local pages are unannounced, the revision a device remembers must stay behind them
    QJsonObject msg{{"t", "changes"}, {"items", items}, {"docs", docs}, {"files", files}};
    if (m_docs.isEmpty()) msg.insert("rev", m_lib->rev());
    broadcast(msg, nullptr);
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
