// Speed and memory of the program on a COPY of a data folder (it writes into it).
//   perf <data-copy>
// Prints numbers only: no titles, no text, no pairing code. Build with -DSN_PERF=ON.
#include "canvas/pageview.h"
#include "core/library.h"
#include "sync/syncserver.h"
#include "ui/dialogs.h"
#include "ui/mainwindow.h"
#include "ui/panes.h"
#include "ui/theme.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>
#include <QTimer>
#include <QToolButton>
#include <QWebSocket>
#include <algorithm>
#include <cmath>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif

static void line(const QString &what, const QString &value) {
    QTextStream(stdout) << QString("%1 %2").arg(what, -36).arg(value) << Qt::endl;
}
static void ms(const QString &what, double v) { line(what, QString::number(v, 'f', 1) + " ms"); }
static void mem(const QString &what) {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX c{};
    c.cb = sizeof c;
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&c), sizeof c);
    line(what, QString("ws %1  private %2  peak %3 MB")
                   .arg(c.WorkingSetSize / 1048576.0, 0, 'f', 0)
                   .arg(c.PrivateUsage / 1048576.0, 0, 'f', 0)
                   .arg(c.PeakPagefileUsage / 1048576.0, 0, 'f', 0));
#else
    Q_UNUSED(what);
#endif
}
/// Median, 95th percentile and worst of a list of times.
static void spread(const QString &what, QList<double> t) {
    if (t.isEmpty()) return;
    std::sort(t.begin(), t.end());
    line(what, QString("median %1  p95 %2  worst %3 ms")
                   .arg(t[t.size() / 2], 0, 'f', 1)
                   .arg(t[int(t.size() * 0.95)], 0, 'f', 1)
                   .arg(t.last(), 0, 'f', 1));
}
static double since(QElapsedTimer &t) {
    const double v = t.nsecsElapsed() / 1e6;
    t.restart();
    return v;
}
struct Paints : QObject {
    int n = 0;
    bool eventFilter(QObject *, QEvent *e) override {
        n += e->type() == QEvent::Paint;
        return false;
    }
};
static void settle() {
    QApplication::sendPostedEvents();
    QApplication::processEvents();
}

