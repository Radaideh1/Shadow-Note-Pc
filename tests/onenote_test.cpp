// Reads OneNote files: damaged ones must be refused quietly, and a real one can be looked at.
//   onenote_test                      the checks
//   onenote_test <file.one> [out.png page zoom x y] what is in it, and a picture of its first page
#include "clip.h"
#include "canvas/ink.h"
#include "canvas/onenote.h"
#include "canvas/paint.h"
#include "canvas/pageview.h"
#include "canvas/richtext.h"
#include "core/library.h"
#include "sync/syncserver.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QTextBlock>
#include <QTextLayout>
#include <QBuffer>
#include <QClipboard>
#include <QFile>
#include <QGraphicsScene>
#include <QTextCursor>
#include <QTextDocument>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QMap>
#include <QMimeData>
#include <QPdfDocument>
#include <QPrinter>
#include <QMouseEvent>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <cstring>

namespace sn { void printPage(Library *lib, const PageView &view, QPrinter &printer); }

/// Writes small section files, the way [MS-ONESTORE] says, so the tests need nobody's notes.
class Maker {
public:
    struct Prop { quint32 id; QByteArray bytes; QList<int> refs; };
    struct Obj { int n; quint32 kind; QList<Prop> props; QByteArray file = {}; }; // `file`: the bytes of a picture

    static QByteArray le(quint64 v, int size) { QByteArray b; for (int i = 0; i < size; ++i) b += char(v >> (8 * i) & 255); return b; }
    static Prop num(quint32 id, quint32 v) { return {0x14000000 | id, le(v, 4), {}}; }
    static Prop real(quint32 id, float v) { quint32 b; memcpy(&b, &v, 4); return num(id, b); }
    static Prop half(quint32 id, int v) { return {0x10000000 | id, le(quint32(v), 2), {}}; }
    static Prop byte(quint32 id, int v) { return {0x0C000000 | id, le(quint32(v), 1), {}}; }
    static Prop yes(quint32 id, bool on = true) { return {0x08000000 | id | (on ? 0x80000000u : 0), {}, {}}; }
    static Prop data(quint32 id, const QByteArray &d) { return {0x1C000000 | id, le(quint64(d.size()), 4) + d, {}}; }
    static Prop text(quint32 id, const QString &s) { return data(id, QByteArray(reinterpret_cast<const char *>(s.utf16()), s.size() * 2 + 2)); }
    static Prop one(quint32 id, int ref) { return {0x20000000 | id, {}, {ref}}; }
    static Prop many(quint32 id, const QList<int> &refs) { return {0x24000000 | id, le(quint64(refs.size()), 4), refs}; }

    /// A file with one page made of these; the page is object 1, the first in the list.
    QByteArray file(const QList<Obj> &page) {
        m_file = QByteArray(1024, 0);
        const QByteArray log = le(0, 0);
        const auto section = space(1, {{1, 0x00060007, {many(0x1C20, {2})}}, {2, 0x00060008, {{0x2C000000 | 0x1D63, le(1, 4), {-3}}}}}, 1);
        QList<Obj> all = page;
        all << Obj{250, 0x00060037, {many(0x1C1F, {1})}};
        const auto content = space(3, all, 250);
        QList<QByteArray> files;
        for (const Obj &o : page)
            if (!o.file.isEmpty()) {
                const Ref bytes = put(QByteArray(16, 'h') + le(quint64(o.file.size()), 8) + QByteArray(12, 0) + o.file + QByteArray(16, 'f'));
                files << node(0x094, le(quint64(o.n), 4) + QByteArray(12, 0), &bytes);
            }
        const Ref store = files.isEmpty() ? Ref() : list(files);
        QList<QByteArray> top{node(0x004, id(1)), node(0x008, id(1), &section), node(0x008, id(3), &content)};
        if (!files.isEmpty()) top << node(0x090, {}, &store);
        const auto root = list(top);
        QByteArray saves;
        for (auto it = m_counts.begin(); it != m_counts.end(); ++it) saves += le(it.key(), 4) + le(quint64(it.value()), 4);
        saves += le(1, 4) + le(0, 4) + le(~0ull, 8) + le(0, 4);
        const Ref log_ = put(saves);
        m_file.replace(0, 16, QByteArray::fromHex("e4525c7b8cd8a74daeb15378d02996d3"));
        m_file.replace(48, 16, QByteArray::fromHex("3fdd9a101b91f549a5d01791edc8aed8"));
        m_file.replace(0x60, 4, le(1, 4));
        m_file.replace(0xA0, 12, le(log_.at, 8) + le(log_.size, 4));
        m_file.replace(0xAC, 12, le(root.at, 8) + le(root.size, 4));
        return m_file;
    }

private:
    struct Ref { quint64 at = 0, size = 0; };
    QByteArray m_file;
    QMap<quint32, qsizetype> m_counts;
    quint32 m_list = 0x10;

