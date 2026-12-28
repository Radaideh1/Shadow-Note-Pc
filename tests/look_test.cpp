// Every look of the window: the plain ones, and the ones with pictures.
// Uses a throwaway data folder and settings.  look_test [folder-for-screenshots]
#include "canvas/paint.h"
#include "canvas/pageview.h"
#include "core/library.h"
#include "sync/syncserver.h"
#include "ui/mainwindow.h"
#include "ui/panes.h"
#include "ui/skin.h"
#include "ui/theme.h"
#include <QHash>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QMenu>
#include <QPaintEvent>
#include <QPainter>
#include <QPdfDocument>
#include <QPrinter>
#include <QScrollBar>
#include <QToolButton>
#include <algorithm>
#include <QJsonArray>
#include <QStandardPaths>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>

namespace sn { void printPage(Library *lib, const PageView &view, QPrinter &printer); }

/// Which widgets are painted, and how much of the page.
struct Painted : QObject {
    const QObject *page = nullptr;
    QHash<const QObject *, int> others;
    int area = 0;
    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() != QEvent::Paint) return false;
        if (o != page) ++others[o];
        else for (const QRect &r : static_cast<QPaintEvent *>(e)->region()) area += r.width() * r.height();
        return false;
    }
};

static int failed = 0;
static void check(bool ok, const QString &name) {
    QTextStream(stdout) << (ok ? "ok   " : "FAIL ") << name << Qt::endl;
    if (!ok) ++failed;
}

