// Writing: tables, formulas, what comes from ChatGPT, direction keys and copying a style.
#include "canvas/formulas.h"
#include "canvas/markdown.h"
#include "canvas/pageview.h"
#include "canvas/tables.h"
#include "core/library.h"
#include "sync/syncserver.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include <QApplication>
#include <QClipboard>
#include <QJsonArray>
#include <QKeyEvent>
#include <QMimeData>
#include <QPdfDocument>
#include <QDialog>
#include <QPlainTextEdit>
#include <QTimer>
#include <QPrinter>
#include <QSettings>
#include <QStandardPaths>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextList>
#include <QTextStream>
#include <QToolButton>

namespace sn { void printPage(Library *lib, const PageView &v, QPrinter &printer); void loadFonts(); }

static int failed = 0;
static void check(bool ok, const QString &what) {
    QTextStream(stdout) << (ok ? "ok    " : "FAIL  ") << what << Qt::endl;
    if (!ok) ++failed;
}

static const char *kAnswer = R"TXT(أكيد. بدنا نشتق:

\\[ y=\frac{1}{x}[C_1\cos(2\ln x)+C_2\sin(2\ln x)] \\]

سنستخدم **Product Rule** لأن عندنا دالتين مضروبتين ببعض.

### **الخطوة 1: نحدد الدالتين**

\\[ u=\frac{1}{x} \\]

### **الخطوة 2: نشتق&#x20;**\\(u\\)

