// The sync server without a window: snserve <data-folder> <port>. Used by tests/sync_test.mjs.
#include "core/library.h"
#include "sync/syncserver.h"
#include <QCoreApplication>
#include <QTextStream>
#include <QTimer>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 3) return 2;
    sn::Library lib;
    lib.setDevice("win-test");
    if (!lib.open(args[1])) return 3;
    sn::SyncServer server(&lib);
    if (!server.start(args[2].toUShort())) return 4;
    QTextStream(stdout) << "ready " << lib.code() << Qt::endl;
    // a change made "on the PC", so the test can see it being announced
    QTimer::singleShot(1500, &app, [&] { lib.addItem("bag", {}, "From the PC"); });
    QTimer::singleShot(60000, &app, &QCoreApplication::quit);
    return app.exec();
}
