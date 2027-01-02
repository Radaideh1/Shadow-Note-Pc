// Pictures as part of the writing: put in while typing, moved between lines, resized, aligned, taken out and put back.
#include "clip.h"
#include "canvas/pageview.h"
#include "canvas/paint.h"
#include "canvas/richtext.h"
#include "canvas/sysimage.h"
#include "core/library.h"
#include "ui/theme.h"
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QDir>
#include <QJsonArray>
#include <QMimeData>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextStream>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#endif

namespace sn { void loadFonts(); }

static int failed = 0;
static void check(bool ok, const QString &what) {
    QTextStream(stdout) << (ok ? "ok    " : "FAIL  ") << what << Qt::endl;
    if (!ok) ++failed;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir tmp;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("settings"));
    QStandardPaths::setTestModeEnabled(true);
    sn::loadFonts();
    sn::Library lib;
    lib.setDevice("test");
    lib.open(tmp.filePath("data"));
    QString section;
    for (const char *type : {"bag", "book", "section"}) section = lib.addItem(type, section, type);
    const QString page = lib.addItem("page", section, "Pictures");
    const QString first = "<div dir=\"auto\" data-id=\"l1\">one</div><div dir=\"auto\" data-id=\"l2\">two words</div><div dir=\"auto\" data-id=\"l3\">three</div>";
    lib.saveLocal(sn::Kind::Doc, {{"id", page}, {"paper", QJsonObject{{"bg", "#ffffff"}}}, {"strokes", QJsonArray()}, {"images", QJsonArray()}, {"pdfs", QJsonArray()},
                                  {"blocks", QJsonArray{QJsonObject{{"id", "box"}, {"x", 100}, {"y", 150}, {"w", 460}, {"html", first}},
                                                        QJsonObject{{"id", "other"}, {"x", 700}, {"y", 150}, {"w", 300}, {"html", "<div dir=\"auto\">there</div>"}}}}});
    sn::ToolState tools;
    tools.tool = sn::Tool::Type;
    sn::PageView v(&lib, &tools);
    v.resize(1300, 900);
    v.show();
    v.activateWindow();
    v.open(page);
    app.processEvents();
    QImage blue(200, 100, QImage::Format_RGB32);
    blue.fill(QColor("#3060c0"));

    auto box = [&](const QString &id) -> sn::TextBox * {
        for (QGraphicsItem *i : v.scene()->items()) if (auto *t = dynamic_cast<sn::TextBox *>(i); t && t->id() == id) return t;
        return nullptr;
    };
    auto boxes = [&] { int n = 0; for (QGraphicsItem *i : v.scene()->items()) n += dynamic_cast<sn::TextBox *>(i) != nullptr; return n; };
    // the lines of a box: words, or "#" for a picture
    auto lines = [&](const QString &id) {
        QStringList out;
        if (auto *t = box(id)) for (auto b = t->document()->begin(); b.isValid(); b = b.next()) out << sn::rich::plain(b.text()).replace(QChar::ObjectReplacementCharacter, '#').replace(QChar::LineSeparator, '/');
        return out.join('|');
    };
    auto put = [&](const QString &id, int line, bool end) {
        auto *t = box(id);
        t->setFocus();
        QTextCursor c(t->document()->findBlockByNumber(line));
        if (end) c.movePosition(QTextCursor::EndOfBlock);
        t->setTextCursor(c);
        return t;
    };
    auto rect = [&](const QString &id, int n = 0) {
        auto *t = box(id);
        const auto all = sn::rich::pictures(t->document());
        return n < all.size() ? all.at(n).rect.translated(t->pos()) : QRectF();
    };
    auto drag = [&](QPointF from, QPointF to) {
        const QPoint a = v.mapFromScene(from), b = v.mapFromScene(to);
        auto send = [&](QEvent::Type type, QPoint p, Qt::MouseButton button, Qt::MouseButtons held) {
            QMouseEvent e(type, p, v.viewport()->mapToGlobal(p), button, held, {});
            QApplication::sendEvent(v.viewport(), &e);
        };
        send(QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton);
        if (a != b) for (int i = 1; i <= 8; ++i) send(QEvent::MouseMove, a + (b - a) * i / 8, Qt::NoButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton);
        app.processEvents();
    };
    auto shape = [&] { return v.data().images.isEmpty() ? QRectF() : sn::imageRect(v.data().images.first()); };
    auto loose = [&] { return v.data().images.size() == 1 && !sn::standsInText(v.data().images.first()); };
    auto record = [&] {
        v.save();
        const auto all = lib.doc(page).value("images").toArray();
        return all.isEmpty() ? QJsonObject() : all.first().toObject();
    };
    auto html = [&](const QString &id) {
        v.save();
        for (const auto &b : lib.doc(page).value("blocks").toArray()) if (b.toObject().value("id") == id) return b.toObject().value("html").toString();
        return QString();
    };

    // ---- while writing
    put("box", 1, false)->setTextCursor([&] { QTextCursor c(box("box")->document()->findBlockByNumber(1)); c.setPosition(c.position() + 3); return c; }());
    const double before = box("box")->boundingRect().height();
    v.insertImage(blue);
    check(lines("box") == "one|two|#| words|three", "a picture goes in where the cursor is: " + lines("box"));
    check(box("box")->boundingRect().height() > before + 100, "the words after it move down by its height");
    check(v.writingBox() == box("box"), "writing goes on");
    QTest::keyClicks(v.viewport(), "X");
    check(lines("box") == "one|two|#|X words|three", "after it: " + lines("box"));
    check(record().value("in") == "box" && record().value("w") == 200 && html("box").contains("<img data-id=\"x-"), "it is kept as part of the box");
    v.undoStep();
    v.undoStep();
    check(lines("box") == "one|two words|three", "undo: " + lines("box"));
    v.redoStep();
    check(lines("box") == "one|two|#| words|three", "redo: " + lines("box"));
    v.save();
    v.reload();
    check(lines("box") == "one|two|#| words|three", "read again");

    // ---- selecting, resizing
    drag(rect("box").center(), rect("box").center());
    check(box("box")->textCursor().selectionEnd() - box("box")->textCursor().selectionStart() == 1, "a click selects it");
    const double top = rect("box").top();
    drag(rect("box").bottomRight(), rect("box").bottomRight() + QPointF(100, 50));
    check(std::abs(rect("box").width() - 300) < 3 && std::abs(rect("box").height() - 150) < 3 && std::abs(rect("box").top() - top) < 1, "a corner makes it larger");
    check(std::abs(record().value("w").toDouble() - 300) < 3 && html("box").contains("width=\"300\""), "which is kept");
    v.undoStep();
    check(std::abs(rect("box").width() - 200) < 1, "in one step");
    drag(rect("box").center(), rect("box").center());
    drag(rect("box").bottomRight(), rect("box").bottomRight() + QPointF(400, 200));
    check(std::abs(box("box")->textWidth() - 600) < 6 && std::abs(rect("box").width() - 600) < 6, "a large one makes the box wider");
    v.save();
    v.undo();
    check(std::abs(rect("box").width() - 200) < 1 && box("box")->textWidth() == 460, "and undo narrow again");

    // ---- alignment
    drag(rect("box").center(), rect("box").center());
    v.formatText("align", "right");
    check(std::abs(rect("box").right() - 560) < 3, "at the right");
    v.formatText("align", "center");
    check(std::abs(rect("box").center().x() - 330) < 3, "in the middle");
    v.save();
    v.reload();
    check(std::abs(rect("box").center().x() - 330) < 3, "still there when read again");

    if (argc > 1) {
        drag(rect("box").center(), rect("box").center());
        v.grab().save(argv[1]);
    }

    // ---- between the lines
    drag(rect("box").center(), QPointF(150, 155));
    check(lines("box") == "#|one|two| words|three", "dragged above the first line: " + lines("box"));
    check(std::abs(rect("box").center().x() - 330) < 3 && html("box").contains("data-id=\"l1\">one"), "it stays in the middle, and the lines keep their ids");
    v.undoStep();
    check(lines("box") == "one|two|#| words|three", "one step back: " + lines("box"));
    {
        const QRectF end = box("box")->sceneBoundingRect();
        drag(rect("box").center(), end.bottomLeft() + QPointF(20, -4));
        check(lines("box") == "one|two| words|three|#", "dragged below the last line: " + lines("box"));
    }
    drag(rect("box").center(), box("other")->sceneBoundingRect().center() + QPointF(0, 10));
    check(lines("box") == "one|two| words|three" && lines("other") == "there|#", "into another box: " + lines("box") + "  " + lines("other"));
    check(record().value("in") == "other" && v.data().images.size() == 1, "its record goes with it");
    v.undo();
    check(lines("box") == "one|two| words|three|#" && lines("other") == "there", "and back: " + lines("box") + "  " + lines("other"));

    // ---- out of the words, and into them
    drag(rect("box").center(), QPointF(800, 500));
    check(lines("box") == "one|two| words|three" && loose(), "dragged onto the page");
    check(std::abs(shape().x() - 700) < 240, "where it was let go");
    v.save();
    v.reload();
    check(lib.doc(page).value("images").toArray().size() == 1 && !html("box").contains("<img"), "stored so");
    {
        const QRectF at = shape();
        drag(at.center(), QPointF(200, 320));
        v.pictureIntoText();
        check(lines("box").count('#') == 1 && lines("box").count("one") == 1 && record().value("in") == "box", "into the box under it: " + lines("box"));
        v.undo();
        check(!lines("box").contains('#') && loose(), "undone");
        const QRectF now = shape();
        drag(now.center(), QPointF(900, 600));
        const int had = boxes();
        v.pictureIntoText();
        check(boxes() == had + 1 && v.writingBox() && sn::rich::pictures(v.writingBox()->document()).size() == 1, "on empty paper, into a new box");
        v.pictureOutOfText();
        check(loose(), "and out again");
        v.undo(); v.undo();
        drag(shape().center(), shape().center());
        v.deleteSelection();
        check(v.data().images.isEmpty(), "deleted");
    }

    // ---- where one was about to write
    {
        drag({150, 700}, {150, 700});
        const int had = boxes();
        v.insertImage(blue);
        check(boxes() == had + 1 && v.writingBox() && std::abs(v.writingBox()->x() - 148) < 4, "a click on the paper, then a picture: a box that begins with it");
        const QString id = v.writingBox()->id();
        QTest::keyClicks(v.viewport(), "under");
        check(lines(id) == "|#|under" || lines(id) == "#|under", "with room to write under it: " + lines(id));
        v.undo();
    }

    // ---- Arabic, lists, tables
    {
        lib.saveLocal(sn::Kind::Doc, {{"id", page}, {"paper", QJsonObject()}, {"strokes", QJsonArray()}, {"images", QJsonArray()}, {"pdfs", QJsonArray()},
            {"blocks", QJsonArray{QJsonObject{{"id", "box"}, {"x", 100}, {"y", 150}, {"w", 460}, {"html", QString::fromUtf8("<div dir=\"auto\">هذا كلام</div>"
                "<ol dir=\"auto\"><li dir=\"auto\">a</li><li dir=\"auto\">b</li></ol><table><tbody><tr><td>c</td><td>d</td></tr></tbody></table><div dir=\"auto\">end</div>")}}}}});
        v.reload();
        put("box", 0, true);
        v.insertImage(blue);
        check(std::abs(rect("box").right() - 560) < 3, "under Arabic words it is at the right");
        put("box", 3, true); // the first item
        v.insertImage(blue);
        check(lines("box").contains("|a/#|b|") && html("box").count("<ol") == 1, "under the words of an item: " + lines("box"));
        put("box", 5, true);
        v.insertImage(blue);
        check(rect("box", 2).width() < 232 && rect("box", 2).width() > 100, QString("in a cell, no wider than it: %1").arg(rect("box", 2).width()));
        check(html("box").count("<table") == 1 && html("box").count("<img") == 3, "all of it is stored");
        QTextCursor c = put("box", 0, false)->textCursor();
        const auto all = sn::rich::pictures(box("box")->document());
        for (int i = 2; i >= 0; --i) {
            c.setPosition(all.at(i).position);
            c.setPosition(all.at(i).position + 1, QTextCursor::KeepAnchor);
            sn::rich::takePicture(c);
        }
        check(!lines("box").contains('#') && html("box").count("<td") == 2 && html("box").count("<li") == 2, "taken out, nothing else goes: " + lines("box"));
    }

    // ---- pasted
    {
        put("box", 0, true);
        auto *picture = new QMimeData;
        picture->setImageData(blue);
        give(picture);
        v.paste();
        check(lines("box").count('#') == 1, "a copied picture");
        auto *md = new QMimeData;
        QByteArray png;
        QBuffer to(&png);
        to.open(QIODevice::WriteOnly);
        blue.save(&to, "PNG");
        QDir(QDir::tempPath()).mkpath("sn-picture-test");
        const QString file = QDir::tempPath() + "/sn-picture-test/clip_image001.png", outside = QDir::homePath() + "/sn-no-such.png";
        blue.save(file);
        md->setHtml("<p>before</p><p><img width=80 src=\"data:image/png;base64," + png.toBase64() + "\"></p><p>between</p><p><img src='" + QUrl::fromLocalFile(file).toString()
                    + "'></p><p><img src=\"" + QUrl::fromLocalFile(outside).toString() + "\"><img src=\"file://server/x.png\"><img src=\"https://example.com/a.png\">after</p>");
        md->setText("before\nbetween\nafter");
        give(md);
        v.paste();
        check(lines("box").count('#') == 3 && lines("box").contains("before|#|between|#|after"), "copied words with their pictures: " + lines("box"));
        v.save();
        check(lib.doc(page).value("images").toArray().size() == 3, "all kept");
        v.setFocus();
        v.scene()->clearFocus();
        const int had = boxes();
        v.paste();
        v.save();
        v.reload();
        check(boxes() == had + 1 && lib.doc(page).value("images").toArray().size() == 5, "and in a box of their own on the paper");
        QFile::remove(file);
        QDir(QDir::tempPath()).rmdir("sn-picture-test");
    }

    // ---- ruling
    {
        auto drawn = [&](const QColor &bg) {
            QImage img(200, 60, QImage::Format_RGB32);
            img.fill(bg);
            QPainter g(&img);
            sn::paintRules(g, QRectF(0, 0, 200, 60), {{"rule", "lines-college"}, {"gap", 30}, {"line", "#caebfd"}, {"margin", false}}, bg, false);
            g.end();
            for (int y = 25; y < 35; ++y) if (img.pixelColor(100, y) != bg) return img.pixelColor(100, y);
            return bg;
        };
        check(drawn(Qt::white) == QColor("#caebfd"), "lines from OneNote have their colour on the page they came with");
        const QColor dark("#1e1e1e"), line = drawn(dark);
        check(line != dark && line.lightnessF() < 0.55, "and a quiet one on a dark page: " + line.name());

        // none behind the title: they start under it, and where they always were
        for (const char *rule : {"lines-college", "grid-small", "dots"}) {
            auto page = [&](const QRectF &head) {
                QImage img(400, 300, QImage::Format_RGB32);
                img.fill(Qt::white);
                QPainter g(&img);
                sn::paintRules(g, img.rect(), {{"rule", rule}, {"margin", false}}, Qt::white, false, {}, head);
                return img;
            };
            auto blank = [](const QImage &i) {
                for (int y = 0; y < i.height(); ++y)
                    for (int x = 0; x < i.width(); ++x) if (i.pixelColor(x, y) != Qt::white) return false;
                return true;
            };
            const QImage all = page({}), some = page({0, 0, 200, 90});
            const QRect top(0, 0, 197, 88), under(0, 150, 400, 150), side(230, 0, 170, 300);
            check(!blank(all.copy(top)) && blank(some.copy(top)) && all.copy(under) == some.copy(under) && all.copy(side) == some.copy(side),
                  QString("no rules behind the title, the others stay (%1)").arg(rule));
        }
    }

