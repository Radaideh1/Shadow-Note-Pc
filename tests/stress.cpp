// Pokes the real window with thousands of random actions on a throwaway library, so crashes and memory
// errors show up (best run in an AddressSanitizer build).  stress [steps] [seed]
// Offscreen: nothing appears, and the system clipboard is not touched.
#include "canvas/pageview.h"
#include "canvas/richtext.h"
#include "core/library.h"
#include "sync/syncserver.h"
#include "ui/mainwindow.h"
#include "ui/panes.h"
#include "ui/theme.h"
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPdfWriter>
#include <QPointer>
#include <QPointingDevice>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTabletEvent>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>
#include <QTimer>
#include <QToolButton>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif

// what only this program holds: it should level off however long the run is
static QString memory() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX m{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&m), sizeof(m)))
        return QStringLiteral(", %1 MB").arg(m.PrivateUsage >> 20);
#endif
    return {};
}

int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    const int steps = app.arguments().size() > 1 ? app.arguments().at(1).toInt() : 1500;
    const quint32 seed = app.arguments().size() > 2 ? app.arguments().at(2).toUInt() : 1;
    QRandomGenerator rng(seed);
    const bool trace = qEnvironmentVariableIsSet("STRESS_TRACE");
    auto pick = [&](int n) { return int(rng.bounded(std::max(1, n))); };

    QTemporaryDir tmp;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("settings"));
    QStandardPaths::setTestModeEnabled(true);
    sn::loadFonts();

    sn::Library lib;
    lib.setDevice("stress");
    lib.open(tmp.filePath("data"));
    const QString bag = lib.addItem("bag", {}, "Bag"), book = lib.addItem("book", bag, "Book");
    const QString s1 = lib.addItem("section", book, "One"), s2 = lib.addItem("section", book, "Two");
    QStringList pages;
    for (int i = 0; i < 5; ++i) pages << lib.addItem("page", i < 3 ? s1 : s2, QString("Page %1").arg(i));
    {
        const QString path = tmp.filePath("three.pdf");
        QPdfWriter w(path);
        QPainter g(&w);
        for (int i = 0; i < 3; ++i) {
            if (i) w.newPage();
            g.drawText(400, 400, QString("sheet %1").arg(i + 1));
        }
        g.end();
        QFile f(path);
        f.open(QIODevice::ReadOnly);
        lib.addFile("fstress", "three.pdf", "application/pdf", f.readAll(), true);
        const QString id = lib.addItem("page", s2, "Paper", {{"kind", "pdf"}});
        const QJsonArray sheet{595, 842};
        const QJsonObject pdf{{"id", "p1"}, {"file", "fstress"}, {"name", "three"}, {"x", 40}, {"y", 110},
                              {"w", 794}, {"pages", QJsonArray{sheet, sheet, sheet}}};
        lib.saveLocal(sn::Kind::Doc, {{"id", id}, {"pdfs", QJsonArray{pdf}}});
        pages << id;
    }

    sn::SyncServer server(&lib);
    server.start(18797);
    auto window = std::make_unique<sn::MainWindow>(&lib, &server);
    sn::MainWindow &w = *window;
    w.resize(1300, 820);
    w.show();
    QTest::qWait(200);
    auto *panes = w.findChild<sn::Panes *>();

    // anything that waits for an answer is closed again
    QTimer watchdog;
    QObject::connect(&watchdog, &QTimer::timeout, &watchdog, [] {
        if (QWidget *p = QApplication::activePopupWidget()) p->close();
        if (QWidget *m = QApplication::activeModalWidget()) m->close();
    });
    watchdog.start(50);

    // a closed split view lingers, hidden, until the event loop deletes it: leave it alone
    auto views = [&] {
        auto all = w.findChildren<sn::PageView *>();
        all.removeIf([](sn::PageView *p) { return !p->isVisible(); });
        return all;
    };
    auto view = [&]() -> sn::PageView * {
        const auto all = views();
        return all.value(pick(int(all.size())));
    };
    auto click = [&](const QString &tip) {
        for (QToolButton *b : w.findChildren<QToolButton *>())
            if (b->toolTip() == tip && b->isEnabled()) { b->click(); return; }
    };
    auto spot = [&](QWidget *vp) {
        // mostly near what is on the page, sometimes anywhere
        return pick(4) ? QPointF(40 + pick(520), 20 + pick(420)) : QPointF(pick(vp->width()), pick(vp->height()));
    };
    auto mouse = [](QWidget *vp, QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons held,
                    Qt::KeyboardModifiers mods = {}) {
        QMouseEvent e(type, at, vp->mapToGlobal(at), button, held, mods);
        QApplication::sendEvent(vp, &e);
    };
    auto pen = [](QWidget *vp, QEvent::Type type, QPointF at, double pressure, Qt::MouseButton button, Qt::MouseButtons held) {
        QTabletEvent e(type, QPointingDevice::primaryPointingDevice(), at, vp->mapToGlobal(at), pressure, 0, 0, 0, 0, 0,
                       Qt::NoModifier, button, held);
        QApplication::sendEvent(vp, &e);
    };
    auto key = [](QWidget *to, int code, const QString &text, Qt::KeyboardModifiers mods = {}) {
        QKeyEvent down(QEvent::KeyPress, code, mods, text), up(QEvent::KeyRelease, code, mods, text);
        QApplication::sendEvent(to, &down);
        QApplication::sendEvent(to, &up);
    };
    const QStringList tools{"Type", "Eraser (press again to stop)", "Select by drawing around (press again to stop)",
                            "Shapes (press again to stop)", "Pen 1", "Pen 2", "Highlighter 1", "Ruler"};
    const QString letters = QString::fromUtf8("abc def ghi مرحبا بالعالم لغة 123 .,:- ");
    const QString svg = "data:image/svg+xml;base64,"
                        + QString::fromLatin1(QByteArray("<svg xmlns='http://www.w3.org/2000/svg' width='80' height='50'>"
                                                         "<rect width='80' height='50' fill='#334455'/></svg>").toBase64());
    const sn::rich::Style style{Qt::white, QColor("#7cc4ff"), Qt::gray, 18, 28};
    int changed = 0;
    QElapsedTimer total;
    total.start();
    for (int step = 0; step < steps; ++step) {
        sn::PageView *v = view();
        if (!v) break;
        QWidget *vp = v->viewport();
        const int what = pick(100);
        if (step % 100 == 0) QTextStream(stdout) << "step " << step << memory() << Qt::endl;
        if (trace) QTextStream(stdout) << step << ": " << what << " view " << views().indexOf(v) << Qt::endl;
        if (what < 8) click(tools.at(pick(int(tools.size()))));
        else if (what < 26) { // a drag
            QPointF at = spot(vp);
            const bool tablet = pick(3) == 0;
            if (tablet) pen(vp, QEvent::TabletPress, at, 0.5, Qt::LeftButton, Qt::LeftButton);
            else mouse(vp, QEvent::MouseButtonPress, at, pick(12) ? Qt::LeftButton : Qt::MiddleButton, Qt::LeftButton);
            const QPointer<sn::PageView> alive(v);
            if (pick(14) == 0) QTest::qWait(520); // held still
            for (int i = 0, n = pick(25); i < n && alive; ++i) {
                at += QPointF(pick(61) - 30, pick(41) - 20);
                if (tablet) pen(vp, QEvent::TabletMove, at, pick(100) / 100.0, Qt::NoButton, Qt::LeftButton);
                else mouse(vp, QEvent::MouseMove, at, Qt::NoButton, Qt::LeftButton);
                if (pick(150) == 0) v->undo(); // in the middle of a gesture
            }
            if (!alive) continue;
            if (tablet) pen(vp, QEvent::TabletRelease, at, 0, Qt::LeftButton, Qt::NoButton);
            else mouse(vp, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
        } else if (what < 36) { // a click, sometimes twice
            const QPointF at = spot(vp);
            mouse(vp, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
            mouse(vp, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
            if (!pick(5)) {
                mouse(vp, QEvent::MouseButtonDblClick, at, Qt::LeftButton, Qt::LeftButton);
                mouse(vp, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
            }
            mouse(vp, QEvent::MouseMove, spot(vp), Qt::NoButton, Qt::NoButton);
        } else if (what < 58) { // typing
            for (int i = 0, n = 1 + pick(12); i < n; ++i) {
                const int k = pick(24);
                if (k == 0) key(v, Qt::Key_Return, "\r");
                else if (k == 1) key(v, Qt::Key_Backspace, "\b");
                else if (k == 2) key(v, Qt::Key_Delete, "\x7f");
                else if (k == 3) key(v, Qt::Key_Left + pick(4), {}, pick(2) ? Qt::ShiftModifier : Qt::NoModifier);
                else if (k == 4) key(v, pick(2) ? Qt::Key_Tab : Qt::Key_Backtab, "\t");
                else if (k == 5 && !pick(3)) key(v, Qt::Key_Escape, "\x1b");
                else key(v, 0, QString(letters.at(pick(int(letters.size())))));
            }
        } else if (what < 66) { // shortcuts
            const int k = pick(10);
            const int codes[]{Qt::Key_Z, Qt::Key_Y, Qt::Key_A, Qt::Key_C, Qt::Key_V, Qt::Key_D, Qt::Key_X, Qt::Key_B, Qt::Key_Z, Qt::Key_I};
            key(v, codes[k], {}, k == 8 ? Qt::ControlModifier | Qt::ShiftModifier : Qt::KeyboardModifiers(Qt::ControlModifier));
        } else if (what < 74) {
            const QStringList f{"bold", "italic", "underline", "strike", "color", "highlight", "size", "font", "bullets",
                                "numbers", "indent", "outdent", "todo", "clear", "table", "row+", "col+", "row-", "col-",
                                "dir", "style", "align", "copystyle", "pastestyle", "sub", "sup", "grow", "row-above", "col-left",
                                "table-", "merge", "split", "borders", "shade", "head", "even", "fit", "turn", "select-table", "select-row",
                                "select-column", "select-cell", "row+", "col+", "merge", "split", "turn"};
            const QString name = f.at(pick(int(f.size())));
            QVariant value;
            if (name == "color" || name == "highlight") value = pick(3) ? QString("#e5534b") : QString();
            else if (name == "size") value = 10 + pick(30);
            else if (name == "align") value = QStringList{"left", "center", "right", ""}.at(pick(4));
            else if (name == "grow") value = pick(2) ? 1 : -1;
            else if (name == "shade") value = pick(3) ? QString("#3c4f8ff7") : QString();
            else if (name == "table") value = QSize(1 + pick(5), 1 + pick(5));
            else if (name == "font") value = pick(2) ? "JetBrains Mono" : "Segoe UI";
            else if (name == "dir") value = pick(2) ? "rtl" : "ltr";
            else if (name == "style") value = QStringList{"div", "h1", "h2", "h3", "pre", "blockquote"}.at(pick(6));
            v->formatText(name, value);
            // what is saved reads back as the same
            v->save();
            for (const QJsonValue &b : lib.doc(v->pageId()).value("blocks").toArray()) {
                const QString html = b.toObject().value("html").toString();
                QTextDocument one, two;
                sn::rich::load(&one, html, style);
                const QString first = sn::rich::save(&one);
                sn::rich::load(&two, first, style);
                // raised letters in two pieces side by side are the same as in one
                auto joined = [](QString h) { return h.remove("</sup><sup>").remove("</sub><sub>"); };
                if (joined(first) == joined(html) && sn::rich::save(&two) == first) continue;
                if (++changed <= 5) QTextStream(stdout) << "CHANGED after " << name << " at " << step << "\n  " << html << "\n  " << first << Qt::endl;
            }
        } else if (what < 83) { // putting things on the page and taking them off
            switch (pick(15)) {
            case 0: v->insertTextBox(); break;
            case 1: {
                QImage img(60 + pick(900), 40 + pick(600), QImage::Format_ARGB32);
                img.fill(QColor::fromHsv(pick(360), 160, 200));
                v->insertImage(img);
                break;
            }
            case 2: v->insertDateTime(); break;
            case 3: v->copyPageLink(); break;
            case 4: v->copyLineLink(); break;
            case 5: v->pasteLink(); break;
            case 6: v->paste(); break;
            case 7: v->copySelection(); break;
            case 8: v->duplicateSelection(); break;
            case 9: if (pick(3)) (pick(2) ? v->pictureIntoText() : v->pictureOutOfText()); else v->deleteSelection(); break;
            case 11: case 12: case 13: { // things copied elsewhere
                static const QStringList texts{"### T\n\n\\\\[ \\frac{1}{x} \\\\]\n\n- a\n  - b $x^2$\n\n| a | b |\n|---|---|\n| 1 | **2** |", "one\ttwo\nthree\tfour", "plain words\n\nmore"};
                auto *m = new QMimeData;
                m->setText(texts.at(pick(3)));
                if (!pick(3)) m->setHtml("<h2>H</h2><ul><li>x<ul><li>y</li></ul></li></ul><table><tr><th rowspan=2>1</th><td>2</td></tr><tr><td>3</td></tr></table><p>z</p>");
                QApplication::clipboard()->setMimeData(m);
                v->paste(!pick(4));
                break;
            }
            case 10: v->insertTemplate(svg, 80, 50, pick(2)); break;
            default:
                if (!pick(4)) v->eraseAllInk();
                else if (!pick(3)) v->removePdfs();
                break;
            }
        } else if (what < 87) {
            if (pick(2)) v->setZoom(v->zoom() * (pick(2) ? 1.25 : 0.8));
            else if (pick(2)) v->fitWidth();
            else v->verticalScrollBar()->setValue(v->verticalScrollBar()->value() + pick(900) - 450);
        } else if (what < 92) { // other pages, and the second view
            const int k = pick(10);
            const QString id = pages.at(pick(int(pages.size())));
            if (k < 6) emit panes->openPage(id);
            else if (k < 8) emit panes->openAside(id);
            else if (k == 8) click("Close split view");
            else click("Swap sides");
        } else if (what < 94) {
            const int k = pick(5);
            if (k == 0) click("Reading mode: look without changing anything");
            else if (k == 1) v->setPaper("rule", pick(2) ? "grid-small" : "lines-college");
            else if (k == 2) v->setPaper("orient", pick(2) ? "l" : "p");
            else if (k == 3) v->setPaper("a4", bool(pick(2)));
            else v->setPaper("bg", pick(2) ? QJsonValue("#fdf6e3") : QJsonValue());
        } else if (what < 96) { // a change arrives from another device
            const QString id = v->pageId();
            if (!id.isEmpty()) {
                QJsonObject d = lib.doc(id);
                if (d.isEmpty()) d = {{"id", id}};
                QJsonArray strokes = d.value("strokes").toArray();
                if (pick(2) && !strokes.isEmpty()) strokes.removeAt(pick(int(strokes.size())));
                else strokes << QJsonObject{{"id", sn::newId()}, {"t", "pen"}, {"c", "auto"}, {"w", 3},
                                            {"p", QJsonArray{pick(500), pick(500), 0.5, pick(500), pick(500), 0.5}}};
                d.insert("strokes", strokes);
                d.insert("updatedAt", sn::nowMs() + 60000 + step);
                d.insert("dev", "zz");
                lib.saveRemote(sn::Kind::Doc, d);
            }
        } else if (what < 97) { // a page goes to the bin and comes back
            const QString id = pages.at(pick(int(pages.size())));
            lib.remove(id);
            QTest::qWait(90);
            lib.restore(id);
            if (!views().isEmpty() && views().first()->pageId().isEmpty()) emit panes->openPage(id);
        } else if (what < 98) {
            if (!pick(3)) sn::Theme::get().setMode(QStringList{"light", "dark", "sepia", "space", "wood", "shuttle", "japan"}.at(pick(7)));
            else w.resize(pick(2) ? 940 : 1300, 820);
        } else {
            QTest::qWait(pick(2) ? 20 : 750); // the timers get their turn (saving, titles)
        }
        QApplication::processEvents();
    }
    lib.flush();
    window.reset(); // taken down while things are still selected and focused
    server.stop();
    QTextStream(stdout) << "done: " << steps << " steps, seed " << seed << ", " << total.elapsed() / 1000 << " s" << Qt::endl;
    if (changed) QTextStream(stdout) << changed << " times the text read back differently" << Qt::endl;
    return changed ? 1 : 0;
}
