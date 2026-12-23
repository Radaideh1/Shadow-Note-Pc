// The PC is the server: same WebSocket protocol as server/shadow-sync.js.
#pragma once
#include "core/library.h"
#include <QHostAddress>
#include <QSet>
#include <QTcpServer>
#include <QThreadPool>
#include <QTimer>
#include <QWebSocket>
#include <QWebSocketServer>
#include <functional>

namespace sn {

class SyncServer : public QObject {
    Q_OBJECT
public:
    SyncServer(Library *lib, QObject *parent = nullptr);
    ~SyncServer() override;

    bool start(quint16 port);
    void stop();
    bool isListening() const { return m_tcp.isListening(); }
    quint16 port() const { return m_tcp.serverPort(); }
    QString error() const { return m_error; }
    QStringList devices() const;
    static QStringList addresses();
    /// Drop every device (after the pairing code changed).
    void disconnectAll();

signals:
    void devicesChanged();
    /// Just before another device's changes are stored, so open pages can be saved first.
    void aboutToReceive();
    void activity(const QString &text);

private:
    /// A message waiting its turn on a socket. It is built when the turn comes, so a long first sync
    /// holds one message in memory at a time. A `heavy` one (a whole PDF) is built off the window's thread.
    struct Outgoing { std::function<QByteArray()> make; bool heavy = false; };
    struct Peer {
        bool authed = false, alive = true, refused = false, busy = false;
        QString dev;
        QList<Outgoing> queue;
    };
    void onTcp();
    void onSocket();
    /// Reading a message can take a while (a whole PDF arrives as text), so it happens off the window's thread.
    void onMessage(QWebSocket *ws, const QString &text);
    void handle(QWebSocket *ws, const QJsonObject &msg, const QHash<QString, QByteArray> &blobs, const QList<QByteArray> &docs);
    void sendSince(QWebSocket *ws, qint64 since);
    void post(QWebSocket *ws, const Outgoing &out);
    void post(QWebSocket *ws, const QByteArray &message);
    void pump(QWebSocket *ws);
    void broadcastPending();
    void broadcast(const QByteArray &message, QWebSocket *except);
    bool anyoneBut(QWebSocket *except) const;
    QByteArray statusPage() const;

    Library *m_lib;
    QThreadPool m_worker; // one thread: messages keep their order
    QTcpServer m_tcp;
    QWebSocketServer m_ws;
    QHash<QWebSocket *, Peer> m_peers;
    QSet<QString> m_items, m_docs, m_files; // local changes not announced yet
    QTimer m_itemTimer, m_docTimer, m_ping;
    QString m_error;
};

} // namespace sn