    static QByteArray fileGuid(int n) { return QByteArray::number(n, 16).rightJustified(8, '0') + "-0000-0000-0000-000000000000"; }
    static QByteArray guid() { return QByteArray(15, 'g') + '!'; }
    static QByteArray id(int n) { return guid() + le(quint64(n), 4); }
    Ref put(const QByteArray &b) { const Ref r{quint64(m_file.size()), quint64(b.size())}; m_file += b; return r; }
    static QByteArray node(int kind, const QByteArray &rest, const Ref *ref = nullptr) {
        const QByteArray in = (ref ? le(ref->at, 8) + le(ref->size, 4) : QByteArray()) + rest;
        return le(quint32(kind) | quint32(in.size() + 4) << 10 | (ref ? 2u : 0u) << 27 | 1u << 31, 4) + in;
    }
    Ref list(const QList<QByteArray> &nodes) {
        QByteArray b = le(0xA4567AB1F5F7F4C4ull, 8) + le(m_list, 4) + le(0, 4);
        for (const QByteArray &n : nodes) b += n;
        m_counts[m_list++] = nodes.size();
        return put(b + le(0, 4) + le(~0ull, 8) + le(0, 4) + le(0x8BC215C38233BA4Bull, 8));
    }
    Ref space(int n, const QList<Obj> &objects, int root) {
        QList<QByteArray> in{node(0x0B4, id(9)), node(0x022, {}), node(0x024, le(0, 4) + guid()), node(0x028, {})};
        for (const Obj &o : objects) {
            if (!o.file.isEmpty()) {
                const QString name = "<ifndf>{" + QString(fileGuid(o.n)) + '}', ext = ".png";
                auto words = [](const QString &t) { return le(quint64(t.size()), 4) + QByteArray(reinterpret_cast<const char *>(t.utf16()), t.size() * 2); };
                in << node(0x072, le(quint32(o.n), 4) + le(o.kind, 4) + le(1, 1) + words(name) + words(ext));
                continue;
            }
            QByteArray ids, spaces, props = le(quint64(o.props.size()), 2);
            int refs = 0, spaceRefs = 0;
            for (const Prop &p : o.props) {
                props += le(p.id, 4);
                for (int r : p.refs) if (r > 0) { ids += le(quint32(r), 4); ++refs; } else { spaces += le(quint32(-r), 4); ++spaceRefs; }
            }
            for (const Prop &p : o.props) props += p.bytes;
            const QByteArray all = le(quint32(refs) | (spaceRefs ? 0u : 0x80000000u), 4) + ids + (spaceRefs ? le(quint32(spaceRefs), 4) + spaces : QByteArray()) + props;
            const Ref at = put(all);
            in << node(0x0A4, le(quint32(o.n), 4) + le(o.kind, 4) + le(0, 1) + le(1, 1), &at);
        }
        const Ref group = list(in);
        const Ref revisions = list({node(0x014, id(n) + le(0, 4)), node(0x01E, id(n + 10) + QByteArray(20, 0) + le(1, 4) + le(0, 2)), node(0x0B0, id(9), &group),
                                    node(0x022, {}), node(0x024, le(0, 4) + guid()), node(0x028, {}), node(0x059, le(quint32(root), 4) + le(1, 4)), node(0x01C, {})});
        return list({node(0x00C, id(n)), node(0x010, {}, &revisions)});
    }
};

