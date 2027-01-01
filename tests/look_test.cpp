// Every look of the window: the plain ones, and the ones with pictures.
// Uses a throwaway data folder and settings.  look_test [folder-for-screenshots [looks to take, and nothing else...]]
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
#include <QLabel>
#include <QTreeWidgetItemIterator>
#include <QTimer>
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
    // a shelf with all kinds of rows
    const QString full = lib.addItem("bag", {}, "Languages and reading club");
    for (const auto &[name, colour] : {std::pair{"Tech notes", "#e8c547"}, {"Math skills", "#e5534b"}, {"Games", "#2fb5b5"}})
        lib.setField(lib.addItem("bag", {}, name), "color", colour);
    lib.setField(full, "color", "#9aa0a8");
    const QString empty = lib.addItem("group", full, "0 - Scribbles"), shut = lib.addItem("group", full, "1 - First year");
    const QString open = lib.addItem("group", full, "2 - Second year, both terms"), after = lib.addItem("group", full, "3 - Third year");
    lib.addItem("book", shut, "Old book");
    lib.addItem("book", after, "Later book");
    for (const auto &[id, colour] : {std::pair{empty, "#2fb5b5"}, {shut, "#4f8ff7"}, {open, "#3fbf7f"}, {after, "#f08c3a"}}) lib.setField(id, "color", colour);
    QStringList inside;
    for (const auto &[name, colour] : {std::pair{"Grammar", "#4f8ff7"}, {"A book with quite a long name", "#e8c547"}, {"قواعد اللغة", "#2fb5b5"}, {"Essays", "#3fbf7f"}, {"Poems", "#e46fb4"}})
        lib.setField((inside << lib.addItem("book", open, name)).last(), "color", colour);
    const QString chapter = lib.addItem("section", inside[3], "Section 1"), essay = lib.addItem("page", chapter, "Untitled page");
    lib.setField(chapter, "color", "#e5534b");
    lib.saveLocal(sn::Kind::Doc, {{"id", essay}, {"paper", sn::defaultPaper()}, {"strokes", QJsonArray()}, {"images", QJsonArray()}, {"pdfs", QJsonArray()}, {"blocks", QJsonArray()}});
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
    // pictures with the system's own letters, without a window in anyone's way
    if (app.arguments().size() > 2) w.setAttribute(Qt::WA_DontShowOnScreen);
    w.show();
    (void)QTest::qWaitForWindowExposed(&w);
    auto *panes = w.findChild<sn::Panes *>();
    th.prefs().setValue("closed/" + shut, true);
    th.prefs().setValue("closed/" + after, true);
    emit panes->openPage(page);
    auto *view = w.findChild<sn::PageView *>();
    auto *tabs = w.findChild<QTabBar *>();
    auto shot = [&](const QString &name) {
        if (shots.isEmpty()) return;
        QDir().mkpath(shots);
        QTest::qWait(60);
        w.grab().save(shots + "/" + name + ".png");
    };
    check(view && tabs, "the window is there");
    if (const QStringList only = app.arguments().mid(2); !only.isEmpty()) {
        w.resize(1536, 792);
        for (const QString &id : only) {
            th.setMode(id);
            emit panes->openPage(essay);
            QTest::qWait(250);
            shot(id + "-shelf");
            emit panes->openPage(page);
            shot(id + "-page");
        }
        return 0;
    }

    for (const sn::Palette &p : sn::palettes()) {
        th.setMode(p.id);
        tabs->setCurrentIndex(2);
        shot(QString(p.id) + "-draw");
        tabs->setCurrentIndex(0);
        shot(QString(p.id) + "-home");
    }

    // ---- the columns: their sizes, the cards of the groups, the buttons under the lists
    {
        auto box = [&](const char *name) { return panes->findChild<QWidget *>(name); };
        const QList<sn::Tree *> lists = panes->findChildren<sn::Tree *>();
        sn::Tree *bags = lists[0], *books = lists[1], *pages = lists[2];
        check(w.width() < 1130 || (box("bags")->width() == 228 && box("books")->width() == 262 && box("sections")->width() == 276), "the columns start as wide as in the design");
        check(w.windowTitle() == "SHIORI" && box("bags")->findChild<QLabel *>("paneHead")->text() == "SHIORI", "the program is called SHIORI");
        for (const char *look : {"dark", "space", "sakura", "washi", "moonlit", "ame"}) {
            th.setMode(look);
            emit panes->openPage(essay);
            QTest::qWait(60);
            auto item = [&](sn::Tree *t, const QString &id) {
                for (QTreeWidgetItemIterator i(t); *i; ++i)
                    if (t->idOf(*i) == id) return *i;
                return static_cast<QTreeWidgetItem *>(nullptr);
            };
            bool under = true;
            for (const QWidget *b : panes->findChildren<QWidget *>("adder")) {
                const QWidget *column = b->parentWidget();
                const auto *list = column->findChild<sn::Tree *>();
                const int top = b->mapTo(column, QPoint(0, 0)).y();
                under = under && top >= list->mapTo(column, QPoint(0, list->height())).y() && top + b->height() <= column->height();
                for (const QWidget *x : column->findChildren<QWidget *>())
                    if (dynamic_cast<const sn::SkinFoot *>(x) && x->isVisible()) under = under && top >= x->mapTo(column, QPoint(0, x->height())).y();
            }
            check(under, QString(look) + ": the buttons stand under the lists and the drawings");
            check(bags->visualItemRect(item(bags, full)).height() > bags->visualItemRect(item(bags, bag)).height(), QString(look) + ": a long name of a bag takes two lines");
            check(pages->verticalScrollBar()->maximum() == 0, QString(look) + ": two rows need no scroll bar");
            // the sides of an open group's card go down to its last book, and close there
            const QRect head = books->visualItemRect(item(books, open)), last = books->visualItemRect(item(books, inside.last()));
            const QImage img = books->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
            const double k = img.width() / double(books->viewport()->width());
            auto differs = [&](int x, int y) { // from what is beside it
                const QColor a = img.pixelColor(int((x + 0.5) * k), int((y + 0.5) * k)), b = img.pixelColor(int((x - 4) * k), int((y + 0.5) * k));
                return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue()) > 12;
            };
            check(differs(12, head.bottom() + 20) && differs(12, last.top() + 10) && !differs(12, last.bottom() - 1), QString(look) + ": an open group is one card around its books");
            check(last.height() > books->visualItemRect(item(books, inside.first())).height(), QString(look) + ": which ends under the last one");
        }
        // a bag in the colour of the open row can still be seen in it
        for (const char *look : {"sakura", "washi", "moonlit", "ame", "dark"}) {
            th.setMode(look);
            emit panes->openPage(page);
            QTest::qWait(60);
            QRect at;
            for (QTreeWidgetItemIterator i(bags); *i; ++i)
                if (bags->idOf(*i) == bag) at = bags->visualItemRect(*i);
            const QImage img = bags->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
            const double k = img.width() / double(bags->viewport()->width());
            const QColor fill = img.pixelColor(int(68 * k), int(at.center().y() * k));
            int seen = 0, all = 0;
            for (int y = at.center().y() - 14; y < at.center().y() + 14; ++y)
                for (int x = 28; x < 54; ++x, ++all) {
                    const QColor c = img.pixelColor(int(x * k), int(y * k));
                    seen += std::abs(c.red() - fill.red()) + std::abs(c.green() - fill.green()) + std::abs(c.blue() - fill.blue()) > 90;
                }
            check(seen * 3 > all, QString(look) + QString(": the open bag's picture can be seen (%1 of %2)").arg(seen).arg(all));
        }
        th.setMode("shuttle");
        emit panes->openPage(page);
        QTest::qWait(60);
        {
            const QWidget *head = box("sections")->findChild<QWidget *>("head");
            const QImage img = const_cast<QWidget *>(head)->grab().toImage().convertToFormat(QImage::Format_RGB32);
            const double k = img.width() / double(head->width());
            int dark = 0;
            for (int y = 14; y < 36; ++y)
                for (int x = 14; x < 36; ++x) dark += img.pixelColor(int(x * k), int(y * k)).lightness() < 90;
            check(dark > 120, QString("shuttle: a white book can be seen on the white head (%1)").arg(dark));
        }
        emit panes->openPage(essay);
        QTest::qWait(60);
        // the dots of a section open its menu, and do not close it
        const auto *row = pages->topLevelItem(0);
        bool shown = false;
        QTimer::singleShot(250, &w, [&] {
            if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                for (const QAction *a : m->actions()) shown = shown || a->text() == "Section summary";
                m->close();
            }
        });
        QTest::mouseClick(pages->viewport(), Qt::LeftButton, {}, pages->dotsRect(row).center());
        QTest::qWait(450);
        check(shown && pages->topLevelItem(0)->isExpanded(), "the dots of a section open its menu");
        // new group: one press away, in the menu over the books
        bool group = false;
        QTimer::singleShot(250, &w, [&] {
            if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                for (const QAction *a : m->actions()) group = group || a->text() == "New book group";
                m->close();
            }
        });
        for (QToolButton *b : box("books")->findChildren<QToolButton *>("dots")) b->click();
        check(group, "the dots over the books can make a group");
    }

    // ---- the drawing in the page's corner stays there
    for (const char *look : {"sakura", "washi", "moonlit", "ame"}) {
        th.setMode(look);
        emit panes->openPage(page);
        QTest::qWait(30);
        const QRect corner = view->corner();
        QRegion drawn;
        struct Catch : QObject {
            QRegion *to;
            bool eventFilter(QObject *, QEvent *e) override { if (e->type() == QEvent::Paint) *to += static_cast<QPaintEvent *>(e)->region(); return false; }
        } eye;
        eye.to = &drawn;
        view->viewport()->installEventFilter(&eye);
        const double before = view->mapFromScene(0, 0).y();
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->minimum() + 30);
        const int moved = int(view->mapFromScene(0, 0).y() - before);
        QApplication::sendPostedEvents();
        QApplication::processEvents();
        view->viewport()->removeEventFilter(&eye);
        const QRect vp = view->viewport()->rect();
        const QRegion missed = (QRegion(corner & vp) + (corner.translated(0, moved) & vp)).subtracted(drawn);
        const QRect m = missed.boundingRect();
        check(!corner.isEmpty() && moved < 0 && missed.isEmpty(), QString(look) + QString(": scrolling leaves no trace of the corner's drawing (%1,%2 %3x%4 missed)").arg(m.x()).arg(m.y()).arg(m.width()).arg(m.height()));
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->minimum());
    }
    th.setMode("washi");
    view->setPaper("bg", "#ffffff");
    check(view->corner().isEmpty(), "a page with a colour of its own stays plain");
    view->setPaper("bg", QJsonValue());
    check(!view->corner().isEmpty(), "and has the drawing again without it");

    // ---- which looks there are
    QStringList plain, pictured;
    for (const sn::Palette &p : sn::palettes()) (sn::Skin::of(p.id) ? pictured : plain) << p.id;
    check(plain == QStringList{"light", "dark", "black", "sepia", "mist", "forest", "night"}, "the seven plain looks are there");
    check(pictured == QStringList{"sakura", "washi", "moonlit", "ame", "space", "cockpit", "observatory", "circuit", "reactor", "autumn", "wood", "blackhole", "coder", "rain",
                                  "shuttle", "shuttleDark", "japan", "japanNight"}, "the eighteen with pictures follow: SHIORI's own, then the iPad's");
    for (const QString &id : pictured) {
        const sn::Skin &k = *sn::Skin::of(id);
        QStringList names{k.cardPicture()};
        if (!k.art.isEmpty()) {
            if (k.top) names << k.picture("Top");
            if (k.banner) names << k.picture("Banner");
            if (k.foot) names << k.picture("Foot");
            if (k.paper) names << k.picture("Scene") << k.picture("Corner") << k.picture("Grain");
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
    for (const char *id : {"space", "shuttle", "blackhole", "japan", "sakura", "ame"}) {
        th.setMode(id);
        QTest::qWait(10);
        const QWidget *vp = view->viewport();
        bool all = true;
        for (const QPoint &at : {QPoint(1, 1), QPoint(vp->width() - 2, 1), QPoint(1, vp->height() - 2), vp->rect().center()})
            all = all && w.childAt(vp->mapTo(&w, at)) == vp;
        check(all, QString(id) + ": the pen reaches the page up to its corners");
    }

    // ---- a small window, and a long name
    auto *foot = [&] { for (QWidget *x : w.findChildren<QWidget *>()) if (dynamic_cast<sn::SkinFoot *>(x) && x->parentWidget()->objectName() == "sections") return x; return static_cast<QWidget *>(nullptr); }();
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
    QTest::qWait(30);
    {
        const QWidget *last = w.findChild<QWidget *>("sections");
        const int right = last->mapTo(&w, QPoint(last->width(), 0)).x();
        check(last->isVisible() && right <= w.width(), QString("a small window shows the three columns whole (%1 of %2)").arg(right).arg(w.width()));
        w.resize(1360, 700);
        QTest::qWait(30);
        // (on a small screen, as at GitHub, Windows does not let it get that large)
        check(last->width() == 276 || w.width() < 1130, "and they have their own widths again in a large one");
        w.resize(760, 700);
        QTest::qWait(30);
        check(w.width() == 760, QString("the window goes from large to half a screen in one step (%1)").arg(w.width()));
        w.resize(1360, 700);
        QTest::qWait(30);
        const int large = w.width();
        emit w.findChild<sn::Panes *>()->openAside(essay);
        QTest::qWait(50);
        check(w.width() == large, QString("split view does not make the window larger (%1)").arg(w.width()));
        for (QToolButton *b : w.findChildren<QToolButton *>())
            if (b->toolTip().startsWith("Close")) { b->click(); break; }
        QTest::qWait(50);
        w.resize(760, 700);
        QTest::qWait(30);
        for (QToolButton *b : w.findChildren<QToolButton *>())
            if (!last->isVisible() && b->toolTip() == "Show or hide the columns") { b->click(); break; }
    }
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
    check(cards == 18 && th.mode() == "shuttle", "Theme › With pictures has the eighteen, and a click puts one on");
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
    check(!was.isNull() && was == printed("space") && was == printed("japan") && was == printed("sakura"), "a printed page is the same in every look");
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
    for (const char *look : {"dark", "space", "blackhole", "shuttle", "japan", "sakura", "washi"}) speed(look);

    QTextStream(stdout) << (failed ? QString("%1 FAILED").arg(failed) : QString("all passed")) << Qt::endl;
    return failed ? 1 : 0;
}