int main(int argc, char **argv) {
    QElapsedTimer t;
    t.start();
    QElapsedTimer start;
    start.start();
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    const QString data = app.arguments().value(1);
    if (data.isEmpty() || !QFileInfo::exists(data + "/config.json")) {
        line("usage", "perf <copy of a data folder>");
        return 1;
    }
    QTemporaryDir tmp;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("settings"));
    QStandardPaths::setTestModeEnabled(true);
    QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/pdf").removeRecursively();
    ms("start: application", since(t));
    sn::Theme &theme = sn::Theme::get();
    sn::loadFonts();
    QFont ui("IBM Plex Sans Arabic");
    ui.setPixelSize(13);
    app.setFont(ui);
    app.setPalette(theme.palette());
    app.setStyleSheet(theme.styleSheet());
    ms("start: fonts and style", since(t));

    sn::Library lib;
    lib.setDevice("perf");
    if (!lib.open(data)) return 1;
    ms("start: open the library", since(t));
    line("problems / things without a place", QString("%1 / %2").arg(lib.problems().size()).arg(lib.strays().size()));

    // the pages, heaviest first
    QStringList pages;
    for (const QString &id : lib.ids(sn::Kind::Item))
        if (lib.item(id).value("type").toString() == "page" && lib.isAlive(id)) pages << id;
    auto size = [&](const QString &id) { return QFileInfo(data + "/docs/" + id + ".json").size(); };
    std::sort(pages.begin(), pages.end(), [&](const QString &a, const QString &b) { return size(a) > size(b); });
    if (pages.isEmpty()) return 1;
    line("pages / heaviest", QString("%1 / %2 KB").arg(pages.size()).arg(size(pages.first()) / 1024));
    theme.prefs().setValue("last/page", pages.first());
    since(t);

    sn::SyncServer server(&lib);
    sn::MainWindow w(&lib, &server);
    ms("start: build window + heaviest page", since(t));
    w.setAttribute(Qt::WA_ShowWithoutActivating);
    w.resize(1400, 860);
    w.show();
    (void)QTest::qWaitForWindowExposed(&w);
    settle();
    ms("start: first picture on screen", since(t));
    ms("start: TOTAL", start.nsecsElapsed() / 1e6);
    // large photos arrive after the page is already on screen
    since(t);
    QThreadPool::globalInstance()->waitForDone();
    settle();
    ms("start: photos all shown after another", since(t));
    QTest::qWait(1500);
    mem("memory after start");

    auto *view = w.findChild<sn::PageView *>();
    auto *panes = w.findChild<sn::Panes *>();
    auto open = [&](const QString &id) {
        QElapsedTimer one;
        one.start();
        emit panes->openPage(id);
        view->viewport()->repaint();
        return one.nsecsElapsed() / 1e6;
    };

    // ---- every page once
    QList<double> times;
    for (const QString &id : pages.mid(0, 200)) { // the heaviest ones are enough to know
        times << open(id);
        QTest::qWait(20);
    }
    spread("open a page (200 heaviest)", times);
    mem("memory after visiting all pages");
    QList<double> heavy;
    for (int i = 0; i < 5; ++i) {
        for (int k = 1; k <= 9 && k < pages.size(); ++k) open(pages[k]);
        heavy << open(pages.first());
    }
    spread("open the heaviest page again", heavy);
    QTest::qWait(1500);
    mem("memory on the heaviest page");

    // ---- writing on the heaviest page
    auto click = [&](const QString &tip) {
        for (QToolButton *b : w.findChildren<QToolButton *>())
            if (b->toolTip() == tip) { b->click(); return true; }
        return false;
    };
    QWidget *vp = view->viewport();
    auto send = [&](QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons held) {
        QMouseEvent e(type, at, vp->mapToGlobal(at), button, held, Qt::NoModifier);
        QApplication::sendEvent(vp, &e);
    };
    click("Pen 1");
    Paints paints;
    vp->installEventFilter(&paints);
    QList<double> moves, releases, saves;
    for (int s = 0; s < 4; ++s) {
        const QPointF c(vp->width() * 0.35 + s * 60, vp->height() * 0.45);
        send(QEvent::MouseButtonPress, c, Qt::LeftButton, Qt::LeftButton);
        settle();
        for (int i = 1; i <= 150; ++i) {
            const double a = i * 0.21;
            QElapsedTimer one;
            one.start();
            // the last stroke scribbles (which erases what is under it); the others write along a line
            const QPointF at = s == 3 ? QPointF(std::cos(a) * (20 + i * 0.5) + i, std::sin(a) * (20 + i * 0.4))
                                      : QPointF(i, std::sin(a) * 22 + s * 14);
            send(QEvent::MouseMove, c + at, Qt::NoButton, Qt::LeftButton);
            settle();
            moves << one.nsecsElapsed() / 1e6;
        }
        QElapsedTimer one;
        one.start();
        send(QEvent::MouseButtonRelease, c + QPointF(150, 0), Qt::LeftButton, Qt::NoButton);
        settle();
        releases << one.nsecsElapsed() / 1e6;
        one.restart();
        view->save();
        saves << one.nsecsElapsed() / 1e6;
    }
    line("pen: pictures drawn for 600 moves", QString::number(paints.n));
    spread("pen: one movement drawn", moves);
    spread("pen: lifting the pen", releases);
    spread("save after writing", saves);
    since(t);
    view->undo();
    settle();
    ms("undo on the heaviest page", since(t));
    view->redo();
    settle();
    ms("redo on the heaviest page", since(t));

    // ---- scrolling and zooming
    click("Type");
    QList<double> scrolls, zooms;
    for (int i = 0; i < 40; ++i) {
        QElapsedTimer one;
        one.start();
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->value() + (i < 20 ? 90 : -90));
        settle();
        scrolls << one.nsecsElapsed() / 1e6;
    }
    spread("scroll one step", scrolls);
    for (int i = 0; i < 12; ++i) {
        QElapsedTimer one;
        one.start();
        view->setZoom(view->zoom() * (i < 6 ? 1.1 : 1 / 1.1));
        settle();
        zooms << one.nsecsElapsed() / 1e6;
    }
    spread("zoom one step", zooms);
    QTest::qWait(600);

    // ---- typing
    QList<double> keys;
    view->verticalScrollBar()->setValue(view->verticalScrollBar()->minimum());
    view->horizontalScrollBar()->setValue(view->horizontalScrollBar()->maximum()); // empty paper
    settle();
    send(QEvent::MouseButtonPress, QPointF(vp->width() / 3, 200), Qt::LeftButton, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, QPointF(vp->width() / 3, 200), Qt::LeftButton, Qt::NoButton);
    for (const QChar ch : QString::fromUtf8("مرحبا this is a test of typing speed على الصفحة الثقيلة")) {
        QElapsedTimer one;
        one.start();
        QKeyEvent e(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
        QApplication::sendEvent(view, &e);
        settle();
        keys << one.nsecsElapsed() / 1e6;
    }
    spread("type one letter", keys);
    line("typing made a text box", view->scene()->focusItem() ? "yes" : "no");
    view->save();
    mem("memory after writing and zooming");

    // ---- windows that read every page
    since(t);
    {
        sn::SearchDialog d(&lib, &w);
        d.setAttribute(Qt::WA_ShowWithoutActivating);
        d.show();
        settle();
        ms("open the search window", since(t));
    }
    {
        sn::TemplatesDialog d(&lib, true, &w);
        d.setAttribute(Qt::WA_ShowWithoutActivating);
        d.show();
        settle();
        ms("open the templates window", since(t));
    }
    mem("memory after those windows");

    // ---- the daily backup
    since(t);
    lib.autoBackup();
    ms("daily backup: window frozen for", since(t));
    lib.waitForBackup();
    ms("daily backup: finished after", since(t));
    mem("memory after backup");
    {
        const QDir dir(data + "/backups");
        const QStringList all = dir.entryList({"*.json"}, QDir::Files, QDir::Name);
        QTemporaryDir fresh;
        sn::Library other;
        other.setDevice("perf2");
        other.open(fresh.path());
        since(t);
        int n = 0;
        const bool ok = !all.isEmpty() && other.importBackup(dir.filePath(all.last()), &n);
        ms(QString("import that backup: %1, %2 things").arg(ok ? "done" : "FAILED").arg(n), since(t));
        line("the same as here", other.ids(sn::Kind::Doc).size() == lib.ids(sn::Kind::Doc).size() && other.fileIds().size() == lib.fileIds().size()
                                     && other.ids(sn::Kind::Item).size() == lib.ids(sn::Kind::Item).size() ? "yes" : "NO");
        mem("memory after importing");
    }

    // ---- a new device taking everything
    server.start(18798);
    QWebSocket client;
    client.setMaxAllowedIncomingMessageSize(400 * 1024 * 1024);
    client.setMaxAllowedIncomingFrameSize(400 * 1024 * 1024);
    QEventLoop loop;
    qint64 bytes = 0;
    int messages = 0;
    QString fileId;
    double longestStall = 0;
    QElapsedTimer beat;
    QTimer heart;
    QObject::connect(&heart, &QTimer::timeout, &heart, [&] { longestStall = std::max(longestStall, since(beat) - 5); });
    QObject::connect(&client, &QWebSocket::connected, &client, [&] {
        client.sendTextMessage(QString::fromUtf8(
            QJsonDocument(QJsonObject{{"t", "hello"}, {"code", lib.code()}, {"dev", "perf"}, {"since", 0}}).toJson()));
    });
    QObject::connect(&client, &QWebSocket::textMessageReceived, &client, [&](const QString &m) {
        bytes += m.size();
        ++messages;
        const QString ends = m.left(2048) + m.right(2048);
        if (ends.contains("\"t\":\"welcome\"") || ends.contains("\"t\":\"file\"")) loop.quit();
    });
    since(t);
    beat.start();
    heart.start(5);
    client.open(QUrl("ws://127.0.0.1:18798"));
    QTimer::singleShot(60000, &loop, &QEventLoop::quit);
    loop.exec();
    ms("sync: everything to a new device", since(t));
    line("sync: messages / size", QString("%1 / %2 MB").arg(messages).arg(bytes / 1048576.0, 0, 'f', 1));
    ms("sync: longest freeze meanwhile", longestStall);
    mem("memory after sending everything");

    for (const QString &f : lib.fileIds())
        if (fileId.isEmpty() || QFileInfo(lib.filePath(f)).size() > QFileInfo(lib.filePath(fileId)).size()) fileId = f;
    if (!fileId.isEmpty()) {
        longestStall = 0;
        since(t);
        since(beat);
        client.sendTextMessage(QString::fromUtf8(QJsonDocument(QJsonObject{{"t", "getfile"}, {"id", fileId}}).toJson()));
        QTimer::singleShot(60000, &loop, &QEventLoop::quit);
        loop.exec();
        ms("sync: biggest PDF to a device", since(t));
        ms("sync: longest freeze meanwhile", longestStall);
        mem("memory after sending the PDF");
    }
    heart.stop();
    client.close();
    server.stop();

    QTest::qWait(1000);
    mem("memory at the end");
#ifdef Q_OS_WIN
    HMODULE mods[512];
    DWORD needed = 0;
    if (EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &needed)) {
        QList<QPair<double, QString>> big;
        for (DWORD i = 0; i < needed / sizeof(HMODULE) && i < 512; ++i) {
            MODULEINFO info{};
            wchar_t name[MAX_PATH];
            if (!GetModuleInformation(GetCurrentProcess(), mods[i], &info, sizeof info)) continue;
            if (!GetModuleBaseNameW(GetCurrentProcess(), mods[i], name, MAX_PATH)) continue;
            if (info.SizeOfImage > 3 * 1048576) big << qMakePair(info.SizeOfImage / 1048576.0, QString::fromWCharArray(name));
        }
        std::sort(big.begin(), big.end(), std::greater<>());
        QStringList text;
        for (const auto &m : std::as_const(big)) text << QString("%1 %2").arg(m.second).arg(m.first, 0, 'f', 0);
        line("modules over 3 MB", text.join(", "));
    }
#endif
    return 0;
}