/// A page with one of everything that is written with the keyboard.
static QList<Maker::Obj> samplePage() {
    using M = Maker;
    QList<M::Obj> o;
    int next = 30;
    const QByteArray widths = QByteArray(1, 2) + M::le(0x40800000, 4) + M::le(0x40000000, 4); // 4 and 2 half inches
    auto paragraph = [&](const QString &text, QList<M::Prop> element = {}, QList<M::Prop> more = {}) {
        const int t = next++, e = next++;
        more << M::text(0x1C22, text);
        bool styled = false;
        for (const auto &p : more) styled |= (p.id & 0x3FFFFFF) == 0x342C;
        if (!styled) more << M::one(0x342C, 10);
        o << M::Obj{t, 0x0006000E, more};
        o << M::Obj{e, 0x0006000D, element << M::many(0x1C1F, {t})};
        return e;
    };
    // the page comes first
    o << M::Obj{1, 0x0006000B, {M::many(0x1C20, {2}), M::many(0x1D5F, {}), M::num(0x1D2A, 0x00CCFFFF)}};
    o << M::Obj{10, 0x0012004D, {M::text(0x1C0A, "Calibri"), M::half(0x1C0B, 22), M::num(0x1C0C, 0xFF000000)}};
    o << M::Obj{11, 0x0012004D, {M::yes(0x1C04), M::num(0x1C0C, 0x000000FF)}};
    o << M::Obj{12, 0x0012004D, {}};
    o << M::Obj{13, 0x0012004D, {M::yes(0x1E16), M::yes(0x1E14)}};
    o << M::Obj{14, 0x0012004D, {M::yes(0x1E14)}};
    o << M::Obj{15, 0x00060012, {M::text(0x1C1A, QString(QChar(1)) + QChar(0x2022))}};
    o << M::Obj{16, 0x00060012, {M::text(0x1C1A, QString(QChar(3)) + QChar(0xFFFD) + QChar(0) + ".")}};
    o << M::Obj{17, 0x00060012, {M::text(0x1C1A, QString(QChar(3)) + QChar(0xFFFD) + QChar(4) + ")")}};
    QList<int> lines;
    lines << paragraph("Red word plain", {}, {M::data(0x1E12, M::le(3, 4)), M::many(0x1E13, {11, 12})});
    lines << paragraph(QString::fromUtf8("سطر عربي"), {M::yes(0x1C34)}, {M::yes(0x3476)});
    const int inner = paragraph("inside", {M::many(0x1C26, {15})});
    lines << paragraph("bullet", {M::many(0x1C26, {15}), M::many(0x1C20, {inner})});
    lines << paragraph("one", {M::many(0x1C26, {16})}) << paragraph("two", {M::many(0x1C26, {16})});
    lines << paragraph("lettered", {M::many(0x1C26, {17})});
    const QString link = QChar(0xFDDF) + QString("HYPERLINK \"https://example.com/a\"");
    lines << paragraph(link + "a link", {}, {M::data(0x1E12, M::le(quint64(link.size()), 4)), M::many(0x1E13, {13, 14})});
    lines << paragraph("one\rtwo\r  three\r");
    QList<int> rows;
    for (int r = 0; r < 2; ++r) {
        QList<int> cells;
        for (int c = 0; c < 2; ++c) {
            const int p = paragraph(QString("r%1c%2()").arg(r).arg(c), {M::yes(0x1C34)}, {M::yes(0x3476), M::byte(0x3477, 1)}), id = next++;
            QList<M::Prop> props{M::many(0x1C20, {p})};
            if (r == 0) props << M::num(0x1E26, 0x0000FF00);
            o << M::Obj{id, 0x00060024, props};
            cells << id;
        }
        const int id = next++;
        o << M::Obj{id, 0x00060023, {M::many(0x1C20, cells)}};
        rows << id;
    }
    const int table = next++, holder = next++;
    o << M::Obj{table, 0x00060022, {M::many(0x1C20, rows), M::yes(0x1D5E), M::data(0x1D66, widths), M::num(0x1C84, 2)}};
    o << M::Obj{holder, 0x0006000D, {M::many(0x1C1F, {table}), M::yes(0x1C34)}};
    lines << holder << paragraph("after the table");
    o << M::Obj{2, 0x0006000C, {M::many(0x1C20, lines), M::real(0x1C14, 2), M::real(0x1C15, 3), M::real(0x1C1B, 10)}};
    return o;
}