#ifdef Q_OS_WIN
    // ---- drawings of Windows
    {
        const RECT size{0, 0, 5080, 2540};
        HDC dc = CreateEnhMetaFileW(nullptr, nullptr, &size, nullptr);
        HBRUSH red = CreateSolidBrush(RGB(200, 30, 30));
        const RECT all{0, 0, 4000, 4000};
        FillRect(dc, &all, red);
        HENHMETAFILE f = CloseEnhMetaFile(dc);
        QByteArray bytes(GetEnhMetaFileBits(f, 0, nullptr), 0);
        GetEnhMetaFileBits(f, UINT(bytes.size()), reinterpret_cast<BYTE *>(bytes.data()));
        DeleteEnhMetaFile(f);
        DeleteObject(red);
        const QImage img = sn::systemImage(bytes);
        check(!img.isNull() && std::abs(double(img.width()) / img.height() - 2) < 0.05 && img.pixelColor(img.rect().center()) == QColor(200, 30, 30), "an EMF drawing is read");
        for (int i = 0; i < 300; ++i) { // damaged ones do no harm
            QByteArray bad = bytes.left(20 + i * 7 % bytes.size());
            bad[i * 31 % bad.size()] = char(i);
            sn::systemImage(bad);
        }
        check(sn::systemImage(QByteArray(400, 'x')).isNull(), "what is no picture is none");
    }
#endif
    v.hide();
    QTextStream(stdout) << (failed ? QString::number(failed) + " failed" : QString("all passed")) << Qt::endl;
    return failed ? 1 : 0;
}