\\[ \boxed{u'=-x^{-2}=-\frac{1}{x^2}} \\]

\\[ \begin{aligned} y'={}&-\frac{1}{x^2}[C_1\cos(2\ln x)+C_2\sin(2\ln x)]\\\ &+\frac{1}{x}\left[-\frac{2C_1}{x}\sin(2\ln x)+\frac{2C_2}{x}\cos(2\ln x)\right] \end{aligned} \\]

\\[ \boxed{ \begin{aligned} y'=\frac{1}{x^2}\big[& -C_1\cos(2\ln x)-C_2\sin(2\ln x)\\\ &-2C_1\sin(2\ln x)+2C_2\cos(2\ln x) \big] \end{aligned} } \\]

**ملاحظة مهمة للامتحان:** عند اشتقاق \\(\ln x\\)، لا تنسَ أن مشتقته هي:

\\[ \frac{d}{dx}(\ln x)=\frac{1}{x} \\]

وهذا هو سبب ظهور \\(\frac{2}{x}\\) عند اشتقاق \\(2\ln x\\).)TXT";

static const char *kTable = R"TXT(| الرمز | العنصر | English | من وين بتجيبه | المستوى | أعلى نسبة | شو نعمل فيه؟ |
|---|---|:---:|---|---|---|---|
| **Cu** | نحاس | Copper | الكوكب الأول والثالث | 1 | 82% | بيع نصفه |
| Fe | حديد | Iron | كل الكواكب تقريباً | 2 | 64% | خليه للبناء |
| Ti | تيتانيوم | Titanium | من المستوى الخامس وطالع | 5 | 31% | لا تبيعه أبداً |)TXT";

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const QString shots = argc > 1 ? argv[1] : QString();
    QApplication::setStyle("Fusion");
    QTemporaryDir tmp;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("settings"));
    QStandardPaths::setTestModeEnabled(true);
    sn::loadFonts();
    QFont ui("IBM Plex Sans Arabic");
    ui.setPixelSize(13);
    app.setFont(ui);
    const sn::rich::Style st{Qt::white, QColor("#7cc4ff"), Qt::gray, 18, 28};
    auto twice = [&](const QString &html, QString *once) {
        QTextDocument a, b;
        sn::rich::load(&a, html, st);
        *once = sn::rich::save(&a);
        sn::rich::load(&b, *once, st);
        return sn::rich::save(&b) == *once;
    };
    auto has = [](const QString &s, const char *what) { return s.contains(QString::fromUtf8(what)); };

    // ---- stored tables
    {
        const QString html = "<table dir=\"rtl\" data-id=\"x-nb\"><tbody>"
            "<tr><th style=\"width:50%\">A</th><th style=\"width:30%\">B</th><th style=\"width:20%\">C</th></tr>"
            "<tr><td rowspan=\"2\">1</td><td colspan=\"2\" style=\"background-color:rgba(79,143,247,0.24)\">2</td></tr>"
            "<tr><td dir=\"rtl\" style=\"text-align:center\">3</td><td><div dir=\"auto\" data-id=\"q1\">x</div><ul dir=\"auto\"><li dir=\"auto\" data-id=\"q2\">y</li></ul></td></tr>"
            "</tbody></table>";
        QString out;
        check(twice(html, &out), "table: saving twice gives the same HTML");
        for (const char *want : {"<table dir=\"rtl\" data-id=\"x-nb\">", "<th style=\"width:50%\" data-id=\"x-w50\">A</th>", "rowspan=\"2\" data-id=\"x-r2\">1<",
                                 "colspan=\"2\" style=\"background-color:rgba(79,143,247,0.24)\">2<", "<td dir=\"rtl\" style=\"text-align:center\" data-id=\"x-ac\">3</td>",
                                 "<li dir=\"auto\" data-id=\"q2\">y</li>"})
            check(has(out, want), QString("table keeps ") + want);
        // what the web version leaves of it: no rowspan, no widths, no alignment, the ids kept
        QString web = out;
        web.remove(QRegularExpression(" rowspan=\"\\d+\"")).remove(QRegularExpression("width:\\d+%;?|text-align:\\w+;?")).remove(" style=\"\"");
        QString back;
        twice(web, &back);
        check(back == out, "a table changed by the web version comes back whole");
        if (failed) QTextStream(stdout) << out << "\n" << back << Qt::endl;
        QTextDocument d;
        sn::rich::load(&d, out, st);
        auto *t = qobject_cast<QTextTable *>(d.rootFrame()->childFrames().value(0));
        check(t && t->rows() == 3 && t->columns() == 3 && t->cellAt(0, 2).firstCursorPosition().block().text() == "A", "right-to-left table: its first column is at the right");
    }

    // ---- formulas
    {
        QString out;
        check(twice(QString::fromUtf8("<div dir=\"auto\" data-id=\"a\">عند \\(\\frac{2}{x}\\) فقط</div><div dir=\"ltr\" data-id=\"b\">\\[a&lt;b\\]</div><pre dir=\"ltr\" data-id=\"c\">\\(no\\)</pre>"), &out),
              "formula: saving twice gives the same HTML");
        check(has(out, "عند \\(\\frac{2}{x}\\) فقط") && has(out, "\\[a&lt;b\\]") && has(out, ">\\(no\\)</pre>"), "formulas are kept as their LaTeX");
        const auto &big = sn::tex::layout("\\frac{a}{b}", 20, true), &small = sn::tex::layout("\\frac{a}{b}", 20, false);
        check(big.ascent > small.ascent && big.width > 5 && big.descent > 3, "a formula has a size");
        for (const char *bad : {"", "{", "}", "\\frac", "\\left(", "\\right)", "\\begin{matrix}", "\\end{x}", "a&b\\\\", "^", "_", "\\sqrt[", "\\\\", "\\", "x^", "{{{{", "&&&", "\\begin", "\\left\\{\\frac{1}{", "\\limits", "$"})
            sn::tex::layout(bad, 18, true);
        sn::tex::layout(QString("{").repeated(5000), 18, true);
        sn::tex::layout(QString("\\frac{1}{").repeated(3000), 18, true);
        sn::tex::layout(QString("\\sqrt{x+").repeated(200), 18, true);
        check(true, "broken LaTeX does no harm");
    }

    // ---- Markdown
    {
        const QString html = sn::md::toHtml(QString::fromUtf8(kAnswer));
        check(sn::md::looksLike(QString::fromUtf8(kAnswer)) && !sn::md::looksLike("Costs $5 and $10, x*y*z and a_b_c") && !sn::md::looksLike("Hello\nworld - 3"), "Markdown is told from plain words");
        check(html.count("\\[") == 6 && html.count("\\(") == 4 && !html.contains("**") && !html.contains("#x20") && has(html, "<b>Product Rule</b>")
                  && html.count("<h3") == 2, "ChatGPT's answer is read");
        const QString lists = sn::md::toHtml("1. one\n   - in\n   - in2\n2. two\n\n\\[x\\]\n\n3. three\n\n- [x] done\n- [ ] not\n\n> said\n\n```cpp\nint a = b*c*d; // \\(x\\)\n```\nsee https://a.b/c_d_e.\n\n---\n");
        check(has(lists, "<ol dir=\"auto\"><li dir=\"auto\">one</li><ul dir=\"auto\"><li dir=\"auto\">in</li>") && lists.count("<ol") == 1 && has(lists, "two<br>\\[x\\]</li>"),
              "lists inside lists, a formula inside an item");
        check(has(lists, "data-on=\"1\"") && has(lists, "<blockquote dir=\"auto\">said") && has(lists, "int a = b*c*d; // \\(x\\)</pre>") && has(lists, "https://a.b/c_d_e</a>.") && has(lists, "<hr>"),
              "to-dos, quotes, code, links and rules");
        const QString tab = sn::md::toHtml(QString::fromUtf8(kTable));
        check(has(tab, "<table dir=\"rtl\">") && tab.count("<th") == 7 && tab.count("<tr>") == 4 && has(tab, "<th style=\"text-align:center\">English</th>") && has(tab, "<b>Cu</b>"), "a Markdown table");
        check(sn::md::toHtml("a\tb\tc\n1\t2\t3").count("<td>") == 6, "lines with tabs are a table");
        check(sn::md::toHtml("[\n x = \\frac{1}{2}\n]\nwith ( \\alpha ) too").count("\\alpha\\)") == 1 && has(sn::md::toHtml("[\nx = \\frac{1}{2}\n]"), "\\[x = \\frac{1}{2}\\]"), "formulas that lost their backslashes");
        if (failed) QTextStream(stdout) << html << "\n" << lists << "\n" << tab << Qt::endl;
    }

    // ---- HTML from web pages and Word
    {
        const QString katex = "<p>so <span class=\"katex\"><span class=\"katex-mathml\"><math xmlns=\"x\"><semantics><mrow><mi>x</mi></mrow>"
            "<annotation encoding=\"application/x-tex\">\\frac{1}{x}</annotation></semantics></math></span><span class=\"katex-html\" aria-hidden=\"true\">1x</span></span> ok</p>"
            "<table><thead><tr><th>\n<p>H</p>\n</th></tr></thead><tbody><tr><td rowspan=2><p>1</p><p>2</p></td></tr></tbody></table>";
        const QString out = sn::rich::cleanPaste(katex);
        check(has(out, "so \\(\\frac{1}{x}\\) ok") && !has(out, "1x<") && has(out, "<th>") && !has(out, "<br>"), "a page with KaTeX and a table");
        const QString mathml = sn::rich::cleanPaste("<math display=\"block\"><mfrac><mi>a</mi><msup><mi>b</mi><mn>2</mn></msup></mfrac><mo>=</mo><msqrt><mi>c</mi></msqrt></math>");
        check(has(mathml, "\\[\\frac{a}{{b}^{2}}=\\sqrt{c}\\]"), "MathML becomes LaTeX");
        const QString word = sn::rich::cleanPaste("<p class=MsoListParagraph style='mso-list:l0 level1 lfo1'><![if !supportLists]><span style='mso-list:Ignore'>1.<span>&nbsp; </span></span><![endif]>first</p>"
            "<p class=MsoListParagraph style='mso-list:l0 level1 lfo1'><span style='mso-list:Ignore'>2.</span>second</p><p>after</p>");
        check(word.count("<li") == 2 && word.count("<ol") == 1 && has(word, ">first</li>") && !has(word, "<li dir=\"auto\">after"), "Word's lists stay lists");
        check(!has(sn::rich::cleanPaste("<b style=\"font-weight:normal\"><p>x</p></b>"), "<b>"), "Google Docs' wrapper makes nothing bold");
        if (failed) QTextStream(stdout) << out << "\n" << mathml << "\n" << word << Qt::endl;
    }

    // ---- in the window
    sn::Library lib;
    lib.setDevice("win-test");
    lib.open(tmp.filePath("data"));
    const QString bag = lib.addItem("bag", {}, "Maths"), book = lib.addItem("book", bag, "Calculus"), section = lib.addItem("section", book, "ODE");
    const QString page = lib.addItem("page", section, "Euler");
    sn::SyncServer server(&lib);
    sn::MainWindow w(&lib, &server);
    w.resize(1500, 1000);
    w.show();
    check(QTest::qWaitForWindowExposed(&w), "window opens");
    w.activateWindow();
    QTest::qWait(300);
    auto *view = w.findChild<sn::PageView *>();
    auto *tabs = w.findChild<QTabBar *>();
    auto at = [&](double x, double y) { return view->mapFromScene(QPointF(x, y)); };
    auto blocks = [&] { view->save(); return lib.doc(view->pageId()).value("blocks").toArray(); };
    auto html = [&] { return blocks().last().toObject().value("html").toString(); };
    auto key = [&](int code, Qt::KeyboardModifiers mods = {}, const QString &text = {}, quint32 scan = 0, quint32 vk = 0) {
        QKeyEvent down(QEvent::KeyPress, code, mods, scan, vk, 0, text), up(QEvent::KeyRelease, code, mods, scan, vk, 0, text);
        QApplication::sendEvent(view, &down);
        QApplication::sendEvent(view, &up);
    };
    auto type = [&](const QString &text) { for (QChar c : text) key(0, {}, QString(c)); };
    auto shot = [&](const QString &name) {
        if (shots.isEmpty()) return;
        QTest::qWait(250);
        w.grab().save(shots + "/" + name + ".png");
    };
    auto copy = [](const QString &text, const QString &rich = {}) {
        auto *m = new QMimeData;
        m->setText(text);
        if (!rich.isEmpty()) m->setHtml(rich);
        QApplication::clipboard()->setMimeData(m);
    };
    auto fresh = [&](double y = 125) { // an empty page with the caret on it
        view->scene()->clearFocus();
        lib.addItem("page", section, "T");
        view->open(lib.children(section, {"page"}).last().value("id").toString());
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(90, y));
    };
    auto cursor = [&] { return view->textCursorNow(); };
    auto box = [&] { for (QGraphicsItem *i : view->scene()->items()) if (auto *t = dynamic_cast<sn::TextBox *>(i)) return t; return static_cast<sn::TextBox *>(nullptr); };
    auto select = [&](int from, int to) { QTextCursor c = cursor(); c.setPosition(from); c.setPosition(to, QTextCursor::KeepAnchor); box()->setTextCursor(c); };
    auto button = [&](const QString &tip) -> QToolButton * { for (auto *b : w.findChildren<QToolButton *>()) if (b->toolTip().startsWith(tip)) return b; return nullptr; };

    view->open(page);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(90, 125));
    copy(QString::fromUtf8(kAnswer));
    key(Qt::Key_V, Qt::ControlModifier);
    check(blocks().size() == 1 && html().count("\\[") == 6 && html().count("<h3") == 2, "ChatGPT's answer pasted on the page");
    shot("t1-chatgpt");

    fresh();
    copy(QString::fromUtf8(kTable));
    key(Qt::Key_V, Qt::ControlModifier);
    check(box() && sn::tbl::widest(box()->document()) == 7 && box()->textWidth() >= 640, "a table pasted from ChatGPT, in a box wide enough");
    check(!tabs->isTabVisible(4), "no Table tab before the cursor is in the table");
    if (box()) {
        box()->setFocus();
        auto *t = qobject_cast<QTextTable *>(box()->document()->rootFrame()->childFrames().value(0));
        box()->setTextCursor(t->cellAt(1, 5).firstCursorPosition());
        emit view->stateChanged();
        check(tabs->isTabVisible(4), "the Table tab comes with the cursor");
        tabs->setCurrentIndex(4);
        shot("t2-table");
        // its commands
        const int rows = t->rows(), cols = t->columns();
        button("Insert a row below")->click();
        button("Insert a row above")->click();
        check(t->rows() == rows + 2, "rows above and below");
        button("Insert a column on the left")->click();
        button("Insert a column on the right")->click();
        check(t->columns() == cols + 2, "columns left and right");
        view->formatText("col-");
        view->formatText("row-");
        view->formatText("select-row");
        check(cursor().hasComplexSelection(), "select a row");
        view->formatText("shade", "#3c4f8ff7");
        view->formatText("align", "center");
        select(t->cellAt(1, 0).firstPosition(), t->cellAt(2, 1).lastPosition());
        view->formatText("merge");
        check(t->cellAt(1, 0).rowSpan() == 2 && t->cellAt(1, 0).columnSpan() == 2, "merge cells");
        shot("t3-merged");
        view->formatText("split");
        check(t->cellAt(1, 0).rowSpan() == 1 && t->cellAt(1, 0).columnSpan() == 1, "split them again");
        view->formatText("split");
        check(t->columns() == cols + 2 && t->cellAt(0, 0).columnSpan() == 2, "split a plain cell in two");
        view->formatText("borders");
        check(html().contains("data-id=\"x-nb\""), "hide borders");
        view->formatText("borders");
        const QString before = html();
        view->formatText("turn");
        check(html().contains("<table>") && cursor().currentTable(), "a table turned left to right");
        view->formatText("turn");
        check(html() == before, "and back, the same");
        if (html() != before) QTextStream(stdout) << before << "\n" << html() << Qt::endl;
        // undo takes it back step by step
        for (int i = 0; i < 40 && box()->document()->isUndoAvailable(); ++i) box()->document()->undo();
        t = qobject_cast<QTextTable *>(box()->document()->rootFrame()->childFrames().value(0));
        check(t && t->rows() == rows && t->columns() == cols, "undo brings the table back as it was pasted");
        // Tab goes from cell to cell, from the right
        box()->setTextCursor(t->cellAt(0, cols - 1).firstCursorPosition());
        key(Qt::Key_Tab, {}, "\t");
        check(cursor().selectedText() == QString::fromUtf8("العنصر"), "Tab goes to the next cell, to the left");
        box()->setTextCursor(t->cellAt(rows - 1, 0).firstCursorPosition());
        key(Qt::Key_Tab, {}, "\t");
        check(t->rows() == rows + 1, "Tab in the last cell adds a row");
        // the line between two columns can be dragged
        const auto x = sn::tbl::edges(t);
        check(x.size() == cols + 1 && std::is_sorted(x.begin(), x.end()), "the column lines are known");
        if (x.size() == cols + 1) {
            const QPointF line = box()->mapToScene(QPointF(x[2], 60));
            QTest::mousePress(view->viewport(), Qt::LeftButton, {}, at(line.x(), line.y()));
            for (int i = 1; i <= 5; ++i) {
                const QPointF p = at(line.x() + i * 8, line.y());
                QMouseEvent move(QEvent::MouseMove, p, view->viewport()->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(view->viewport(), &move);
            }
            QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, at(line.x() + 40, line.y()));
            check(std::abs(sn::tbl::edges(t)[2] - x[2] - 40) < 4, "a column line is dragged");
        }
        // copied as a table, for us and for others
        view->formatText("select-table");
        key(Qt::Key_C, Qt::ControlModifier);
        const QMimeData *m = QApplication::clipboard()->mimeData();
        check(m->text().contains('\t') && m->html().contains("<table border=\"1\"") && m->hasFormat("application/x-shadownote-text"), "a table is copied as a table");
        view->formatText("table-");
        check(!html().contains("<table"), "delete the table");
        check(!tabs->isTabVisible(4) && tabs->currentIndex() != 4, "the Table tab goes away again");
        key(Qt::Key_V, Qt::ControlModifier);
        check(html().contains("<table dir=\"rtl\">") && html().contains("<th"), "and pasted back, header and direction kept");
    }

    // ---- direction
    {
        fresh();
        type("abc");
        auto chord = [&](quint32 ctrl, quint32 shift, bool shiftFirst = false) {
            auto send = [&](QEvent::Type t, int k, Qt::KeyboardModifiers m, quint32 scan) { QKeyEvent e(t, k, m, scan, 0, 0); QApplication::sendEvent(view, &e); };
            if (shiftFirst) { send(QEvent::KeyPress, Qt::Key_Shift, Qt::ShiftModifier, shift); send(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier | Qt::ShiftModifier, ctrl); }
            else { send(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier, ctrl); send(QEvent::KeyPress, Qt::Key_Shift, Qt::ControlModifier | Qt::ShiftModifier, shift); }
            send(QEvent::KeyRelease, Qt::Key_Shift, Qt::ControlModifier, shift);
            send(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier, ctrl);
        };
#ifdef Q_OS_WIN
        const quint32 lc = 0x1D, rc = 0x11D, ls = 0x2A, rs = 0x36;
#else
        const quint32 lc = 37, rc = 105, ls = 50, rs = 62;
#endif
        auto dir = [&] { return cursor().blockFormat().stringProperty(sn::rich::DirProp); };
        chord(rc, rs);
        check(dir() == "rtl" && html().contains("dir=\"rtl\""), "right Ctrl + right Shift: from the right");
        chord(lc, ls);
        check(dir() == "ltr", "left Ctrl + left Shift: from the left");
        chord(lc, rs, true);
        check(dir() == "rtl", "left Ctrl + right Shift: from the right");
        chord(lc, ls, true);
        check(dir() == "ltr", "left again, Shift first");
        chord(rc, ls);
        check(dir() == "rtl", "right Ctrl alone is enough");
        key(Qt::Key_Direction_L);
        check(dir() == "ltr" && html().contains("dir=\"ltr\""), "Windows' own signal is taken, and saved");
        key(Qt::Key_Direction_R);
        check(dir() == "rtl" && html().contains("dir=\"rtl\""), "to the right as well");
        // with letters between, it is a shortcut and no change of direction
        QKeyEvent c1(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier, lc, 0, 0), c2(QEvent::KeyPress, Qt::Key_Shift, Qt::ControlModifier | Qt::ShiftModifier, ls, 0, 0),
            c3(QEvent::KeyPress, Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier, 0, 0, 0), c4(QEvent::KeyRelease, Qt::Key_Shift, Qt::ControlModifier, ls, 0, 0);
        for (QKeyEvent *e : {&c1, &c2, &c3, &c4}) QApplication::sendEvent(view, e);
        check(dir() == "rtl", "Ctrl+Shift+letter leaves the direction");
        // several lines at once
        key(Qt::Key_Return, {}, "\r");
        type("two");
        select(0, cursor().document()->characterCount() - 1);
        chord(lc, ls);
        check(html().count("dir=\"ltr\"") == 2, "all selected lines turn");
        // before anything is typed
        fresh();
        chord(rc, rs);
        type("x");
        check(html().contains("dir=\"rtl\"") && box()->x() < 60, "asked for before typing: the box grows to the left of the caret");
        shot("t4-direction");
    }

    // ---- the style painter, and the rest of the formatting
    {
        fresh();
        type("one two three four");
        select(0, 3);
        view->formatText("color", "#e5534b");
        view->formatText("size", 28);
        key(Qt::Key_B, Qt::ControlModifier);
        key(Qt::Key_C, Qt::ControlModifier | Qt::AltModifier);
        select(8, 13);
        key(Qt::Key_V, Qt::ControlModifier | Qt::AltModifier);
        check(html().contains("<b><span style=\"color:#e5534b;font-size:28px\">three</span></b>") && html().contains(" two "), "Ctrl+Alt+C, Ctrl+Alt+V: the style goes over, the words stay");
        QTextCursor in = cursor();
        in.setPosition(16);
        box()->setTextCursor(in);
        key(Qt::Key_V, Qt::ControlModifier | Qt::AltModifier);
        check(html().contains(">four</span></b>") && cursor().position() == 16, "without a selection it is for the word at the cursor");
        view->formatText("highlight", "#fff3a3");
        view->formatText("highlight", "");
        check(!html().contains("background-color"), "a highlight taken off is gone");
        select(0, 18);
        view->formatText("clear");
        check(html().contains(">one two three four</div>"), "clear takes everything off");
        view->formatText("style", "h1");
        key(Qt::Key_C, Qt::ControlModifier | Qt::AltModifier);
        QTextCursor end = cursor();
        end.movePosition(QTextCursor::End);
        box()->setTextCursor(end);
        key(Qt::Key_Return, {}, "\r");
        type("next");
        check(html().contains("<h1 dir=\"auto\"") && html().contains(">next</div>") && !html().contains("style="), "after a heading comes a plain line, with no colour of its own");
        select(19, 23);
        key(Qt::Key_V, Qt::ControlModifier | Qt::AltModifier);
        check(html().count("<h1") == 2, "a heading's style on a whole line makes a heading");
        select(0, 23);
        view->formatText("style", "div");
        const QString ids = html();
        check(!ids.contains("<h1") && ids.count("data-id=") == 2 && QRegularExpression("data-id=\"([^\"]+)\".*data-id=\"\\1\"").match(ids).hasMatch() == false, "two lines changed at once keep their own ids");
#ifdef Q_OS_WIN
        select(0, 3);
        key(0x0644 /* lam */, Qt::ControlModifier, {}, 0x22, 'B');
        check(html().contains("<b>one</b>"), "Ctrl+B works with the Arabic keyboard on");
#endif
    }

    // ---- typing that shapes itself
    {
        fresh();
        for (const char *s : {"-", " ", "item"}) type(s);
        check(html().startsWith("<ul") && html().contains(">item</li>"), "\"- \" starts a list");
        key(Qt::Key_Return, {}, "\r");
        key(Qt::Key_Backspace, {}, "\b");
        check(!cursor().currentList() && cursor().document()->blockCount() == 2, "Backspace takes the bullet away first");
        type("1. first");
        check(html().contains("<ol"), "\"1. \" starts a numbered list");
        fresh();
        type("xo \\(xo\\) xo \\(\\frac{1}{2}\\) x");
        shot("t10-baseline");
        fresh();
        type("so \\(\\frac{1}{2}\\) x");
        check(html().contains("so \\(\\frac{1}{2}\\) x") && box()->toPlainText().contains(QChar(0xFFFC)), "a formula typed as LaTeX is drawn");
        QTextCursor f = cursor();
        f.setPosition(4);
        box()->setTextCursor(f);
        check(view->onFormula(), "the cursor knows it is at a formula");
        fresh();
        type("see https://example.com now");
        check(html().contains("<a href=\"https://example.com\"") && html().contains("</a> now"), "a web address becomes a link");
        fresh();
        copy("plain **not bold**");
        key(Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
        check(html().contains("plain **not bold**"), "Ctrl+Shift+V takes the letters only");
        fresh();
        type("before after");
        QTextCursor mid = cursor();
        mid.setPosition(7);
        box()->setTextCursor(mid);
        copy("x", "<html><body><!--StartFragment--><span style=\"color:red\">middle </span><!--EndFragment--></body></html>");
        key(Qt::Key_V, Qt::ControlModifier);
        check(html().contains(">before middle after</div>"), QString("words pasted into a line stay in it"));
        if (failed) QTextStream(stdout) << html() << Qt::endl;
    }

    {
        fresh();
        type("  a   b ");
        const QString id = view->pageId();
        view->open(page);
        view->open(id);
        check(box() && box()->toPlainText() == "  a   b ", "spaces are all there when the page is opened again");
    }

    // ---- a new table from the Insert tab, inside text
    {
        fresh();
        type(QString::fromUtf8("نص"));
        view->insertTable(2, 4);
        check(html().contains("<table dir=\"rtl\">") && html().count("<td") == 8, "a new table in Arabic text runs from the right");
        type(QString::fromUtf8("أول"));
        check(html().contains(QString::fromUtf8("<tr><td>أول</td>")), "typing goes to its first cell");
        // words typed into a shaded cell carry none of the cell's colour
        view->formatText("shade", "#734f8ff7");
        box()->setTextCursor(cursor().currentTable()->cellAt(1, 0).firstCursorPosition());
        view->formatText("shade", "#734f8ff7");
        type("w");
        check(html().contains(">w</td>") && html().count("background-color") == 2, "typing in a shaded cell");
        view->formatText("bullets");
        view->formatText("bullets");
        check(html().count("background-color") == 2, "a list made and unmade in it leaves the shading");
        view->formatText("shade", "");
        view->formatText("select-table");
        view->formatText("shade", "");
        view->formatText("head");
        check(html().contains(QString::fromUtf8("<th>أول</th>")), "a header row");
        for (int width : {1100, 1500}) { w.resize(width, 1000); shot(QString("t9-w%1").arg(width)); }
        view->restyle();
        shot("t5-new");
    }

    // ---- the equation window
    {
        fresh();
        bool seen = false;
        QTimer::singleShot(400, &w, [&] {
            QWidget *d = QApplication::activeModalWidget();
            auto *edit = d ? d->findChild<QPlainTextEdit *>() : nullptr;
            if (!edit) return;
            seen = true;
            edit->setPlainText("$$\\int_0^1 \\frac{x^2}{\\sqrt{1+x}}\\,dx$$");
            if (!shots.isEmpty()) d->grab().save(shots + "/t11-equation.png");
            static_cast<QDialog *>(d)->accept();
        });
        view->editFormula();
        check(seen && html().contains("\\[\\int_0^1 \\frac{x^2}{\\sqrt{1+x}}\\,dx\\]"), "an equation written in its window");
    }

    // ---- light theme and paper
    {
        view->open(page);
        sn::Theme::get().setMode("light");
        shot("t6-light");
        for (const auto &[id, name] : QList<QPair<QString, QString>>{{page, "t7-print-formulas"}, {lib.children(section, {"page"}).at(1).value("id").toString(), "t8-print-table"}}) {
            view->open(id);
            QPrinter printer(QPrinter::HighResolution);
            printer.setOutputFormat(QPrinter::PdfFormat);
            const QString out = tmp.filePath(name + ".pdf");
            printer.setOutputFileName(out);
            printer.setFullPage(true);
            printer.setPageSize(QPageSize(QPageSize::A4));
            view->save();
            sn::printPage(&lib, *view, printer);
            QPdfDocument pdf;
            pdf.load(out);
            check(pdf.pageCount() >= 1, name);
            if (!shots.isEmpty() && pdf.pageCount()) pdf.render(0, QSize(900, 1273)).save(shots + "/" + name + ".png");
        }
        sn::Theme::get().setMode("dark");
    }
    w.hide();
    QTextStream(stdout) << (failed ? QString::number(failed) + " failed" : QString("all passed")) << Qt::endl;
    return failed ? 1 : 0;
}