int main(int argc, char **argv) {
    // windows larger than the screen are tried too
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
        if (!qEnvironmentVariableIsSet("QT_QPA_FONTDIR")) qputenv("QT_QPA_FONTDIR", qgetenv("SystemRoot") + "/Fonts");
#endif
    }
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    QTemporaryDir tmp;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("settings"));
    QStandardPaths::setTestModeEnabled(true);
    const QString shots = app.arguments().value(1);
    sn::loadFonts();
    QFont ui("IBM Plex Sans Arabic");
    ui.setPixelSize(13);
    app.setFont(ui);
    sn::Theme &th = sn::Theme::get();

    sn::Library lib;
    lib.setDevice("look-test");
    if (!lib.open(tmp.filePath("data"))) return 1;
    const QString bag = lib.addItem("bag", {}, "University"), book = lib.addItem("book", bag, "Spacebound");
    lib.addItem("book", bag, "Circuits");
    const QString section = lib.addItem("section", book, "أساسيات اللعبة"), other = lib.addItem("section", book, "Week 2");
    const QString page = lib.addItem("page", section, "شرح الأجهزة");
    lib.addItem("page", section, "First page");
    lib.addItem("page", other, "Notes");
    lib.setField(page, "createdAt", 1766500000000.0);
    lib.saveLocal(sn::Kind::Doc, {{"id", page}, {"paper", sn::defaultPaper()}, {"strokes", QJsonArray()}, {"images", QJsonArray()}, {"pdfs", QJsonArray()},
        {"blocks", QJsonArray{QJsonObject{{"id", "b1"}, {"x", 90}, {"y", 150}, {"w", 380}, {"html", "<h1 dir=\"auto\" data-id=\"l1\">قانون أوم Ohm</h1><div dir=\"auto\" data-id=\"l2\">V = I × R</div>"}}}}});

    sn::SyncServer server(&lib);
    sn::MainWindow w(&lib, &server);
    w.resize(1360, 860);
    w.show();
    (void)QTest::qWaitForWindowExposed(&w);
    emit w.findChild<sn::Panes *>()->openPage(page);
    auto *view = w.findChild<sn::PageView *>();
    auto *tabs = w.findChild<QTabBar *>();
    auto shot = [&](const QString &name) {
        if (shots.isEmpty()) return;
        QDir().mkpath(shots);
        QTest::qWait(60);
        w.grab().save(shots + "/" + name + ".png");
    };
    check(view && tabs, "the window is there");

    for (const sn::Palette &p : sn::palettes()) {
        th.setMode(p.id);
        tabs->setCurrentIndex(2);
        shot(QString(p.id) + "-draw");
        tabs->setCurrentIndex(0);
        shot(QString(p.id) + "-home");
    }

    // ---- which looks there are
    QStringList plain, pictured;
    for (const sn::Palette &p : sn::palettes()) (sn::Skin::of(p.id) ? pictured : plain) << p.id;
    check(plain == QStringList{"light", "dark", "black", "sepia", "mist", "forest", "night"}, "the seven plain looks are there");
    check(pictured == QStringList{"space", "cockpit", "observatory", "circuit", "reactor", "autumn", "wood", "blackhole", "coder", "rain",
                                  "shuttle", "shuttleDark", "japan", "japanNight"}, "the fourteen with pictures follow, in the iPad's order");
    for (const QString &id : pictured) {
        const sn::Skin &k = *sn::Skin::of(id);
        QStringList names{k.cardPicture()};
        if (!k.art.isEmpty()) {
            if (k.top) names << k.picture("Top");
            if (k.banner) names << k.picture("Banner");
            if (k.foot) names << k.picture("Foot");
        }
        for (const QString &n : names)
            if (sn::skin::pictureSize(n).isEmpty()) check(false, id + ": its picture " + n + " is in the program");
    }

    // ---- an accent for each look with pictures, one for the plain ones
    th.setMode("space");
    th.setAccent("#123456");
    check(th.accent() == QColor("#123456") && th.accent("cockpit") == QColor("#ffa63d") && th.accent("dark") == QColor("#d4a72c"),
          "an accent chosen in one look with pictures stays in it");
    th.setAccent("#f29a35");
    th.setMode("dark");
    th.setAccent("#4f8ff7");
    check(th.accent("light") == QColor("#4f8ff7") && th.accent("space") == QColor("#f29a35"), "the plain looks share theirs");
    th.setAccent("#d4a72c");

    // ---- rule lines
    {
        auto line = [](QJsonObject paper) {
            QImage img(20, 80, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::black);
            QPainter g(&img);
            paper.insert("margin", false);
            sn::paintRules(g, QRectF(0, 0, 20, 80), paper, Qt::black, false, QColor(255, 255, 255));
            g.end();
            for (int y = 1; y < 80; ++y)
                if (img.pixelColor(10, y) == QColor(Qt::white)) return true;
            return false;
        };
        check(line(sn::defaultPaper()) && line({{"rule", "lines-college"}}), "pages without a colour of their own take the look's lines");
        check(!line({{"color", "red"}}) && !line({{"line", "#335577"}}) && !line({{"bg", "#0f1b2d"}}), "pages with a line or page colour keep theirs");
    }

    // ---- a light window around a dark page
    auto brightest = [&](const QRect &r) {
        const QImage img = view->viewport()->grab(r).toImage();
        int best = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) best = std::max(best, qGray(img.pixel(x, y)));
        return best;
    };
    th.setMode("japan");
    check(brightest(QRect(view->mapFromScene(90, 150), QSize(380, 90))) > 200, "Japan: words are light on its dark page");

    // ---- the frame leaves the page alone
    for (const char *id : {"space", "shuttle", "blackhole", "japan"}) {
        th.setMode(id);
        QTest::qWait(10);
        const QWidget *vp = view->viewport();
        bool all = true;
        for (const QPoint &at : {QPoint(1, 1), QPoint(vp->width() - 2, 1), QPoint(1, vp->height() - 2), vp->rect().center()})
            all = all && w.childAt(vp->mapTo(&w, at)) == vp;
        check(all, QString(id) + ": the pen reaches the page up to its corners");
    }

    // ---- a small window, and a long name
    auto *foot = [&] { for (QWidget *x : w.findChildren<QWidget *>()) if (dynamic_cast<sn::SkinFoot *>(x)) return x; return static_cast<QWidget *>(nullptr); }();
    th.setMode("autumn");
    QTest::qWait(20);
    check(foot && foot->isVisible(), "the scene stands under the pages");
    w.resize(1360, 640);
    QTest::qWait(20);
    check(!foot->isVisible(), "a low window gives its room to the list");
    lib.setField(book, "title", "A very long name of a book that goes on and on, well past the middle of the window and further still");
    for (int width : {1360, 1040, 900, 760}) {
        w.resize(width, 700);
        emit w.findChild<sn::Panes *>()->openPage(page);
        QTest::qWait(30);
        const QWidget *name = w.findChild<QWidget *>("bookName");
        const int right = name->mapTo(&w, QPoint(name->width(), 0)).x(), left = tabs->mapTo(&w, QPoint(0, 0)).x();
        check(right <= left && w.width() == width, QString("%1 wide: the name ends before the tabs").arg(width));
        if (width != 1040) shot(QString("autumn-%1").arg(width));
    }
    for (QToolButton *b : w.findChildren<QToolButton *>())
        if (b->toolTip() == "Show or hide the columns") { b->click(); break; }
    shot("autumn-floating");
    th.setMode("wood");
    shot("wood-floating");
    lib.setField(book, "title", "Spacebound");
    w.resize(1360, 860);
    QTest::qWait(80);

    // ---- split view, the menu, the settings
    for (QToolButton *b : w.findChildren<QToolButton *>())
        if (b->text() == "Split view") { b->click(); break; }
    QTest::qWait(60);
    th.setMode("space");
    shot("space-split");
    for (QToolButton *b : w.findChildren<QToolButton *>())
        if (b->text() == "Split view") { b->click(); break; }
    tabs->setCurrentIndex(3);
    int cards = 0;
    QTimer::singleShot(200, &w, [&] {
        auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!m) return;
        if (!shots.isEmpty()) m->grab().save(shots + "/menu.png");
        QMenu *more = nullptr;
        for (QAction *a : m->actions()) if (a->menu()) more = a->menu();
        if (more) {
            more->popup(QPoint(100, 100));
            for (QToolButton *b : more->findChildren<QToolButton *>()) cards += !b->text().isEmpty();
            if (!shots.isEmpty()) more->grab().save(shots + "/menu-pictures.png");
            for (QToolButton *b : more->findChildren<QToolButton *>()) if (b->text() == "Shuttle") { b->click(); break; }
        }
        m->close();
    });
    for (QToolButton *b : w.findChildren<QToolButton *>())
        if (b->toolTip() == "Theme") { b->click(); break; }
    check(cards == 14 && th.mode() == "shuttle", "Theme › With pictures has the fourteen, and a click puts one on");
    if (!shots.isEmpty()) {
        QTimer::singleShot(200, &w, [&] {
            if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                d->grab().save(shots + "/settings.png");
                d->reject();
            }
        });
        for (QToolButton *b : w.findChildren<QToolButton *>())
            if (b->toolTip() == "Settings") { b->click(); break; }
    }

    // ---- nothing of the look goes into the page, or on paper
    auto printed = [&](const char *look) {
        th.setMode(look);
        const QString path = tmp.filePath(QString(look) + ".pdf");
        QPrinter printer(QPrinter::ScreenResolution);
        printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(path);
        printer.setPageSize(QPageSize(QPageSize::A4));
        printer.setFullPage(true);
        sn::printPage(&lib, *view, printer);
        QPdfDocument pdf;
        pdf.load(path);
        return pdf.render(0, QSize(600, 848));
    };
    const QImage was = printed("light");
    check(!was.isNull() && was == printed("space") && was == printed("japan"), "a printed page is the same in every look");
    view->setPaper("a4", true); // something to save
    view->save();
    lib.flush();
    const QJsonObject paper = lib.doc(page).value("paper").toObject();
    check(!paper.contains("line") && paper.value("bg").toString().isEmpty() && paper.value("color").toString("blue") == "blue", "no colour of the look is written into the page");
    view->setPaper("a4", false);

    // ---- writing and scrolling are as fast as without pictures
    auto pen = [&] {
        for (QToolButton *b : w.findChildren<QToolButton *>())
            if (b->toolTip() == "Pen 1" && !b->isChecked()) { b->click(); break; }
    };
    auto speed = [&](const char *look) {
        th.setMode(look);
        pen();
        QTest::qWait(150);
        QWidget *vp = view->viewport();
        auto send = [&](QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons held) {
            QMouseEvent e(type, at, vp->mapToGlobal(at), button, held, Qt::NoModifier);
            QApplication::sendEvent(vp, &e);
        };
        QList<double> moves, scrolls;
        Painted painted;
        painted.page = vp;
        for (QWidget *x : w.findChildren<QWidget *>()) x->installEventFilter(&painted);
        for (int s = 0; s < 3; ++s) {
            const QPointF c(8, 160 + s * 90); // from the edge of the page, where the frame is
            send(QEvent::MouseButtonPress, c, Qt::LeftButton, Qt::LeftButton);
            for (int i = 1; i <= 150; ++i) {
                QElapsedTimer t;
                t.start();
                send(QEvent::MouseMove, c + QPointF(i * 3, std::sin(i * 0.2) * 22), Qt::NoButton, Qt::LeftButton);
                QApplication::sendPostedEvents();
                QApplication::processEvents();
                moves << t.nsecsElapsed() / 1e6;
            }
            send(QEvent::MouseButtonRelease, c, Qt::LeftButton, Qt::NoButton);
        }
        // of the widget drawn most: a slow machine may draw the whole window once more, but nothing may follow the pen
        int writing = 0, all = 0;
        for (int n : std::as_const(painted.others)) writing = std::max(writing, n), all += n;
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->minimum());
        QTest::qWait(20);
        painted.area = 0;
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->minimum() + 20);
        QApplication::sendPostedEvents();
        QApplication::processEvents();
        const double share = double(painted.area) / (vp->width() * vp->height());
        for (int i = 0; i < 80; ++i) {
            QElapsedTimer t;
            t.start();
            view->verticalScrollBar()->setValue(view->verticalScrollBar()->minimum() + i * 7);
            QApplication::sendPostedEvents();
            QApplication::processEvents();
            scrolls << t.nsecsElapsed() / 1e6;
        }
        std::sort(moves.begin(), moves.end());
        std::sort(scrolls.begin(), scrolls.end());
        QTextStream(stdout) << QString("     %1 pen: median %2 ms, p95 %3 ms   scroll: median %4 ms, p95 %5 ms").arg(look, -10)
                                   .arg(moves[moves.size() / 2], 0, 'f', 2).arg(moves[int(moves.size() * 0.95)], 0, 'f', 2)
                                   .arg(scrolls[scrolls.size() / 2], 0, 'f', 2).arg(scrolls[int(scrolls.size() * 0.95)], 0, 'f', 2) << Qt::endl;
        // 450 moves in 3 strokes; the buttons and the frame, when one ends
        check(writing <= 10, QString("%1: a pen stroke draws nothing but the page (one widget %2 times, all of them %3)").arg(look).arg(writing).arg(all));
        check(share < 0.5, QString("%1: scrolling moves the page instead of drawing it again (%2 of it drawn)").arg(look).arg(share, 0, 'f', 2));
    };
    for (const char *look : {"dark", "space", "blackhole", "shuttle", "japan"}) speed(look);

    QTextStream(stdout) << (failed ? QString("%1 FAILED").arg(failed) : QString("all passed")) << Qt::endl;
    return failed ? 1 : 0;
}
