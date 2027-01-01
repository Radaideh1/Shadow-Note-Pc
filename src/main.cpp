// SHIORI for PC (Shadow Note until 2026): the notes, and the sync server for the other devices.
#include "core/library.h"
#include "sync/syncserver.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMessageBox>
#include <QSessionManager>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("ShadowNote");
    QApplication::setApplicationDisplayName("SHIORI"); // what people see; the names above and below stay, settings and notes are found by them
    QApplication::setOrganizationName("ShadowNote");
    QApplication::setQuitOnLastWindowClosed(false);
    QApplication::setStyle("Fusion");

    // ShadowNote [--tray] [--data <folder>] [file.pdf | file.one]
    QStringList args = app.arguments().mid(1);
    const bool inTray = args.removeAll("--tray") > 0;
    QString dataArg;
    if (const int i = int(args.indexOf("--data")); i >= 0 && i + 1 < args.size()) {
        dataArg = args.takeAt(i + 1);
        args.removeAt(i);
    }
    const QString file = args.isEmpty() ? QString() : QFileInfo(args.first()).absoluteFilePath();

    // one copy only: a second start wakes the first one
    const QByteArray who = qgetenv("USERNAME") + qgetenv("USER") + '\n' + dataArg.toUtf8();
    const QString pipe = "shadow-note-" + QString::fromLatin1(QCryptographicHash::hash(who, QCryptographicHash::Sha1).toHex().left(24));
    {
        QLocalSocket s;
        s.connectToServer(pipe);
        if (s.waitForConnected(300)) {
            s.write(file.toUtf8() + "\n");
            s.waitForBytesWritten(500);
            return 0;
        }
    }

    sn::Theme &theme = sn::Theme::get();
    sn::loadFonts();
    QFont ui(QFontDatabase::hasFamily("IBM Plex Sans Arabic") ? "IBM Plex Sans Arabic" : "Segoe UI");
    ui.setPixelSize(13);
    app.setFont(ui);
    app.setPalette(theme.palette());
    app.setStyleSheet(theme.styleSheet());

    QString dir = dataArg.isEmpty() ? theme.prefs().value("data/dir").toString() : dataArg;
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Shadow Note/shadow-data";

    // the folder is taken before anything in it is read or written
    if (!QDir().mkpath(dir)) {
        QMessageBox::critical(nullptr, "SHIORI", "Cannot create the data folder:\n" + dir);
        return 1;
    }
    QLockFile lock(QDir(dir).absoluteFilePath(".lock")); // declared before the library: let go after it
    lock.setStaleLockTime(0);
    if (!lock.tryLock(100)) {
        QMessageBox::critical(nullptr, "SHIORI", "Another program is already using this data folder:\n" + dir);
        return 1;
    }
    // heard from now on; a second start made while this one is loading waits its turn
    QLocalServer::removeServer(pipe);
    QLocalServer wake;
    wake.setSocketOptions(QLocalServer::UserAccessOption);
    wake.listen(pipe);

    sn::Library lib;
    QString device = theme.prefs().value("device").toString();
    if (device.isEmpty()) {
#ifdef Q_OS_WIN
        device = "win-" + sn::newId();
#else
        device = "linux-" + sn::newId();
#endif
        theme.prefs().setValue("device", device);
    }
    lib.setDevice(device);
    QString error;
    if (!lib.open(dir, &error)) {
        QMessageBox::critical(nullptr, "SHIORI", error);
        return 1;
    }

    sn::SyncServer server(&lib);
    const quint16 port = quint16(theme.prefs().value("server/port", 8787).toInt());
    const bool listening = server.start(port);

    sn::MainWindow window(&lib, &server);
    auto answer = [&] {
        while (QLocalSocket *s = wake.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::readyRead, &window, [s, &window] {
                const QString path = QString::fromUtf8(s->readAll()).trimmed();
                window.showFromTray();
                window.openFile(path);
                s->deleteLater();
            });
        }
    };
    QObject::connect(&wake, &QLocalServer::newConnection, &window, answer);
    answer();

    // signing out or shutting down: everything is saved first
    QObject::connect(&app, &QGuiApplication::commitDataRequest, &window, [&window](QSessionManager &) { window.saveAll(); });

    if (!inTray || !QSystemTrayIcon::isSystemTrayAvailable()) window.show();
    window.openFile(file);
    if (!listening)
        QMessageBox::warning(&window, "Sync server",
                             QString("Port %1 is busy (is the old Node server still running?).\nNotes work, but other devices "
                                     "can not sync until the port is free — then press Apply in Settings › Sync server.\n\n%2")
                                 .arg(port).arg(server.error()));

    // a dated backup on start and once a day
    QTimer daily;
    QObject::connect(&daily, &QTimer::timeout, &lib, [&lib] { lib.autoBackup(); });
    daily.start(6 * 60 * 60 * 1000);
    QTimer::singleShot(4000, &lib, [&lib] { lib.autoBackup(); });

    return app.exec();
}
