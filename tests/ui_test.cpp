// Drives the real window: typing, drawing, erasing, shapes, undo, links, PDF, print, backup.
// Uses a throwaway data folder and settings.  ui_test [folder-for-screenshots]
#include "canvas/pageview.h"
#include "core/library.h"
#include "sync/syncserver.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include <QApplication>
#include <QClipboard>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QPainter>
#include <QPdfDocument>
#include <QPdfWriter>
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
    QFont ui("Segoe UI");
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
    check(view->scene()->focusItem() != nullptr, "a click starts a text box");
    auto type = [&](const QString &text) {
        for (const QChar ch : text) {
            QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
            QApplication::sendEvent(view, &press);
        }
    };
    type("Karnaugh maps reduce boolean expressions");
    QTest::keyClick(view, Qt::Key_Return);
    type(QString::fromUtf8("خرائط كارنوف تبسّط التعابير المنطقية"));
    QTest::qWait(100);
    check(count("blocks") == 1, "one text box saved");
    const QString html = doc().value("blocks").toArray().at(0).toObject().value("html").toString();
    check(html.contains("Karnaugh") && html.contains(QString::fromUtf8("خرائط")) && html.count("data-id=") == 2,
          "both lines saved, each with its own id");
    view->scene()->clearFocus();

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
    check(tool("Eraser (click again for options)"), "eraser");
    drag({{190, 310}, {190, 350}});
    check(count("strokes") == 2, "eraser removes the stroke it crosses");

    // ---- shapes
    check(tool("Shapes (click again to choose)"), "shape tool");
    drag({{520, 240}, {700, 330}});
    check(count("strokes") == 3, "a line shape");

    // ---- template, page settings, links
    view->insertTemplate("data:image/svg+xml;base64," + QString::fromLatin1(QByteArray(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200\" height=\"120\"><rect x=\"10\" y=\"10\" width=\"180\" "
        "height=\"100\" fill=\"none\" stroke=\"#e9e9ec\" stroke-width=\"3\"/><text x=\"60\" y=\"68\" fill=\"#e9e9ec\" "
        "font-size=\"20\">AND</text></svg>").toBase64()), 200, 120, false);
    check(count("images") == 1, "template placed");
    view->setPaper("a4", true);
    check(doc().value("paper").toObject().value("a4").toBool(), "paper setting saved");
    check(tool("Type"), "back to Type");
    view->copyPageLink();
    check(QApplication::clipboard()->text() == "nlink:" + page, "page link copied");
    view->pasteLink();
    check(count("blocks") == 2, "link pin pasted");
    view->scene()->clearFocus();
    shot("1-dark-page");

    // ---- ribbon tabs and themes
    auto *tabs = w.findChild<QTabBar *>();
    tabs->setCurrentIndex(2);
    shot("2-draw-tab");
    sn::Theme::get().setMode("light");
    tabs->setCurrentIndex(3);
    shot("3-light");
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
                QFont f = g.font();
                f.setPointSize(36);
                g.setFont(f);
                g.drawText(600, 900, QString("Slide %1").arg(i + 1));
            }
        }
        w.importPdf(path, section);
        QTest::qWait(900);
        check(view->isPdfPage() && view->pdfPageCount() == 3, "PDF opens as its own page with 3 pages");
        check(lib.fileIds().size() == 1, "PDF stored once as a file");
        tool("Pen 2");
        drag({{150, 300}, {500, 320}});
        check(count("strokes") == 1, "writing on the PDF");
        shot("5-pdf");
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

    w.hide();
    QTextStream(stdout) << (failed ? QString::number(failed) + " failed" : QString("all passed")) << Qt::endl;
    return failed ? 1 : 0;
}