static QByteArray png(int w, int h) {
    QImage i(w, h, QImage::Format_RGB32);
    i.fill(QColor("#3060c0"));
    QByteArray b;
    QBuffer to(&b);
    to.open(QIODevice::WriteOnly);
    i.save(&to, "PNG");
    return b;
}

/// Written from the right: held by its right side, with a picture in the middle of the words, and one on the page.
static QList<Maker::Obj> picturePage() {
    using M = Maker;
    QList<M::Obj> o;
    o << M::Obj{1, 0x0006000B, {M::many(0x1C20, {2, 40}), M::many(0x1D5F, {}), M::yes(0x1C92)}};
    o << M::Obj{10, 0x0012004D, {M::text(0x1C0A, "Calibri"), M::half(0x1C0B, 22)}};
    o << M::Obj{20, 0x00060012, {M::text(0x1C1A, QString(QChar(3)) + QChar(0xFFFD) + QChar(0) + ")"), M::num(0x1CB7, 3)}};
    o << M::Obj{21, 0x00060012, {M::text(0x1C1A, QString(QChar(3)) + QChar(0xFFFD) + QChar(0) + ")")}};
    int next = 50;
    QList<int> lines;
    auto line = [&](const QString &words, int number = 0) {
        o << M::Obj{next, 0x0006000E, {M::text(0x1C22, words), M::one(0x342C, 10)}};
        QList<M::Prop> e{M::many(0x1C1F, {next})};
        if (number) e << M::many(0x1C26, {number});
        o << M::Obj{next + 1, 0x0006000D, e};
        lines << next + 1;
        next += 2;
    };
    line("before", 20);
    line("");
    line("counted on", 21);
    o << M::Obj{30, 0x00080039, {}, png(40, 20)};
    o << M::Obj{31, 0x00060011, {M::one(0x1C3F, 30), M::real(0x1C1B, 4), M::real(0x1C1C, 2), M::num(0x1C84, 2), M::num(0x1C3E, 2)}};
    o << M::Obj{32, 0x0006000D, {M::many(0x1C1F, {31})}};
    lines << 32;
    line("after");
    o << M::Obj{2, 0x0006000C, {M::many(0x1C20, lines), M::real(0x1C14, 12), M::real(0x1C15, 3), M::real(0x1C1B, 10), M::num(0x1C84, 11)}};
    o << M::Obj{40, 0x00060011, {M::one(0x1C3F, 30), M::real(0x1C14, 20), M::real(0x1C15, 5), M::real(0x1C1B, 4), M::real(0x1C1C, 2), M::num(0x1C84, 11)}};
    return o;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTextStream out(stdout);
    QTemporaryDir tmp;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("settings"));
    QStandardPaths::setTestModeEnabled(true);
    sn::loadFonts();
    int failed = 0;
    auto check = [&](bool ok, const QString &what) { out << (ok ? "ok   " : "FAIL ") << what << Qt::endl; failed += !ok; };
    auto spoil = [&](const QByteArray &good, int seconds, quint32 seed) { // damaged copies: any answer will do, but an answer
        QRandomGenerator random(seed);
        QElapsedTimer t;
        int tried = 0;
        for (t.start(); t.elapsed() < seconds * 1000; ++tried) {
            QByteArray bad = good;
            if (random.bounded(4) == 0) bad.truncate(random.bounded(int(bad.size())));
            for (int i = random.bounded(1, 12); i > 0 && !bad.isEmpty(); --i) {
                const int at = random.bounded(int(bad.size())); // small values and large ones both break counts and offsets
                bad[at] = random.bounded(3) ? char(random.bounded(256)) : random.bounded(2) ? char(255) : char(0);
            }
            QString error;
            sn::one::read(bad, &error);
        }
        return tried;
    };
    if (argc > 3 && QByteArray(argv[2]) == "spoil") {
        QFile f(QString::fromLocal8Bit(argv[1]));
        if (!f.open(QIODevice::ReadOnly)) return 2;
        out << spoil(f.readAll(), 30, QByteArray(argv[3]).toUInt()) << " damaged copies read" << Qt::endl;
        return 0;
    }
    if (argc > 1) {
        QFile f(QString::fromLocal8Bit(argv[1]));
        if (!f.open(QIODevice::ReadOnly) && QByteArray(argv[1]) != "sample") return 2;
        const QByteArray bytes = QByteArray(argv[1]).endsWith(".one") ? f.readAll() : Maker().file(samplePage());
        QString error;
        QElapsedTimer t;
        t.start();
        const auto pages = sn::one::read(bytes, &error);
        out << pages.size() << " pages in " << t.elapsed() << " ms " << error << Qt::endl;
        for (const auto &p : pages)
            out << "strokes " << p.strokes.size() << " images " << p.images.size() << " boxes " << p.blocks.size() << " paper "
                << QString::fromUtf8(QJsonDocument(p.paper).toJson(QJsonDocument::Compact)) << " lost " << p.lost.join("; ") << Qt::endl;
        for (const auto &p : pages) { // where things are, and how much room they take
            for (const auto &b : p.blocks) {
                const auto o = b.toObject();
                QTextDocument doc;
                sn::rich::Style st;
                st.ink = Qt::black;
                sn::rich::load(&doc, o.value("html").toString(), sn::ownStyle(o, st));
                doc.setTextWidth(o.value("w").toDouble());
                out << "box " << o.value("x").toDouble() << ' ' << o.value("y").toDouble() << ' ' << o.value("w").toDouble() << " x " << doc.size().height() << Qt::endl;
                if (qEnvironmentVariableIsSet("LINES"))
                    for (auto line = doc.begin(); line.isValid(); line = line.next()) {
                        const auto at = doc.documentLayout()->blockBoundingRect(line);
                        out << "   " << at.y() << " h " << at.height() << " lines " << line.layout()->lineCount() << " letters " << line.text().size()
                            << " size " << line.begin().fragment().charFormat().intProperty(QTextFormat::FontPixelSize) << '/' << line.charFormat().intProperty(QTextFormat::FontPixelSize) << Qt::endl;
                    }
            }
            for (int i = 0; i < std::min<int>(3, int(p.strokes.size())); ++i) {
                const QRectF r = sn::Stroke::fromJson(p.strokes.at(i).toObject()).box;
                out << "stroke " << r.x() << ' ' << r.y() << ' ' << r.width() << " x " << r.height() << Qt::endl;
            }
        }
        if (argc > 2 && !pages.isEmpty()) {
            sn::Library lib;
            lib.setDevice("test");
            lib.open(tmp.filePath("data"));
            QString parent;
            for (const char *type : {"bag", "book", "section"}) parent = lib.addItem(type, parent, type);
            const auto &p = pages.at(argc > 3 ? QByteArray(argv[3]).toInt() : 0);
            const QString id = lib.addItem("page", parent, p.title, {{"createdAt", p.created}});
            lib.saveLocal(sn::Kind::Doc, {{"id", id}, {"paper", p.paper}, {"strokes", p.strokes}, {"blocks", p.blocks}, {"images", p.images}, {"pdfs", QJsonArray()}});
            sn::ToolState tools;
            sn::PageView v(&lib, &tools);
            v.resize(1900, 1800);
            v.show();
            v.open(id);
            v.resetTransform();
            const double zoom = argc > 4 ? QByteArray(argv[4]).toDouble() : 0.95;
            v.scale(zoom, zoom);
            v.centerOn(argc > 5 ? QByteArray(argv[5]).toDouble() : 0, argc > 6 ? QByteArray(argv[6]).toDouble() : 0);
            QElapsedTimer wait;
            for (wait.start(); wait.elapsed() < 1500;) app.processEvents(QEventLoop::AllEvents, 50);
            v.grab().save(QString::fromLocal8Bit(argv[2]));
        }
        return 0;
    }

    QString error;
    check(sn::one::read({}, &error).isEmpty() && !error.isEmpty(), "nothing is refused");
    check(sn::one::read(QByteArray(5000, 'x'), &error).isEmpty() && error.contains(".one"), "another file is refused");
    const QByteArray good = Maker().file(samplePage());
    const auto pages = sn::one::read(good, &error);
    check(pages.size() == 1, "a page is read " + error);
    if (pages.size() == 1) {
        const auto &p = pages.first();
        QString html;
        for (const auto &b : p.blocks) html += b.toObject().value("html").toString();
        static const QRegularExpression ids(" data-id=\"b[^\"]*\"| data-id=\"(?!x-)[^\"]*\"");
        html.remove(ids);
        auto has = [&](const char *what) { check(html.contains(QString::fromUtf8(what)), QString("there is ") + QString::fromUtf8(what)); };
        check(p.blocks.size() == 1 && p.lost.isEmpty(), "one box, the table in it");
        const auto a = p.blocks.at(0).toObject();
        check(a.value("x") == 96 && a.value("y") == 144 && a.value("w") == 480, "the box is where it was");
        has("<table data-id=\"x-t302-mc\">"); // on a right-to-left line, but itself from the left
        has("one<br>two<br>&nbsp;&nbsp;three");
        has("<td dir=\"ltr\" style=\"text-align:center");
        check(p.paper.value("bg") == "#ffffcc", "the page keeps its colour");
        has("<b><span style=\"color:#ff0000;font-size:15px;font-family:'Calibri'\">Red</span></b>");
        has("<div dir=\"rtl\">");
        has("<ul");
        has("inside");
        has("<ol");
        has("a)");
        has("href=\"https://example.com/a\"");
        has("background-color:#00ff00");
        has("width:67%");
        check(!html.contains("HYPERLINK") && html.count("<td") == 4 && html.count("<li") == 4, "nothing else is in it");
        if (failed) out << html << Qt::endl;
    }
    {
        sn::Library lib;
        lib.setDevice("test");
        lib.open(tmp.filePath("data"));
        QString section;
        for (const char *type : {"bag", "book", "section"}) section = lib.addItem(type, section, type);
        const QString start = lib.addItem("page", section, "First");
        sn::SyncServer server(&lib);
        sn::MainWindow w(&lib, &server);
        w.resize(1300, 850);
        w.show();
        QFile f(tmp.filePath("Lecture.one"));
        check(f.open(QIODevice::WriteOnly) && f.write(good) == good.size(), "a file to open");
        f.close();
        w.importOneNote(f.fileName(), section);
        app.processEvents();
        auto *view = w.findChild<sn::PageView *>();
        const QString id = view->pageId();
        check(id != start && lib.item(id).value("parentId") == section && lib.item(id).value("title") == "Lecture", "the page opens in the section");
        const auto boxes = view->scene()->items();
        int texts = 0;
        for (QGraphicsItem *i : boxes)
            if (auto *t = dynamic_cast<sn::TextBox *>(i); t && t->toPlainText().contains("Red word")) {
                ++texts;
                check(t->document()->defaultFont().pixelSize() == 15, "its letters have their own size");
                QTextCursor c(t->document());
                c.insertText("More ");
            }
        check(texts == 1, "the words are on the page");
        view->save();
        const auto blocks = lib.doc(id).value("blocks").toArray();
        check(blocks.size() == 1 && blocks.at(0).toObject().value("html").toString().contains("More")
              && blocks.at(0).toObject().value("html").toString().contains("font-size:15px"), "an edited box still says its size");
    }
    const QByteArray pictured = Maker().file(picturePage());
    {
        const auto read = sn::one::read(pictured, &error);
        check(read.size() == 1 && read.first().blocks.size() == 1 && read.first().images.size() == 2 && read.first().lost.isEmpty(), "words and the picture in them are one box");
        if (read.size() == 1 && read.first().blocks.size() == 1 && read.first().images.size() == 2) {
            const auto &p = read.first();
            const QJsonObject b = p.blocks.at(0).toObject();
            QJsonObject in, on;
            for (const auto &v : p.images) (sn::standsInText(v.toObject()) ? in : on) = v.toObject();
            const QString html = b.value("html").toString();
            check(b.value("x") == 96 && b.value("w") == 480, "a box held by its right side");
            check(on.value("x") == 768 && on.value("y") == 240 && on.value("w") == 192, "a picture held by its right side");
            check(in.value("in") == b.value("id") && sn::rich::namesPicture(html, in.value("id").toString()) && !html.contains("base64"), "the box names its picture");
            check(std::abs(in.value("x").toDouble() - (96 + 240 - 96)) < 2 && in.value("y").toDouble() > 144 + 50 && in.value("h") == 96, "which stands in the middle of its line");
            check(html.contains("3)") && html.contains("4)"), "the count goes on after an empty line");

            sn::Library lib;
            lib.setDevice("test");
            lib.open(tmp.filePath("pictures"));
            QString section;
            for (const char *type : {"bag", "book", "section"}) section = lib.addItem(type, section, type);
            const QString id = lib.addItem("page", section, "Pictures");
            lib.saveLocal(sn::Kind::Doc, {{"id", id}, {"paper", p.paper}, {"strokes", p.strokes}, {"blocks", p.blocks}, {"images", p.images}, {"pdfs", QJsonArray()}});
            sn::ToolState tools;
            sn::PageView v(&lib, &tools);
            v.resize(1200, 800);
            v.show();
            v.open(id);
            app.processEvents();
            auto boxes = [&] {
                QList<sn::TextBox *> out;
                for (QGraphicsItem *i : v.scene()->items()) if (auto *t = dynamic_cast<sn::TextBox *>(i)) out << t;
                return out;
            };
            auto inside = [&] { return std::count_if(v.data().images.cbegin(), v.data().images.cend(), [](const QJsonObject &o) { return sn::standsInText(o); }); };
            auto cursorOnPicture = [&](sn::TextBox *t) {
                const int at = int(t->document()->toRawText().indexOf(QChar::ObjectReplacementCharacter));
                QTextCursor c(t->document());
                c.setPosition(at);
                c.setPosition(at + 1, QTextCursor::KeepAnchor);
                return c;
            };
            const QImage seen = v.grab().toImage();
            const QPoint middle = v.mapFromScene(QPointF(in.value("x").toDouble() + 96, in.value("y").toDouble() + 48));
            check(seen.pixelColor(middle * seen.devicePixelRatio()) == QColor("#3060c0"), "the text draws it");
            {
                QPrinter printer(QPrinter::HighResolution);
                printer.setOutputFormat(QPrinter::PdfFormat);
                printer.setOutputFileName(tmp.filePath("pictures.pdf"));
                printer.setPageSize(QPageSize(QPageSize::A4));
                printer.setPageMargins({});
                sn::printPage(&lib, v, printer);
                QPdfDocument pdf;
                pdf.load(tmp.filePath("pictures.pdf"));
                const QImage sheet = pdf.render(0, QSize(794, 1123));
                const QColor c = sheet.isNull() ? QColor() : sheet.pixelColor(int(in.value("x").toDouble()) + 96, int(in.value("y").toDouble()) + 48);
                check(std::abs(c.red() - 0x30) < 12 && std::abs(c.blue() - 0xc0) < 12, "and so does a PDF " + c.name());
            }

            // written in: it moves down, and its record with it
            QTextCursor c(boxes().first()->document());
            c.insertText("first\n");
            v.save();
            auto stored = [&](const QString &pic) {
                for (const auto &o : lib.doc(id).value("images").toArray()) if (o.toObject().value("id").toString() == pic) return o.toObject();
                return QJsonObject();
            };
            const QString pic = in.value("id").toString();
            check(stored(pic).value("y").toDouble() > in.value("y").toDouble() + 10 && !stored(pic).value("src").toString().isEmpty(), "it is stored where it is now");
            check(lib.doc(id).value("blocks").toArray().at(0).toObject().value("html").toString().contains("<br></span>"), "an empty line keeps its size");

            // deleted from the text and brought back
            c = cursorOnPicture(boxes().first());
            c.removeSelectedText();
            v.save();
            check(inside() == 0 && stored(pic).isEmpty(), "deleted from the text it is gone");
            v.undo();
            v.save();
            check(inside() == 1 && !stored(pic).isEmpty() && !cursorOnPicture(boxes().first()).charFormat().stringProperty(sn::rich::PictureProp).isEmpty(), "undo brings it back");

            // copied with its box, and with the words
            const auto near = v.mapFromScene(QPointF(96 - 5, 200));
            QMouseEvent down(QEvent::MouseButtonPress, near, v.viewport()->mapToGlobal(near), Qt::LeftButton, Qt::LeftButton, {});
            QMouseEvent up(QEvent::MouseButtonRelease, near, v.viewport()->mapToGlobal(near), Qt::LeftButton, Qt::NoButton, {});
            QApplication::sendEvent(v.viewport(), &down);
            QApplication::sendEvent(v.viewport(), &up);
            v.duplicateSelection();
            v.save();
            QSet<QString> ids, holders;
            for (const auto &o : v.data().images) if (sn::standsInText(o)) { ids.insert(o.value("id").toString()); holders.insert(o.value("in").toString()); }
            check(boxes().size() == 2 && ids.size() == 2 && holders.size() == 2, "a copy of the box has a picture of its own");
            v.deleteSelection();
            v.save();
            check(boxes().size() == 1 && inside() == 1, "and takes it along when it goes");
            v.activateWindow();
            boxes().first()->setFocus();
            boxes().first()->setTextCursor(cursorOnPicture(boxes().first()));
            app.processEvents();
            v.copyText(false);
            check(copied()->mimeData()->html().contains("src=\"data:image/png"), "other programs get the picture");
            QTextCursor end(boxes().first()->document());
            end.movePosition(QTextCursor::End);
            boxes().first()->setTextCursor(end);
            v.paste();
            v.save();
            check(inside() == 2 || boxes().size() == 2, "pasted among the words");
            v.reload();
            check(inside() == 2, "all of it is read again");

            // a version that drops what it does not know leaves the picture on the page
            QJsonObject doc = lib.doc(id);
            QJsonArray blocks = doc.value("blocks").toArray();
            static const QRegularExpression img("<img[^>]*>");
            for (int i = 0; i < blocks.size(); ++i) {
                QJsonObject o = blocks[i].toObject();
                o.insert("html", o.value("html").toString().remove(img));
                blocks[i] = o;
            }
            doc.insert("blocks", blocks);
            lib.saveLocal(sn::Kind::Doc, doc);
            v.reload();
            check(inside() == 0 && v.data().images.size() == 3, "words rewritten elsewhere do not lose it");
        }
    }
    check(spoil(good, 5, 1) > 50, "damaged files do no harm");
    check(spoil(pictured, 5, 2) > 50, "nor do damaged ones with pictures");
    return failed ? 1 : 0;
}
