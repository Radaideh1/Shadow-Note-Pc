// The highlighter that remembers its colour, words of a PDF, cutting and pasting pictures, code with its colours,
// and the small window.  tools_test [folder-for-screenshots]
#include "clip.h"
#include "canvas/clip.h"
#include "canvas/code.h"
#include "canvas/markdown.h"
#include "canvas/pageview.h"
#include "canvas/smallwindow.h"
#include "core/library.h"
#include "sync/syncserver.h"
#include "ui/mainwindow.h"
#include "ui/panes.h"
#include "ui/theme.h"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeData>
#include <QPainter>
#include <QPdfWriter>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextStream>
#include <QToolButton>

namespace sn { void loadFonts(); }

static int failed = 0;
static void check(bool ok, const QString &what) {
    QTextStream(stdout) << (ok ? "ok    " : "FAIL  ") << what << Qt::endl;
    if (!ok) ++failed;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    const QString shots = app.arguments().value(1);
    QTemporaryDir tmp;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("settings"));
    QStandardPaths::setTestModeEnabled(true);
    sn::loadFonts();
    sn::Library lib;
    lib.setDevice("test");
    lib.open(tmp.filePath("data"));
    QString section;
    for (const char *type : {"bag", "book", "section"}) section = lib.addItem(type, section, type);

    // ---- the colours of code
    {
        auto at = [](const QString &text, const QString &language, const QString &word) {
            const int p = int(text.indexOf(word));
            for (const auto &t : sn::code::tokens(text, language)) if (p >= t.from && p < t.from + t.length) return int(t.kind);
            return -1;
        };
        using K = sn::code::Kind;
        const QString py = "import os\ndef area(r):\n    # the formula\n    return 3.14 * r ** 2\nname = \"SHIORI\"\n";
        check(sn::code::detect(py) == "python", "Python is recognised");
        check(at(py, "python", "import") == int(K::Control) && at(py, "python", "def") == int(K::Keyword) && at(py, "python", "area") == int(K::Function)
                  && at(py, "python", "# the") == int(K::Comment) && at(py, "python", "3.14") == int(K::Number) && at(py, "python", "\"SHIORI") == int(K::String), "its words have their kinds");
        const QHash<QString, QString> samples{
            {"cpp", "#include <iostream>\nint main() {\n  std::cout << \"hi\";\n  return 0;\n}"},
            {"java", "public class Main {\n  public static void main(String[] args) {\n    System.out.println(1);\n  }\n}"},
            {"javascript", "const a = 1;\nfunction f() { console.log(a); }"},
            {"sql", "SELECT name FROM students WHERE id = 3;"},
            {"html", "<!DOCTYPE html>\n<html><body><p class=\"x\">a</p></body></html>"},
            {"css", ".card {\n  color: red;\n}"},
            {"json", "{\n  \"a\": 1,\n  \"b\": [true]\n}"},
            {"csharp", "using System;\nclass A { static void Main() { Console.WriteLine(\"x\"); } }"},
            {"verilog", "module and2(input a, input b, output y);\n  assign y = a & b;\nendmodule"},
            {"matlab", "clc;\nx = linspace(0, 1, 10);\nplot(x, x.^2); xlabel('t');"},
            {"c", "#include <stdio.h>\nint main() {\n  printf(\"hi\");\n}"}};
        for (auto it = samples.begin(); it != samples.end(); ++it) check(sn::code::detect(it.value()) == it.key(), it.key() + " is recognised: " + sn::code::detect(it.value()));
        check(sn::code::detect("just some words\nand more of them") == "text", "ordinary words are no language");
        QString hostile; // never loops for ever, never reaches outside the text
        for (int i = 0; i < 4000; ++i) hostile += QStringLiteral("\"'`/*#\\{<\n$@.9e+")[i * 7 % 17];
        bool inside = true;
        QString longer;
        for (int i = 0; i < 60; ++i) longer += py;
        longer.replace('\n', QChar::LineSeparator);
        QElapsedTimer took;
        took.start();
        for (int i = 0; i < 20; ++i) { sn::code::detect(longer); sn::code::tokens(longer, "python"); }
        const double each = took.nsecsElapsed() / 20e6;
        check(each < 60, QString("300 lines are coloured in %1 ms").arg(each, 0, 'f', 1));
        for (const QString &l : sn::code::languages()) for (const auto &t : sn::code::tokens(hostile, l)) inside &= t.from >= 0 && t.length > 0 && t.from + t.length <= hostile.size();
        check(inside, "any text at all can be coloured");
        check(sn::md::toHtml("```py\nx = 1\n```").contains("-lg-python"), "the language after the fence is kept");
    }

    // ---- a page with a PDF, a picture, words
    const QString file = tmp.filePath("words.pdf");
    {
        QPdfWriter pdf(file);
        pdf.setPageSize(QPageSize(QPageSize::A4));
        pdf.setPageMargins({});
        QPainter g(&pdf);
        g.scale(pdf.resolution() / 72.0, pdf.resolution() / 72.0);
        QFont f("Arial"); // one of the system: it goes into the file as letters
        f.setPixelSize(16);
        g.setFont(f);
        g.drawText(72, 100, "First line of the lecture");
        g.drawText(72, 130, "Second line follows here");
        pdf.newPage();
        g.drawText(72, 100, "Another sheet begins");
    }
    QFile raw(file);
    check(raw.open(QIODevice::ReadOnly), "a PDF with words");
    lib.addFile("fwords", "words.pdf", "application/pdf", raw.readAll(), true);
    QImage blue(200, 100, QImage::Format_RGB32);
    blue.fill(QColor("#3060c0"));
    const QString page = lib.addItem("page", section, "Tools");
    lib.saveLocal(sn::Kind::Doc, {{"id", page}, {"paper", QJsonObject{{"bg", "#ffffff"}}}, {"strokes", QJsonArray()}, {"images", QJsonArray()}, {"pdfs", QJsonArray()},
                                  {"blocks", QJsonArray{QJsonObject{{"id", "box"}, {"x", 100}, {"y", 150}, {"w", 460}, {"html", "<div dir=\"auto\" data-id=\"l1\">mark these words</div>"}}}}});
    const QString other = lib.addItem("page", section, "Other");

    sn::SyncServer server(&lib);
    sn::MainWindow w(&lib, &server);
    w.resize(1400, 860);
    w.show();
    w.activateWindow();
    (void)QTest::qWaitForWindowExposed(&w);
    w.findChild<sn::Panes *>()->setMode(2); // room for the page
    auto *v = w.findChild<sn::PageView *>();
    v->open(page);
    v->setZoom(1);
    app.processEvents();
    auto box = [&](const QString &id) -> sn::TextBox * {
        for (QGraphicsItem *i : v->scene()->items()) if (auto *t = dynamic_cast<sn::TextBox *>(i); t && t->id() == id) return t;
        return nullptr;
    };
    auto send = [&](QWidget *to, QEvent::Type type, QPointF p, Qt::MouseButton button, Qt::MouseButtons held) {
        QMouseEvent e(type, p, to->mapToGlobal(p), button, held, {});
        QApplication::sendEvent(to, &e);
    };
    auto dragOn = [&](QWidget *to, QPointF a, QPointF b) {
        send(to, QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton);
        // the widget itself may move: the pointer goes by the screen
        const QPointF ga = to->mapToGlobal(a), gb = ga + (b - a);
        if (a != b) for (int i = 1; i <= 8; ++i) send(to, QEvent::MouseMove, to->mapFromGlobal(ga + (gb - ga) * i / 8), Qt::NoButton, Qt::LeftButton);
        send(to, QEvent::MouseButtonRelease, to->mapFromGlobal(gb), Qt::LeftButton, Qt::NoButton);
        app.processEvents();
    };
    auto drag = [&](QPointF a, QPointF b) { dragOn(v->viewport(), v->mapFromScene(a), v->mapFromScene(b)); };
    auto html = [&](const QString &id) {
        v->save();
        for (const auto &b : lib.doc(v->pageId()).value("blocks").toArray()) if (b.toObject().value("id") == id) return b.toObject().value("html").toString();
        return QString();
    };
    auto stored = [&] { // what the page holds, without when it was written
        v->save();
        QJsonObject o = lib.doc(v->pageId());
        o.remove("updatedAt");
        o.remove("rev");
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    };
    auto tool = [&](const QString &tip) -> QToolButton * {
        for (QToolButton *b : w.findChildren<QToolButton *>()) if (b->toolTip().startsWith(tip)) return b;
        return nullptr;
    };
    auto shot = [&](const QString &name) { if (!shots.isEmpty()) { app.processEvents(); w.grab().save(QDir(shots).filePath(name + ".png")); } };
    auto front = [&] { // whichever window of the computer is in front
        QT_WARNING_PUSH
        QT_WARNING_DISABLE_DEPRECATED
        if (QApplication::activeWindow() != &w) QApplication::setActiveWindow(&w);
        QT_WARNING_POP
    };
    auto key = [&](Qt::Key k, Qt::KeyboardModifiers m = Qt::ControlModifier) { front(); QTest::keyClick(v->viewport(), k, m); app.processEvents(); if (k == Qt::Key_C || k == Qt::Key_X) copied(); };

    auto clip = [] { return copied()->text(); };
    auto putText = [](const QString &text) { auto *m = new QMimeData; m->setText(text); give(m); };

    // ---- a part painted anew, at a scaling like 125 %: its edges are whole, or lines are left where things moved
    {
        auto paint = [&](const QRect &part) { // on black: what is not painted stays black
            QImage img(v->viewport()->size() * 1.25, QImage::Format_RGB32);
            img.setDevicePixelRatio(1.25);
            img.fill(Qt::black);
            v->viewport()->render(&img, part.topLeft(), part.isNull() ? QRegion() : QRegion(part), {});
            return img;
        };
        const QImage whole = paint({});
        int broken = 0;
        for (int k = 0; k < 8; ++k) {
            const QImage some = paint({401 + k, 403 + k, 101, 103});
            // every pixel is either left alone or painted as in the whole: nothing half way
            for (int y = 0; y < some.height(); ++y)
                for (int x = 0; x < some.width(); ++x)
                    broken += some.pixel(x, y) != qRgb(0, 0, 0) && qGray(whole.pixel(x, y)) - qGray(some.pixel(x, y)) > 20;
        }
        check(broken == 0, QString("no lines at the edge of what is painted anew (%1 pixels)").arg(broken));
    }

    // ---- the highlighter
    auto pickWords = [&](int from, int to) {
        front();
        auto *t = box("box");
        t->setFocus();
        QTextCursor c(t->document());
        c.setPosition(from);
        c.setPosition(to, QTextCursor::KeepAnchor);
        t->setTextCursor(c);
    };
    QToolButton *marker = tool("Highlight (");
    check(marker && marker->toolTip().contains("Ctrl+Shift+H"), "the highlight button names its shortcut");
    pickWords(0, 4);
    marker->click();
    check(html("box").contains("background-color:#fff3a3"), "a press highlights at once: " + html("box"));
    marker->click();
    check(!html("box").contains("background-color"), "another press takes it off");
    const auto before = marker->icon().pixmap(48, 48).toImage();
    v->formatText("highlight", "#c4e3ff");
    check(html("box").contains("#c4e3ff") && marker->icon().pixmap(48, 48).toImage() != before, "a colour that is chosen shows under the marker");
    pickWords(5, 10);
    marker->click();
    check(html("box").count("#c4e3ff") == 2, "and is the one the next press gives");
    pickWords(11, 16);
    key(Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
    check(html("box").count("#c4e3ff") >= 2 && box("box")->textCursor().charFormat().background().color() == QColor("#c4e3ff"), "the keys do the same");

    // ---- pictures
    auto pictures = [&] { return v->data().images; };
    v->scene()->clearFocus();
    v->insertImage(blue, {700, 200});
    check(pictures().size() == 1, "a picture on the page");
    const QRectF first = sn::imageRect(pictures().first());
    drag(first.center(), first.center());
    key(Qt::Key_X);
    check(pictures().isEmpty(), "Ctrl+X takes the picture");
    check(copied()->mimeData()->hasImage(), "other programs get it as a picture");
    drag({650, 480}, {650, 480});
    key(Qt::Key_V);
    check(pictures().size() == 1 && std::abs(sn::imageRect(pictures().first()).left() - 650) < 12 && std::abs(sn::imageRect(pictures().first()).top() - 480) < 30, "Ctrl+V puts it where the click was");
    key(Qt::Key_C);
    const QRectF there = sn::imageRect(pictures().first());
    drag(there.center(), there.center());
    key(Qt::Key_C);
    pickWords(16, 16);
    key(Qt::Key_V);
    v->save();
    check(pictures().size() == 2 && std::count_if(v->data().images.cbegin(), v->data().images.cend(), [](const QJsonObject &o) { return sn::standsInText(o); }) == 1, "while writing it goes into the text");
    putText("kept");
    v->scene()->clearFocus();
    drag(there.center(), there.center());
    key(Qt::Key_D);
    check(pictures().size() == 3 && clip() == "kept", "duplicating leaves the clipboard alone");
    key(Qt::Key_X);
    check(pictures().size() == 2, "the copy is the one in hand");
    while (v->data().images.size() > 0 || v->data().blocks.size() != 1) { const auto n = v->data().images.size(); v->undo(); if (v->data().images.size() == n && n == 0) break; if (v->data().images.isEmpty()) break; }

    // locked: it stays
    if (v->data().images.isEmpty()) { v->scene()->clearFocus(); v->insertImage(blue, {700, 200}); }
    for (QToolButton *b : v->findChildren<QToolButton *>()) if (b->text() == "Lock") b->click();
    const auto many = v->data().images.size();
    key(Qt::Key_X);
    check(v->data().images.size() == many, "a locked picture is not cut");
    for (QToolButton *b : v->findChildren<QToolButton *>()) if (b->text() == "Unlock") b->click();
    key(Qt::Key_X);
    check(v->data().images.size() == many - 1, "unlocked it is");

    // ---- code
    const QString code = "def area(r):\n    return 3.14 * r";
    putText("Here:\n\n```python\n" + code + "\n```\n\nDone");
    v->scene()->clearFocus();
    drag({100, 500}, {100, 500});
    key(Qt::Key_V);
    const QString id = v->data().blocks.last().value("id").toString();
    sn::TextBox *t = box(id);
    QTextBlock line;
    for (auto b = t->document()->begin(); b.isValid(); b = b.next()) if (b.blockFormat().stringProperty(sn::rich::TagProp) == "pre") line = b;
    check(line.isValid() && sn::code::languageOf(line) == "python", "pasted code knows its language");
    auto coloured = [&] { int n = 0; for (const auto &f : line.layout()->formats()) n += f.format.foreground().color() == sn::code::color(sn::code::Kind::Keyword, true); return n; };
    check(coloured() == 1, "and has its colours");
    check(html(id).contains("-lg-python") && !html(id).contains("color:"), "the colours are not stored: " + html(id));
    shot("code");
    // the copy button
    const QRectF card = sn::code::card(line).translated(t->pos());
    drag({card.right() - 40, card.top() + 14}, {card.right() - 40, card.top() + 14});
    check(clip() == code, "the button copies the code: " + clip());
    shot("code-copied");
    {
        const QByteArray was = stored();
        int writes = 0;
        const auto seen = QObject::connect(v, &sn::PageView::saved, [&] { ++writes; });
        v->open(other);
        v->open(page);
        QTest::qWait(700);
        check(stored() == was && writes == 0, QString("looking at code changes nothing (%1)").arg(writes));
        QObject::disconnect(seen);
        t = box(id);
        for (auto b = t->document()->begin(); b.isValid(); b = b.next()) if (b.blockFormat().stringProperty(sn::rich::TagProp) == "pre") line = b;
        check(sn::code::languageOf(line) == "python" && sn::code::textOf(line) == code, "it is read back as it was");
    }
    // typing in it
    front();
    t->setFocus();
    QTextCursor c(line);
    c.movePosition(QTextCursor::EndOfBlock);
    t->setTextCursor(c);
    key(Qt::Key_Return, Qt::NoModifier);
    QTest::keyClicks(v->viewport(), "x");
    check(sn::code::textOf(t->textCursor().block()) == code + "\n    x", "the next line begins as far in");
    // lines made into code, and back
    v->insertHtml("<div dir=\"auto\" data-id=\"c1\">int a = 1;</div><div dir=\"auto\" data-id=\"c2\">int b = 2;</div>", {700, 500}, 400);
    t = box(v->data().blocks.last().value("id").toString());
    front();
    t->setFocus();
    c = QTextCursor(t->document());
    c.select(QTextCursor::Document);
    t->setTextCursor(c);
    key(Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
    check(t->document()->blockCount() == 1 && sn::code::textOf(t->document()->begin()) == "int a = 1;\nint b = 2;", "selected lines become one piece of code");
    check(sn::code::card(t->document()->begin()).top() >= 0 && sn::code::card(t->document()->begin()).bottom() <= t->boundingRect().height(), "the whole card is inside the box");
    v->formatText("language", "cpp");
    check(html(t->id()).contains("-lg-cpp"), "its language can be chosen");
    shot("code-two");
    {
        const int before = t->document()->blockCount();
        key(Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
        check(before == 1 && !html(t->id()).contains("<pre"), "the same keys make it ordinary again");
        v->undoStep();
        check(html(t->id()).contains("<pre") && html(t->id()).contains("-lg-cpp"), "and undo brings the code back: " + html(t->id()));
        QTextDocument old; // as other versions write it: a <pre> for each line
        const sn::rich::Style st{Qt::black, Qt::darkYellow, Qt::gray, 18, 28};
        sn::rich::load(&old, "<pre dir=\"ltr\" data-id=\"a\">one</pre><pre dir=\"ltr\" data-id=\"b\">two</pre><div dir=\"auto\">end</div>", st);
        check(old.blockCount() == 2 && sn::code::textOf(old.begin()) == "one\ntwo", "lines of code that follow each other are one piece");
    }

    // ---- the words of a PDF
    v->scene()->clearFocus();
    const QString pdfPage = lib.addItem("page", section, "Words", {{"kind", "pdf"}});
    lib.saveLocal(sn::Kind::Doc, {{"id", pdfPage}, {"paper", QJsonObject{{"rule", "none"}}}, {"strokes", QJsonArray()}, {"images", QJsonArray()}, {"blocks", QJsonArray()},
                                  {"pdfs", QJsonArray{QJsonObject{{"id", "p1"}, {"file", "fwords"}, {"name", "words"}, {"x", 40}, {"y", 110}, {"w", 794}, {"pages", QJsonArray{QJsonArray{595, 842}, QJsonArray{595, 842}}}}}}});
    v->open(pdfPage);
    v->setZoom(1);
    app.processEvents();
    const auto sheets = sn::pdfRects(v->data().pdfs, true);
    check(sheets.size() == 2, "a PDF of two pages");
    auto on = [&](int n, double x, double y) { const auto &r = sheets[n]; return r.rect.topLeft() + QPointF(x, y) * r.rect.width() / r.points.width(); };
    v->centerOn(on(0, 300, 200));
    const QByteArray untouched = stored();
    drag(on(0, 66, 95), on(0, 400, 95));
    check(v->pdfSelection() == "First line of the lecture", "a drag selects words: " + v->pdfSelection());
    key(Qt::Key_C);
    check(clip() == "First line of the lecture", "Ctrl+C copies them");
    shot("pdf");
    drag(on(0, 66, 95), on(0, 400, 125));
    check(v->pdfSelection() == "First line of the lecture\nSecond line follows here", "over two lines: " + v->pdfSelection());
    const QPoint word = v->mapFromScene(on(0, 80, 125));
    QTest::mouseDClick(v->viewport(), Qt::LeftButton, {}, word);
    check(v->pdfSelection() == "Second", "a double click takes a word: " + v->pdfSelection());
    key(Qt::Key_Escape, Qt::NoModifier);
    check(v->pdfSelection().isEmpty(), "Escape lets go");
    v->setZoom(0.5);
    v->centerOn((sheets[0].rect.bottomLeft() + sheets[1].rect.topRight()) / 2);
    drag(on(0, 66, 125), on(1, 400, 95));
    check(v->pdfSelection() == "Second line follows here\nAnother sheet begins", "from one page into the next: " + v->pdfSelection());
    v->setZoom(1);
    v->centerOn(on(0, 300, 200));
    check(stored() == untouched, "selecting changes nothing");
    drag(on(0, 90, 95), on(0, 90, 95));
    QTest::keyClicks(v->viewport(), "n");
    check(v->data().blocks.size() == 1, "a click still writes there");
    v->undo();

    // ---- the small window
    v->open(page);
    v->setZoom(1);
    const QByteArray note = stored();
    QToolButton *small = tool("Keep another part");
    check(small && small->toolTip().contains("Ctrl+Shift+M"), "the button of the small window");
    small->click();
    sn::SmallWindow *s = v->smallWindow();
    check(s && small->isChecked(), "it opens, and the button shows it");
    check(s->box().size() == QSize(300, 300) && v->viewport()->width() - s->box().right() - 1 == 16 && s->box().top() == 16, "at the top right");
    const QPointF middle = v->viewportTransform().inverted().map(QPointF(v->viewport()->rect().center()));
    check(QLineF(s->area().center(), middle).length() < 2 && qFuzzyCompare(s->zoom(), v->zoom()), "it shows the middle of the screen");
    s->setCentre({330, 260});
    QRectF area = s->area();
    dragOn(s->handle(), {18, 18}, {78, 58});
    check(QLineF(s->area().center(), area.center() + QPointF(60, 40)).length() < 1.5, "the handle moves what is shown");
    check(QLineF(s->handle()->geometry().center(), v->mapFromScene(s->area().topLeft())).length() < 3, "and stays at the corner of the frame");
    area = s->area();
    dragOn(s, s->content().center(), QPointF(s->content().center()) + QPointF(30, 20));
    check(QLineF(s->area().center(), area.center() - QPointF(30, 20)).length() < 1.5 && QLineF(s->handle()->geometry().center(), v->mapFromScene(s->area().topLeft())).length() < 3, "dragging inside moves the frame");
    // writing inside the frame
    s->setCentre({330, 300});
    area = s->area();
    const auto was = s->grab().toImage();
    {
        const auto pen = [&](QEvent::Type type, QPointF at, Qt::MouseButtons held) {
            const QPointF p = v->mapFromScene(at);
            QTabletEvent e(type, QPointingDevice::primaryPointingDevice(), p, v->viewport()->mapToGlobal(p), 0.5, 0, 0, 0, 0, 0, {}, Qt::LeftButton, held);
            QApplication::sendEvent(v->viewport(), &e);
        };
        const QPointF a = area.center() - QPointF(80, 30);
        pen(QEvent::TabletPress, a, Qt::LeftButton);
        for (int i = 1; i <= 16; ++i) pen(QEvent::TabletMove, a + QPointF(i * 9, std::sin(i) * 20), Qt::LeftButton);
        pen(QEvent::TabletRelease, a + QPointF(144, 0), Qt::NoButton);
    }
    check(v->data().strokes.size() == 1, "one can write inside the frame");
    check(s->grab().toImage() != was, "and the ink is in the window at once");
    v->undo();
    // the page moves, the frame stays on its place
    area = s->area();
    v->setZoom(1.5);
    v->verticalScrollBar()->setValue(v->verticalScrollBar()->value() + 60);
    app.processEvents();
    check(s->area() == area && QLineF(s->handle()->geometry().center(), v->mapFromScene(area.topLeft())).length() < 3, "scrolling and zooming keep the frame where it was");
    check(s->box().right() == v->viewport()->width() - 17 && s->box().top() == 16, "and the window too");
    // the wheel
    auto wheel = [&](Qt::KeyboardModifiers m, int by) {
        const QPointF p = s->content().center();
        QWheelEvent e(p, s->mapToGlobal(p), {}, {0, by}, Qt::NoButton, m, Qt::NoScrollPhase, false);
        QApplication::sendEvent(s, &e);
    };
    const int scrolled = v->verticalScrollBar()->value();
    wheel({}, -120);
    check(s->area().top() > area.top() + 20 && v->verticalScrollBar()->value() == scrolled, "the wheel moves what is shown, not the page");
    wheel(Qt::ControlModifier, 400);
    check(s->zoom() > 1.5 && s->area().width() < area.width(), "with Ctrl it zooms");
    for (int i = 0; i < 20; ++i) wheel(Qt::ControlModifier, 400);
    check(s->zoom() == 4, "up to 400 %");
    for (int i = 0; i < 20; ++i) wheel(Qt::ControlModifier, -400);
    check(s->zoom() == 0.25, "down to 25 %");
    s->setZoom(1, s->content().center());
    s->setCentre({-500, -500});
    check(s->area().center() == QPointF(0, 0), "the middle stays on the page");
    s->setCentre({330, 300});
    // moved and sized
    const QPointF grip(s->width() / 2.0, 30);
    dragOn(s, grip, grip + QPointF(-200, 90));
    check(s->box().topLeft() == QPoint(v->viewport()->width() - 16 - 300 - 200, 106), "the bar moves the window");
    const QPointF corner(s->width() - 18, s->height() - 18);
    dragOn(s, corner, corner + QPointF(60, 40));
    check(s->box().size() == QSize(360, 340), "its corner sizes it");
    dragOn(s, grip, grip + QPointF(-5000, -5000));
    check(s->box().topLeft() == QPoint(8, 8), "it stays inside the page");
    dragOn(s, QPointF(s->width() - 18, s->height() - 18), QPointF(20, 20));
    check(s->box().size() == QSize(150, 150), "and does not get too small");
    s->setBox({120, 90, 320, 280});
    v->setZoom(1);
    v->verticalScrollBar()->setValue(0);
    v->horizontalScrollBar()->setValue(0);
    s->setCentre({330, 560});
    s->setBox({820, 60, 380, 320});
    shot("small");
    s->setBox({120, 90, 320, 280});
    s->setCentre({330, 300});
    dragOn(s, QPointF(s->width() / 2.0, 30), QPointF(s->width() / 2.0 + 10, 30));
    const QRect put = s->box();
    area = s->area();
    v->open(other);
    check(s->area() != area, "another page shows its own place");
    v->open(page);
    check(QLineF(s->area().center(), area.center()).length() < 1, "and this one the place it had");
    key(Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
    if (v->smallWindow()) QMetaObject::invokeMethod(small, "click"); // where the test platform gives no shortcuts
    check(!v->smallWindow() && !small->isChecked(), "closed again");
    small->click();
    check(v->smallWindow() && v->smallWindow()->box() == put, "it comes back where it was put");
    for (QToolButton *b : v->smallWindow()->findChildren<QToolButton *>()) if (b->toolTip().startsWith("Close")) b->click();
    app.processEvents();
    bool left = false; // anything of it on the page
    for (QWidget *c : v->viewport()->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) left |= c->isVisible() && (c->size() == QSize(36, 36) || c->objectName() == "smallWindow");
    check(!v->smallWindow() && !small->isChecked() && !left, "its own button closes it");
    const QByteArray after = stored();
    int differs = 0;
    while (differs < note.size() && differs < after.size() && note[differs] == after[differs]) ++differs;
    check(after == note, "the note did not change" + (after == note ? QString() : ": " + QString::fromUtf8(note.mid(std::max(0, differs - 30), 120)) + " / " + QString::fromUtf8(after.mid(std::max(0, differs - 30), 120))));
    if (!shots.isEmpty()) { v->setPaper("bg", "#14161f"); shot("code-dark"); }
    v->close();
    sn::PdfStore::get().forget("fwords");

    QTextStream(stdout) << (failed ? QString("%1 FAILED").arg(failed) : QString("all passed")) << Qt::endl;
    return failed ? 1 : 0;
}
