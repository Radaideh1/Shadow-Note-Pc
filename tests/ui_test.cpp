// Drives the real window: typing, drawing, erasing, shapes, undo, links, PDF, print, backup.
// Uses a throwaway data folder and settings.  ui_test [folder-for-screenshots]
#include "clip.h"
#include "canvas/pageview.h"
#include "core/library.h"
#include "sync/syncserver.h"
#include "ui/mainwindow.h"
#include "ui/panes.h"
#include "ui/theme.h"
#include <QGraphicsTextItem>
#include <QScrollBar>
#include <QApplication>
#include <QClipboard>
#include <QElapsedTimer>
#include <QFile>
#include <QFontDatabase>
#include <QStandardPaths>
#include <QDir>
#include <QDialog>
#include <QGraphicsItem>
#include <QInputDialog>
#include <QTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QPdfDocument>
#include <QPdfWriter>
#include <QPdfSelection>
#include <QPrinter>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>
#include <QToolButton>

namespace sn { void printPage(Library *lib, const PageView &view, QPrinter &printer); }

static int failed = 0;
static void check(bool ok, const QString &name) {
    QTextStream(stdout) << (ok ? "ok   " : "FAIL ") << name << Qt::endl;
    if (!ok) ++failed;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    QTemporaryDir tmp;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("settings"));
    const QString shots = app.arguments().value(1);
    QStandardPaths::setTestModeEnabled(true); // the PDF cache goes to a test folder
    sn::loadFonts();
    check(QFontDatabase::hasFamily("IBM Plex Sans Arabic") && QFontDatabase::hasFamily("Noto Naskh Arabic")
              && QFontDatabase::hasFamily("JetBrains Mono"), "design fonts are built in");
    QFont ui("IBM Plex Sans Arabic");
    ui.setPixelSize(13);
    app.setFont(ui);

    // ---- text format survives a round trip
    {
        const QString html =
            "<div dir=\"auto\" data-id=\"a1\">مرحبا <b>World</b> <i>it</i> <u>u</u> <s>s</s></div>"
            "<h1 dir=\"rtl\" data-id=\"h1x\">عنوان</h1>"
            "<ul dir=\"auto\"><li dir=\"auto\" data-id=\"l1\">one</li><li dir=\"auto\" data-id=\"l2\">two</li></ul>"
            "<div dir=\"ltr\" data-id=\"t1\"><span class=\"todo\" contenteditable=\"false\" data-on=\"1\"></span> done</div>"
            "<div dir=\"auto\" data-id=\"k1\"><a class=\"nlink\" contenteditable=\"false\" data-p=\"pg9\" data-b=\"a1\" href=\"#\">Go</a> "
            "<span style=\"color:#e5534b;font-size:24px\">red</span> <code>x&lt;y</code></div>"
            "<table><tbody><tr><td>A</td><td>B</td></tr><tr><td>C</td><td>D</td></tr></tbody></table>";
        const sn::rich::Style st{Qt::black, Qt::darkYellow, Qt::gray, 18, 28};
        QTextDocument a, b;
        sn::rich::load(&a, html, st);
        const QString once = sn::rich::save(&a);
        sn::rich::load(&b, once, st);
        const QString twice = sn::rich::save(&b);
        check(once == twice, "text: saving twice gives the same HTML");
        for (const char *want : {"مرحبا ", "<b>World</b>", "<i>it</i>", "<u>u</u>", "<s>s</s>", "<h1 dir=\"rtl\" data-id=\"h1x\">",
                                 "<li dir=\"auto\" data-id=\"l2\">two</li>", "data-on=\"1\"", "data-p=\"pg9\" data-b=\"a1\"",
                                 "color:#e5534b", "font-size:24px", "<code>x&lt;y</code>", "<td>D</td></tr></tbody></table>"})
            check(once.contains(QString::fromUtf8(want)), QString("text keeps ") + QString::fromUtf8(want));
        if (failed) QTextStream(stdout) << once << Qt::endl;
    }
    // ---- unknown fields of a stroke survive
    {
        const QJsonObject in{{"id", "s"}, {"t", "hl"}, {"c", "#ffe14d"}, {"w", 18}, {"p", QJsonArray{1, 2, 0.5}}, {"mine", "x"}};
        check(sn::Stroke::fromJson(in).toJson() == in, "stroke keeps unknown fields");
    }

    sn::Library lib;
    lib.setDevice("win-test");
    check(lib.open(tmp.filePath("shadow-data")), "new data folder");
    const QString bag = lib.addItem("bag", {}, "Engineering");
    const QString book = lib.addItem("book", bag, "Digital Logic");
    const QString section = lib.addItem("section", book, "K-maps");
    const QString page = lib.addItem("page", section, "Lecture 1");
    const QString bag2 = lib.addItem("bag", {}, "شخصي");
    lib.setField(bag, "color", "#4f8ff7");
    lib.setField(bag2, "color", "#e5534b");
    lib.setField(book, "color", "#3fbf7f");
    lib.setField(section, "color", "#f08c3a");
    const QString section2 = lib.addItem("section", book, "Flip-flops");
    lib.setField(section2, "color", "#986ee2");

    sn::SyncServer server(&lib);
    server.start(18799);
    sn::MainWindow w(&lib, &server);
    w.resize(1400, 860);
    w.show();
    check(QTest::qWaitForWindowExposed(&w), "window opens");
    QTest::qWait(400);

    auto *view = w.findChild<sn::PageView *>();
    check(view && view->pageId() == page, "the page is open");
    auto tool = [&](const QString &tip) {
        for (QToolButton *b : w.findChildren<QToolButton *>())
            if (b->toolTip() == tip) { b->click(); return true; }
        return false;
    };
    auto shot = [&](const QString &name) {
        if (shots.isEmpty()) return;
        QTest::qWait(350);
        w.grab().save(shots + "/" + name + ".png");
    };
    auto doc = [&] { view->save(); return lib.doc(view->pageId()); };
    auto count = [&](const char *key) { return doc().value(QLatin1String(key)).toArray().size(); };
    auto at = [&](double x, double y) { return view->mapFromScene(QPointF(x, y)); };
    auto drag = [&](const QList<QPointF> &pts) {
        QWidget *vp = view->viewport();
        QTest::mousePress(vp, Qt::LeftButton, {}, at(pts.first().x(), pts.first().y()));
        for (int i = 1; i < pts.size(); ++i)
            for (int k = 1; k <= 8; ++k) {
                const QPointF p = pts[i - 1] + (pts[i] - pts[i - 1]) * (k / 8.0);
                const QPointF local = at(p.x(), p.y());
                QMouseEvent move(QEvent::MouseMove, local, vp->mapToGlobal(local), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(vp, &move);
            }
        QTest::mouseRelease(vp, Qt::LeftButton, {}, at(pts.last().x(), pts.last().y()));
    };

    // ---- typing Arabic and English
    check(tool("Type"), "Type tool");
    QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(90, 125));
    check(view->scene()->focusItem() == nullptr && count("blocks") == 0, "a click on empty paper makes no box");
    auto type = [&](const QString &text) {
        for (const QChar ch : text) {
            QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
            QApplication::sendEvent(view, &press);
        }
    };
    type("K");
    check(view->scene()->focusItem() != nullptr, "the first letter makes the box");
    type("arnaugh maps reduce boolean expressions");
    QTest::keyClick(view, Qt::Key_Return);
    type(QString::fromUtf8("خرائط كارنوف تبسّط التعابير المنطقية"));
    QTest::qWait(100);
    check(count("blocks") == 1, "one text box saved");
    const QString html = doc().value("blocks").toArray().at(0).toObject().value("html").toString();
    check(html.contains("Karnaugh") && html.contains(QString::fromUtf8("خرائط")) && html.count("data-id=") == 2,
          "both lines saved, each with its own id");
    view->scene()->clearFocus();

    // ---- a box is moved by dragging it, not only by its handle
    {
        const QJsonObject was = doc().value("blocks").toArray().at(0).toObject();
        const double x = was.value("x").toDouble(), y = was.value("y").toDouble();
        drag({{x + 60, y + 12}, {x + 160, y + 72}});
        const QJsonObject now = doc().value("blocks").toArray().at(0).toObject();
        check(std::abs(now.value("x").toDouble() - x - 100) < 3 && std::abs(now.value("y").toDouble() - y - 60) < 3, "a text box is dragged from anywhere");
        view->undo();
        QTest::keyClick(view, Qt::Key_Escape);
    }

    // ---- colouring part of an Arabic word keeps it joined, and nothing hidden is saved
    {
        const sn::rich::Style st{Qt::black, Qt::darkYellow, Qt::gray, 40, 60};
        QTextDocument d;
        sn::rich::load(&d, QString::fromUtf8("<div dir=\"auto\" data-id=\"q\">محمد</div>"), st);
        const double plainWidth = d.idealWidth();
        QTextCursor c(&d);
        c.setPosition(1);
        c.setPosition(3, QTextCursor::KeepAnchor);
        QTextCharFormat red;
        red.setForeground(QColor("#e5534b"));
        c.mergeCharFormat(red);
        const double apart = d.idealWidth();
        check(sn::rich::join(&d) && !sn::rich::join(&d), "joiners go in once");
        check(std::abs(d.idealWidth() - plainWidth) < 1.5 && std::abs(apart - plainWidth) > 2,
              QString("part-coloured word keeps its shape (%1 %2 %3)").arg(plainWidth).arg(apart).arg(d.idealWidth()));
        const QString saved = sn::rich::save(&d);
        check(!saved.contains(QChar(0x200D)) && sn::rich::plain(d.toPlainText()) == QString::fromUtf8("محمد"), "the joiners are never saved or copied");
    }

    // ---- ink
    check(tool("Pen 2"), "pick the red pen");
    QList<QPointF> wave;
    for (int i = 0; i <= 24; ++i) wave << QPointF(100 + i * 14, 260 + 22 * std::sin(i / 2.0));
    drag(wave);
    check(count("strokes") == 1, "a stroke is drawn");
    QJsonObject s = doc().value("strokes").toArray().at(0).toObject();
    check(s.value("c") == "#e5534b" && s.value("np").toInt() == 1 && s.value("t") == "pen", "stroke format");
    view->undo();
    check(count("strokes") == 0, "undo");
    view->redo();
    check(count("strokes") == 1, "redo");
    check(tool("Highlighter 1"), "pick a highlighter");
    drag({{95, 140}, {420, 140}});
    check(tool("Pen 3"), "pick the blue pen");
    drag({{120, 330}, {260, 330}});
    check(count("strokes") == 3, "three strokes");
    check(tool("Eraser (press again to stop)"), "eraser");
    drag({{190, 310}, {190, 350}});
    check(count("strokes") == 2, "eraser removes the stroke it crosses");

    // ---- keys
    QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
    check(count("strokes") == 3, "Ctrl+Z puts the erased stroke back");
    QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    check(count("strokes") == 2, "Ctrl+Shift+Z redoes");

    // ---- dragging a pen along the toolbar
    {
        QToolButton *first = nullptr, *third = nullptr;
        for (QToolButton *b : w.findChildren<QToolButton *>()) {
            if (b->toolTip() == "Pen 1") first = b;
            if (b->toolTip() == "Pen 3") third = b;
        }
        auto *tabsNow = w.findChild<QTabBar *>();
        tabsNow->setCurrentIndex(2);
        QTest::qWait(150);
        const QString was = sn::Theme::get().pens().at(0).color;
        const QPoint to = first->mapFromGlobal(third->mapToGlobal(third->rect().center()));
        QTest::mousePress(first, Qt::LeftButton, {}, first->rect().center());
        QMouseEvent move(QEvent::MouseMove, QPointF(to), first->mapToGlobal(QPointF(to)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(first, &move);
        QTest::mouseRelease(first, Qt::LeftButton, {}, to);
        QTest::qWait(150);
        check(sn::Theme::get().pens().at(2).color == was, "a pen dragged along the toolbar moves");
        sn::Theme::get().setPens(sn::Theme::startingPens());
        tabsNow->setCurrentIndex(0);
        QTest::qWait(150);
    }

    // ---- narrow window: the columns float over the page
    {
        auto *panes = w.findChild<sn::Panes *>();
        w.resize(820, 860);
        QTest::qWait(300);
        check(w.width() < 1000 && !panes->isVisible(), "narrow: columns get out of the way");
        for (QToolButton *b : w.findChildren<QToolButton *>())
            if (b->toolTip() == "Show or hide the columns") { b->click(); break; }
        QTest::qWait(200);
        check(panes->isVisible() && view->width() > 700, "narrow: columns open over the page");
        shot("8-narrow");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, QPoint(view->viewport()->width() - 20, 300));
        QTest::qWait(100);
        check(!panes->isVisible(), "narrow: a touch on the page closes them");
        view->scene()->clearFocus();
        w.resize(1400, 860);
        QTest::qWait(300);
        check(panes->isVisible() && view->mapTo(&w, QPoint()).x() >= panes->mapTo(&w, QPoint()).x() + panes->width(), "wide again: columns beside the page");
    }

    // ---- collapsing the columns leaves no empty space, and a new book is ready to write in
    {
        auto *panes = w.findChild<sn::Panes *>();
        auto click = [&](const QString &tip) {
            for (QToolButton *b : w.findChildren<QToolButton *>())
                if (b->toolTip() == tip) { b->click(); break; }
            QTest::qWait(200);
        };
        auto gap = [&] { return view->mapTo(&w, QPoint()).x() - (panes->mapTo(&w, QPoint()).x() + panes->width()); };
        const int wide = view->width();
        click("Show or hide bags and books");
        check(panes->isVisible() && gap() <= 0 && view->width() > wide + 250, QString("sections only: the page takes the room (gap %1)").arg(gap()));
        shot("15-sections-only");
        click("Show or hide the columns");
        check(!panes->isVisible() && view->mapTo(&w, QPoint()).x() < 60, "columns hidden: only the narrow rail remains");
        shot("16-hidden");
        click("Show or hide the columns");
        click("Show or hide bags and books");
        check(panes->isVisible() && view->width() == wide, "columns back as they were");

        const QString kept = view->pageId();
        QTimer::singleShot(300, &w, [] {
            if (auto *d = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) { d->setTextValue("Networks"); d->accept(); }
        });
        panes->newItem("book", bag);
        QTest::qWait(300);
        const QString made = panes->book();
        const auto secs = lib.children(made, {"section"});
        check(lib.item(made).value("title").toString() == "Networks" && secs.size() == 1
                  && lib.children(secs.first().value("id").toString(), {"page"}).size() == 1
                  && view->pageId() == lib.children(secs.first().value("id").toString(), {"page"}).first().value("id").toString(),
              "a new book comes with a section and an open page");
        lib.remove(made);
        QTest::qWait(200);
        view->open(kept);
        panes->reveal(kept);
        // without a window manager a closed dialog does not hand the keyboard back by itself
        w.activateWindow();
        check(QTest::qWaitForWindowActive(&w), "the window has the keyboard again");
    }

    // ---- shapes
    check(tool("Shapes (press again to stop)"), "shape tool");
    drag({{520, 240}, {700, 330}});
    check(count("strokes") == 3, "a line shape");

    // ---- a tool pressed again is put down
    {
        auto *tabsNow = w.findChild<QTabBar *>();
        tabsNow->setCurrentIndex(2);
        for (const char *tip : {"Shapes (press again to stop)", "Eraser (press again to stop)", "Select by drawing around (press again to stop)", "Pen 2"}) {
            tool("Type");
            tool(tip);
            tool(tip);
            QToolButton *type = nullptr;
            for (QToolButton *b : w.findChildren<QToolButton *>())
                if (b->toolTip() == "Type") type = b;
            check(type && type->isChecked(), QString("pressing again puts it down: ") + tip);
        }
        tabsNow->setCurrentIndex(0);
        QTest::qWait(100);
    }

    // ---- the ruled paper is only a background
    {
        sn::TextBox *box = nullptr;
        auto find = [&] {
            for (QGraphicsItem *i : view->scene()->items())
                if (auto *t = dynamic_cast<sn::TextBox *>(i); t && t->toPlainText().contains("Karnaugh")) return t;
            return static_cast<sn::TextBox *>(nullptr);
        };
        const QRectF was = find()->sceneBoundingRect();
        bool same = true;
        for (const char *rule : {"lines-wide", "grid-small", "none", "lines-narrow", "dots", "lines-college"}) {
            view->setPaper("rule", rule);
            box = find();
            same = same && box && box->sceneBoundingRect() == was;
        }
        check(same, "changing the ruling leaves the text where and as it was");
        // the first line across the window, from the top of the page
        QGraphicsTextItem *title = nullptr;
        for (QGraphicsItem *i : view->scene()->items())
            if (auto *t = qgraphicsitem_cast<QGraphicsTextItem *>(i); t && t->textWidth() == 700 && t->pos() == QPointF(64, 22)) title = t;
        auto firstLine = [&] {
            view->verticalScrollBar()->setValue(view->verticalScrollBar()->minimum());
            view->horizontalScrollBar()->setValue(view->horizontalScrollBar()->minimum());
            QTest::qWait(60);
            const QImage img = view->viewport()->grab().toImage();
            const double k = img.devicePixelRatio();
            const int x = int(view->mapFromScene(QPointF(20, 0)).x() * k); // left of the margin line, where no words are
            for (int y = std::max(0, int(view->mapFromScene(QPointF(0, 3)).y() * k)); y < img.height(); ++y)
                if (img.pixel(x, y) != img.pixel(x, y ? y - 1 : 0) && y > 6) return view->mapToScene(QPoint(0, int(y / k))).y();
            return -1.0;
        };
        check(title, "the page has its title");
        if (title) {
            const QString name = title->toPlainText();
            const double one = firstLine();
            title->setPlainText("A title that needs more than one line because it goes on and on, well past the end of the first and into the next");
            const double two = firstLine();
            check(one > 80 && one < 125 && two >= one + 25, QString("the rules start under the title and the date (%1, long title %2)").arg(one).arg(two));
            title->setPlainText(name);
            check(std::abs(firstLine() - one) < 1.5, "and come back up with it");
        }
        check(sn::sheetNumber(0, 0, 6) == 1 && sn::sheetNumber(0, 1, 6) == 2 && sn::sheetNumber(1, 0, 6) == 3
                  && sn::sheetNumber(1, 1, 6) == 4 && sn::sheetNumber(0, 2, 6) == 13, "sheets are numbered 1 over 2, then 3 over 4");
    }

    // ---- a section opens and closes from anywhere on its row
    {
        auto *tree = w.findChild<sn::Panes *>()->findChildren<sn::Tree *>().last();
        auto *row = tree->topLevelItem(0);
        const QString sid = tree->idOf(row), kept = view->pageId();
        const QPoint middle = tree->visualItemRect(row).center();
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, middle);
        QTest::qWait(250);
        row = tree->topLevelItem(0);
        check(!row->isExpanded() && view->pageId() == kept, "a click on the name closes the section");
        check(!lib.item(sid).value("collapsed").toBool(), "closing it is not written to the synced record");
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, middle);
        QTest::qWait(250);
        check(tree->topLevelItem(0)->isExpanded(), "and another opens it");
    }

    // ---- a group holds the books made while working in it
    {
        auto *panes = w.findChild<sn::Panes *>();
        auto *books = panes->findChildren<sn::Tree *>().at(1);
        const QString bag = lib.ancestor(view->pageId(), "bag").value("id").toString(), kept = view->pageId();
        const QString group = lib.addItem("group", bag, "Term 1");
        const QString inner = lib.addItem("book", group, "Circuits");
        QTest::qWait(200);
        auto find = [&](const QString &id) -> QTreeWidgetItem * {
            for (int i = 0; i < books->topLevelItemCount(); ++i)
                if (books->idOf(books->topLevelItem(i)) == id) return books->topLevelItem(i);
            return nullptr;
        };
        auto click = [&](const QString &id) {
            QTest::mouseClick(books->viewport(), Qt::LeftButton, {}, books->visualItemRect(find(id)).center());
            QTest::qWait(QApplication::doubleClickInterval() + 100);
        };
        check(find(group) && find(group)->childCount() == 1 && find(group)->isExpanded(), "a book in a group sits under it");
        click(group);
        check(!find(group)->isExpanded(), "a click closes the group");
        click(group);
        check(find(group)->isExpanded(), "and another opens it");
        QTimer::singleShot(200, [] {
            if (auto *d = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                d->setTextValue("Signals");
                d->accept();
            }
        });
        for (QToolButton *b : panes->findChildren<QToolButton *>())
            if (b->text() == "Book") b->click();
        QTest::qWait(300);
        check(lib.children(group, {"book"}).size() == 2, "+ Book adds into the group being worked in");
        check(!inner.isEmpty() && !lib.item(group).value("collapsed").toBool(), "the group's record is left alone");
        w.activateWindow();
        check(QTest::qWaitForWindowActive(&w), "the window has the keyboard after the name box");
        view->open(kept);
        panes->reveal(kept);
        QTest::qWait(200);
        shot("18-group");
    }

    // ---- template, page settings, links
    view->insertTemplate("data:image/svg+xml;base64," + QString::fromLatin1(QByteArray(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200\" height=\"120\"><rect x=\"10\" y=\"10\" width=\"180\" "
        "height=\"100\" fill=\"none\" stroke=\"#e9e9ec\" stroke-width=\"3\"/><text x=\"60\" y=\"68\" fill=\"#e9e9ec\" "
        "font-size=\"20\">AND</text></svg>").toBase64()), 200, 120, false);
    check(count("images") == 1, "template placed");
    {
        // where everything is, and what the page looks like
        auto places = [&] {
            QStringList l;
            for (QGraphicsItem *i : view->scene()->items()) {
                const QRectF r = i->sceneBoundingRect();
                l << QString("%1 %2 %3 %4 %5").arg(i->type()).arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
            }
            l.sort();
            return l << QString::number(view->zoom()) << QString::number(view->verticalScrollBar()->value()) << QString::number(view->horizontalScrollBar()->value());
        };
        auto look = [&] { QTest::qWait(60); return view->viewport()->grab().toImage(); };
        view->setPaper("a4", false);
        const double zoom = view->zoom();
        const QPoint scrolled(view->horizontalScrollBar()->value(), view->verticalScrollBar()->value());
        view->setZoom(0.4); // several sheets
        const QStringList before = places();
        const QImage plain = look();
        view->setPaper("a4", true);
        const QStringList with = places();
        const QImage guides = look();
        int other = 0;
        for (int y = 0; y < plain.height(); ++y)
            for (int x = 0; x < plain.width(); ++x) other += plain.pixel(x, y) != guides.pixel(x, y);
        check(with == before, "the A4 guides move nothing on the page");
        check(other > 0 && other < plain.width() * plain.height() / 50, QString("they only add their lines and numbers (%1 dots)").arg(other));
        view->setPaper("a4", false);
        const QImage after = look();
        const QStringList then = places();
        // the words in a template are not always drawn to the same dot on Linux
        const QJsonObject tpl = view->data().images.first();
        const QRect lettering = view->mapFromScene(QRectF(tpl.value("x").toDouble() + 55, tpl.value("y").toDouble() + 45, 60, 30)).boundingRect();
        QRect differs;
        for (int y = 0; y < plain.height(); ++y)
            for (int x = 0; x < plain.width(); ++x)
                if (!lettering.contains(x, y) && (after.size() != plain.size() || plain.pixel(x, y) != after.pixel(x, y))) differs |= QRect(x, y, 1, 1);
        QStringList moved;
        for (const QString &one : then) if (!before.contains(one)) moved << one;
        check(differs.isNull() && then == before,
              QString("and leave nothing behind when they are put away (%1,%2 %3x%4 of %5x%6; %7)").arg(differs.x()).arg(differs.y())
                  .arg(differs.width()).arg(differs.height()).arg(after.width()).arg(after.height()).arg(moved.join(" | ")));
        view->setZoom(zoom);
        view->horizontalScrollBar()->setValue(scrolled.x()); // what follows is written where it is on screen
        view->verticalScrollBar()->setValue(scrolled.y());
    }
    view->setPaper("a4", true);
    check(doc().value("paper").toObject().value("a4").toBool(), "paper setting saved");
    check(tool("Type"), "back to Type");
    view->copyPageLink();
    check(copied()->text() == "nlink:" + page, "page link copied");
    view->pasteLink();
    check(count("blocks") == 2, "link pin pasted");
    {
        // pasting with the cursor in a line puts the link in that line
        sn::TextBox *box = nullptr;
        for (QGraphicsItem *i : view->scene()->items())
            if (auto *t = dynamic_cast<sn::TextBox *>(i); t && t->toPlainText().contains("Karnaugh")) box = t;
        box->setFocus();
        QTextCursor c = box->textCursor();
        c.movePosition(QTextCursor::End);
        box->setTextCursor(c);
        view->paste();
        QTest::qWait(100);
        check(count("blocks") == 2 && doc().value("blocks").toArray().at(0).toObject().value("html").toString().contains("data-p=\"" + page),
              "Ctrl+V puts the link inside the line");

        // colour the middle of an Arabic word, then delete through the joint as a person would
        QTextCursor word = box->document()->find(QString::fromUtf8("كارنوف"));
        const int from = word.selectionStart();
        word.setPosition(from + 2);
        word.setPosition(from + 4, QTextCursor::KeepAnchor);
        box->setTextCursor(word);
        view->formatText("color", "#e5534b");
        QTest::qWait(150);
        {
            QTextCursor none = box->textCursor();
            none.clearSelection();
            box->setTextCursor(none);
        }
        shot("17-arabic-colour");
        const int joiners = int(box->toPlainText().count(QChar(0x200D)));
        check(joiners > 0, "a colour inside a word gets joiners on screen");
        QTextCursor after = box->textCursor();
        const int end = box->document()->find(QString::fromUtf8("وف"), from).selectionEnd();
        after.setPosition(end);
        box->setTextCursor(after);
        for (int i = 0; i < 3; ++i) QTest::keyClick(view, Qt::Key_Backspace);
        QTest::qWait(150);
        check(sn::rich::plain(box->toPlainText()).contains(QString::fromUtf8("كار ")), "each Backspace removes one letter");
    }
    view->scene()->clearFocus();
    shot("1-dark-page");

    // ---- a page's own colour shows in the list
    {
        lib.setField(page, "color", "#e46fb4");
        QTest::qWait(200);
        auto *tree = w.findChild<sn::Panes *>()->findChildren<sn::Tree *>().last();
        bool shown = false;
        for (int i = 0; i < tree->topLevelItem(0)->childCount(); ++i) {
            auto *item = tree->topLevelItem(0)->child(i);
            if (tree->idOf(item) == page) shown = item->data(0, sn::Tree::kTint).value<QColor>() == QColor("#e46fb4");
        }
        check(shown, "a coloured page shows its colour");
    }

    // ---- ribbon tabs and themes
    auto *tabs = w.findChild<QTabBar *>();
    tabs->setCurrentIndex(2);
    shot("2-draw-tab");
    sn::Theme::get().setMode("light");
    tabs->setCurrentIndex(3);
    shot("3-light");
    if (!shots.isEmpty()) {
        QTimer::singleShot(500, &w, [&] {
            if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                d->grab().save(shots + "/9-settings-light.png");
                d->reject();
            }
        });
        for (QToolButton *b : w.findChildren<QToolButton *>())
            if (b->toolTip() == "Settings") { b->click(); break; }
    }
    if (!shots.isEmpty()) {
        // the menus, as they open
        auto menuShot = [&](const QString &button, const QString &name) {
            for (QToolButton *b : w.findChildren<QToolButton *>()) {
                if (b->toolTip() != button) continue;
                QTimer::singleShot(500, &w, [&, name] {
                    if (QWidget *p = QApplication::activePopupWidget()) { p->grab().save(shots + "/" + name + ".png"); p->close(); }
                });
                b->click();
                QTest::qWait(100);
                return;
            }
        };
        menuShot("Rule lines", "10-rules");
        menuShot("Page colour", "11-page-colour");
        menuShot("Theme", "12-themes");
        tabs->setCurrentIndex(0);
        menuShot("Font colour", "13-font-colour");
        menuShot("Pen 2", "14-pen");
    }
    sn::Theme::get().setMode("dark");
    tabs->setCurrentIndex(0);

    // ---- split view and seams between ink tiles
    {
        lib.addItem("page", section, "Lecture 2");
        const QString two = lib.children(section, {"page"}).last().value("id").toString();
        check(QMetaObject::invokeMethod(w.findChild<QWidget *>(), "update"), "window alive");
        for (auto *panes : w.findChildren<QToolButton *>())
            if (panes->text() == "Split view") { panes->click(); break; }
        QTest::qWait(200);
        check(w.findChildren<sn::PageView *>().size() == 2, "split view opens the next page");
        tabs->setCurrentIndex(2);
        shot("6-split");
        for (auto *b : w.findChildren<QToolButton *>())
            if (b->text() == "Split view") { b->click(); break; }
        QTest::qWait(200);
        check(w.findChildren<sn::PageView *>().size() == 1, "split view closes");
        lib.remove(two);
        tabs->setCurrentIndex(0);
    }

    // ---- print: only the sheets with something on them
    {
        QPrinter printer(QPrinter::HighResolution);
        printer.setOutputFormat(QPrinter::PdfFormat);
        const QString out = tmp.filePath("out.pdf");
        printer.setOutputFileName(out);
        printer.setFullPage(true);
        printer.setPageSize(QPageSize(QPageSize::A4));
        view->save();
        sn::printPage(&lib, *view, printer);
        QPdfDocument pdf;
        pdf.load(out);
        check(pdf.pageCount() == 1, QString("print gives 1 sheet (%1)").arg(pdf.pageCount()));
        if (!shots.isEmpty() && pdf.pageCount()) pdf.render(0, QSize(600, 849)).save(shots + "/4-print.png");
    }

    // ---- a PDF page
    {
        const QString path = tmp.filePath("in.pdf");
        {
            QPdfWriter writer(path);
            writer.setPageSize(QPageSize(QPageSize::A4));
            QPainter g(&writer);
            for (int i = 0; i < 3; ++i) {
                if (i) writer.newPage();
                QFont f("Arial");
                f.setPointSize(36);
                g.setFont(f);
                g.drawText(600, 900, QString("Slide %1").arg(i + 1));
            }
        }
        w.importPdf(path, section);
        QTest::qWait(900);
        check(view->isPdfPage() && view->pdfPageCount() == 3, "PDF opens as its own page with 3 pages");
        check(lib.fileIds().size() == 1, "PDF stored once as a file");
        tool("Type");
        tool("Pen 2");
        drag({{150, 300}, {500, 320}});
        check(count("strokes") == 1, "writing on the PDF");
        shot("5-pdf");

        {
            auto &store = sn::PdfStore::get();
            const QString fileId = lib.fileIds().first();
            QTest::qWait(600);
            check(!QDir(store.cacheFolder()).entryList({fileId + "_*.png"}).isEmpty(), "PDF pages are kept on disk");
            store.page(fileId, 0, 768);
            QTest::qWait(700);
            store.forget(fileId); // as after a restart: nothing in memory
            check(store.page(fileId, 0, 768).isNull(), "forgotten in memory");
            QTest::qWait(400);
            check(store.page(fileId, 0, 768).width() >= 768, "and read back");
        }

        QPrinter printer(QPrinter::HighResolution);
        printer.setOutputFormat(QPrinter::PdfFormat);
        const QString out = tmp.filePath(QString::fromUtf8("تصدير.pdf"));
        printer.setOutputFileName(out);
        printer.setFullPage(true);
        printer.setPageSize(QPageSize(QPageSize::A4));
        view->save();
        sn::printPage(&lib, *view, printer);
        QPdfDocument saved;
        saved.load(out);
        check(saved.pageCount() == 3, "exported PDF has its 3 pages");
        check(saved.getAllText(0).text().contains("Slide 1") && saved.getAllText(2).text().contains("Slide 3"),
              "PDF pages stay vector (their text is still text)");
        if (!shots.isEmpty() && saved.pageCount()) saved.render(0, QSize(600, 849)).save(shots + "/7-export.png");
    }

    // ---- tree: move, bin, restore
    const auto binBefore = lib.deletedItems().size();
    lib.remove(section2);
    check(lib.children(book).size() == 1 && lib.deletedItems().size() == binBefore + 1, "delete goes to the bin");
    lib.restore(section2);
    check(lib.children(book).size() == 2, "restore");
    lib.move(book, bag2);
    check(lib.item(book).value("parentId").toString() == bag2, "move to another bag");
    lib.move(bag2, book);
    check(lib.item(bag2).value("parentId").toString().isEmpty(), "never moved inside itself");

    // ---- backup round trip
    {
        const QString backup = tmp.filePath("b.json");
        check(lib.exportBackup(backup), "backup written");
        sn::Library other;
        other.setDevice("win-other");
        other.open(tmp.filePath("restored"));
        int n = 0;
        check(other.importBackup(backup, &n) && other.liveCount("page") == lib.liveCount("page")
                  && other.doc(page) == lib.doc(page) && other.fileIds().size() == 1, "backup restores everything");
    }

    // ---- pages reach the disk in the background, the newest copy last
    {
        const QString id = "bg" + sn::newId();
        for (int i = 0; i < 40; ++i) lib.saveLocal(sn::Kind::Doc, {{"id", id}, {"n", i}});
        check(lib.doc(id).value("n").toInt() == 39, "a page just saved is read from memory");
        check(lib.flush(), "everything written");
        QFile f(lib.dir() + "/docs/" + id + ".json");
        check(f.open(QIODevice::ReadOnly)
                  && QJsonDocument::fromJson(f.readAll()).object().value("rec").toObject().value("n").toInt() == 39,
              "the disk has the newest copy");
    }

    // ---- a busy page stays quick
    {
        lib.addItem("page", section, "Busy");
        const QString busy = lib.children(section, {"page"}).last().value("id").toString();
        QJsonArray strokes;
        for (int i = 0; i < 2000; ++i) {
            QJsonArray p;
            const double x = 80 + (i % 40) * 18, y = 130 + (i / 40) * 16;
            for (int k = 0; k < 20; ++k) p << x + k * 0.7 << y + 5 * std::sin(k / 2.0) << 0.5;
            strokes << QJsonObject{{"id", sn::newId()}, {"t", "pen"}, {"c", "auto"}, {"w", 2}, {"p", p}};
        }
        lib.saveLocal(sn::Kind::Doc, {{"id", busy}, {"strokes", strokes}});
        QElapsedTimer t;
        t.start();
        view->open(busy);
        view->viewport()->repaint();
        const qint64 first = t.elapsed();
        check(first < 1500, QString("2000 strokes open and draw in %1 ms").arg(first));
    }

    // ---- the whole screen, and back to the window that was
    {
        QToolButton *full = nullptr;
        for (QToolButton *b : w.findChildren<QToolButton *>()) if (b->toolTip() == "Full screen (F11)") full = b;
        w.showNormal();
        w.resize(860, 600); // Windows makes one that is wider than the screen smaller on the way back
        w.move(30, 40);
        QTest::qWait(60);
        for (const bool large : {false, true}) {
            if (large) w.showMaximized(); else w.showNormal();
            QTest::qWait(60);
            const QSize was = w.size();
            view->setFocus();
            QTest::keyClick(view, Qt::Key_F11);
            QTest::qWait(60);
            const bool on = w.isFullScreen() && full && full->isChecked();
            w.hide();
            w.showFromTray();
            QTest::qWait(60);
            const bool stays = w.isFullScreen();
            QTest::keyClick(view, Qt::Key_F11);
            QTest::qWait(60);
            check(on && stays && !w.isFullScreen() && !full->isChecked() && w.isMaximized() == large && w.size() == was,
                  QString("F11 fills the screen and goes back to the %1 window (%2 %3 %4 %5, %6x%7 was %8x%9)").arg(large ? "maximized" : "same")
                      .arg(on).arg(stays).arg(w.isFullScreen()).arg(w.isMaximized()).arg(w.width()).arg(w.height()).arg(was.width()).arg(was.height()));
        }
        w.showNormal();
    }

    w.hide();
    QTextStream(stdout) << (failed ? QString::number(failed) + " failed" : QString("all passed")) << Qt::endl;
    return failed ? 1 : 0;
}
