// What the objects of a page mean is in [MS-ONE]; ink is not described there and was worked out from real pages.
#include "onenote.h"
#include "sysimage.h"
#include "core/library.h"
#include "ink.h"
#include "onestore.h"
#include "paint.h"
#include "richtext.h"
#include <QBuffer>
#include <QHash>
#include <QImage>
#include <QLineF>
#include <QRegularExpression>
#include <QSet>
#include <QTextDocument>
#include <algorithm>
#include <cmath>

namespace sn::one {

namespace {

enum Kind : quint32 {
    SectionNode = 0x00060007, PageSeries = 0x00060008, PageNode = 0x0006000B, OutlineNode = 0x0006000C, ElementNode = 0x0006000D, TextNode = 0x0006000E,
    ImageNode = 0x00060011, NumberNode = 0x00060012, InkNode = 0x00060014, GroupNode = 0x00060019, TableNode = 0x00060022, RowNode = 0x00060023,
    CellNode = 0x00060024, TitleNode = 0x0006002C, FileNode = 0x00060035
};

enum Prop : quint32 {
    Bold = 0x1C04, Italic = 0x1C05, Underline = 0x1C06, Strike = 0x1C07, Super = 0x1C08, Sub = 0x1C09, Font = 0x1C0A, FontSize = 0x1C0B, FontColor = 0x1C0C,
    Highlight = 0x1C0D, BodyAlign = 0x1C13, OffsetX = 0x1C14, OffsetY = 0x1C15, NumberFormat = 0x1C1A, MaxWidth = 0x1C1B, MaxHeight = 0x1C1C, Content = 0x1C1F,
    Children = 0x1C20, Words = 0x1C22, ListNodes = 0x1C26, ElementRtl = 0x1C34, Picture = 0x1C3F, WebPicture = 0x34C8, Background = 0x1D13, ListRestart = 0x1CB7,
    RuleShown = 0x1CD3, RuleSpacing = 0x1CD4, RuleColor = 0x1CD5, UsualWidth = 0x1CDB, CachedTitle = 0x1CF3, TitlePart = 0x1D5F, Created = 0x1D09,
    PageColor = 0x1D2A, SpacesOfSeries = 0x1D63, BordersShown = 0x1D5E, ColumnWidths = 0x1D66, FileName = 0x1D9C, RunEnds = 0x1E12, RunFormats = 0x1E13,
    IsLink = 0x1E14, Hidden = 0x1E16, LinkUrl = 0x1E20, CellColor = 0x1E26, InkScaleX = 0x1C46, InkScaleY = 0x1C47, ParagraphStyle = 0x342C,
    ReadsRtl = 0x3476, ParagraphAlign = 0x3477, AsciiWords = 0x3498, TagStates = 0x3489, TagDefinition = 0x3488, TagShape = 0x3464, TagStatus = 0x3470,
    TagHighlight = 0x3465, PictureWidth = 0x34CD, PictureHeight = 0x34CE, IsMath = 0x3401, RuleGroups = 0x352C, RuleAngle = 0x352E, RuleLines = 0x352F,
    AlignInParent = 0x1C84, AlignSelf = 0x1C3E, RuleGap = 0x3530, InkData = 0x3415, InkStrokes = 0x3416, InkPen = 0x3409, InkDimensions = 0x340A, InkPath = 0x340B, PenHeight = 0x340C, PenWidth = 0x340D,
    PenColor = 0x340F, NoPressure = 0x3411, RasterOp = 0x3413
};

constexpr double kUnit = 48;            // OneNote measures in half inches, we in 1/96 inch
constexpr double kIndent = 36;          // one level further in
constexpr double kCellRoom = 7;         // what a column takes besides its width
constexpr double kInk = 96.0 / 2540.0;  // and ink in 1/100 mm

QString esc(const QString &s) { return s.toHtmlEscaped(); }

/// 0x00BBGGRR; anything in the top byte means "as usual".
QString colorOf(const Props &p, quint32 id) {
    const quint32 c = p.num(id, 0xFF000000);
    return c >> 24 ? QString() : QColor(int(c & 255), int(c >> 8 & 255), int(c >> 16 & 255)).name();
}

/// The fraction that begins at a byte.
double realAt(const QByteArray &d, qsizetype at) {
    Props one;
    for (int k = 3; k >= 0; --k) one.all[1].n = one.all[1].n << 8 | quint8(d[at + k]);
    return one.real(1);
}

/// Numbers of seven bits a byte, the lowest bit of each number its sign.
QList<qint64> numbers(const QByteArray &d) {
    QList<qint64> out;
    quint64 v = 0;
    int shift = 0;
    for (const char ch : d) {
        const quint8 c = quint8(ch);
        if (shift < 63) v |= quint64(c & 127) << shift;
        shift += 7;
        if (c & 128) continue;
        out << ((v & 1) ? -qint64(v >> 1) : qint64(v >> 1));
        v = 0;
        shift = 0;
    }
    return out;
}

/// One line of text, or something that stands between lines.
struct Line {
    enum What { Text, Table } what = Text; // a picture is a line of text too
    int level = 0;
    QString html;              // of a line of text
    QString list;              // "ul", "ol" or nothing
    QString dir = "auto", align;
    const Object *object = nullptr;
};

class Converter {
public:
    explicit Converter(const Store &store) : m_store(store) {}

    Page page(const Space &space, const Object &node) {
        m = &space;
        m_page = {};
        m_strokes.clear();
        m_images.clear();
        m_blocks.clear();
        paper(node.props);
        for (const Id &id : node.props.ids(TitlePart)) title(m->at(id));
        if (const Object *about = m->root(2); about && m_page.title.isEmpty()) m_page.title = about->props.text(CachedTitle).trimmed();
        for (const Id &id : node.props.ids(Children)) onPage(m->at(id));
        finish();
        return m_page;
    }

private:
    const Store &m_store;
    const Space *m = nullptr;
    Page m_page;
    QList<Stroke> m_strokes;
    QList<QJsonObject> m_images;
    struct Block {
        double x, y, w, h;
        QString html;
        int size;
        QString id = newId();
        QList<QJsonObject> pictures = {}; // that stand in its words
        struct Drawing { QString room; qsizetype from, to; QPointF corner; };
        QList<Drawing> drawings = {}; // ink in its words: the strokes, and what keeps room for them
    };
    QList<Block> m_blocks;
    QList<QJsonObject> m_inText; // the pictures of the box being read
    QList<Block::Drawing> m_inkInText;
    int m_depth = 0;

    void lost(const QString &what) { if (!m_page.lost.contains(what)) m_page.lost << what; }

    // ------------------------------------------------ the paper

    void paper(const Props &p) {
        QJsonObject o = defaultPaper();
        // white unless it was given a colour: what was written for white paper has to stay readable
        const QString own = colorOf(p, PageColor);
        o.insert("bg", own.isEmpty() ? "#ffffff" : own);
        o.insert("rule", "none");
        o.insert("margin", false);
        const double gap = p.real(RuleSpacing) * kUnit;
        if (p.num(RuleShown) && gap > 8 && gap < 400) {
            bool grid = false, margin = false;
            if (const Value *groups = p.get(RuleGroups))
                for (const Props &g : groups->sets) {
                    if (std::abs(g.real(RuleAngle) - 90) > 1) continue; // these run down the page
                    if (const Value *lines = g.get(RuleLines))
                        for (const Props &l : lines->sets) (l.num(RuleGap) ? grid : margin) = true;
                }
            QString best;
            for (const auto &r : ruleStyles())
                if (ruleKind(r.first) == (grid ? "grid" : "lines")
                    && (best.isEmpty() || std::abs(ruleSpacing(r.first) - gap) < std::abs(ruleSpacing(best) - gap))) best = r.first;
            o.insert("rule", best);
            o.insert("gap", std::round(gap * 100) / 100);
            o.insert("margin", margin);
            if (const quint32 c = p.num(RuleColor); c >> 24 == 255) o.insert("line", QColor::fromRgb(c).name());
        }
        m_page.paper = o;
    }

    void title(const Object *t) {
        if (!t) return;
        for (const Id &o : t->props.ids(Children)) {
            const Object *outline = m->at(o);
            if (!outline) continue;
            for (const Id &e : outline->props.ids(Children)) {
                const Object *element = m->at(e);
                if (!element) continue;
                for (const Id &c : element->props.ids(Content)) {
                    const Object *text = m->at(c);
                    if (!text) continue;
                    if (text->kind == InkNode) { ink(*text, 0, 0); continue; }
                    if (text->kind != TextNode) continue;
                    if (text->props.on(0x1CB4) || element->props.on(0x1CB4)) {
                        m_page.title = plainWords(text->props).simplified();
                    } else if (!m_page.created) {
                        if (const quint32 s = element->props.num(Created)) m_page.created = (s + 315532800.0) * 1000; // counted from 1980
                    }
                }
            }
        }
    }

    // ------------------------------------------------ what lies on the page

    void onPage(const Object *o) {
        if (!o) return;
        const double x = o->props.real(OffsetX) * kUnit, y = o->props.real(OffsetY) * kUnit; // of its left side, or another: see leftOf()
        switch (o->kind) {
        case OutlineNode: outline(*o, x, y); break;
        case ImageNode:
            if (QJsonObject i = image(*o); !i.isEmpty()) {
                i.insert("x", leftOf(*o, x, i.value("w").toDouble()));
                i.insert("y", y);
                if (o->props.on(Background)) { i.insert("back", 1); i.insert("lock", 1); }
                m_images << i;
            }
            break;
        case InkNode: ink(*o, 0, 0); break;
        case FileNode: attachment(*o, x, y); break;
        case TitleNode: title(o); break;
        default: break;
        }
    }

    /// The place written for a thing on the page is that of its left side, its middle or its right side.
    /// What was written from the right to the left is held by its right side.
    static double leftOf(const Object &o, double x, double width) {
        switch (o.props.num(AlignInParent) & 7) {
        case 2: return x - width / 2;
        case 3: return x - width;
        default: return x;
        }
    }

    /// Where a picture or table stands on its line.
    static QString sideOf(const Object &o) {
        const quint32 side = (o.props.has(AlignSelf) ? o.props.num(AlignSelf) : o.props.num(AlignInParent)) & 7;
        return side == 2 ? "center" : side == 3 ? "right" : QString();
    }

    static QSizeF imageSize(const Object &o) {
        double w = o.props.real(MaxWidth) * kUnit, h = o.props.real(MaxHeight) * kUnit;
        const double pw = o.props.real(PictureWidth) * kUnit, ph = o.props.real(PictureHeight) * kUnit;
        if (w <= 0 && h <= 0) { w = pw; h = ph; }
        else if (h <= 0) h = pw > 0 ? w * ph / pw : w;
        else if (w <= 0) w = ph > 0 ? h * pw / ph : h;
        return {w, h};
    }

    /// The picture as we keep it, without a place; empty when it could not be read.
    QJsonObject image(const Object &o) {
        QByteArray bytes;
        QString ext;
        // the picture, or the copy kept for the web when that is all there is, or all that can be read
        QImage decoded;
        for (const quint32 which : {quint32(Picture), quint32(WebPicture)})
            for (const Id &id : o.props.ids(which)) {
                const Object *f = m->at(id);
                const QByteArray b = f ? m_store.fileOf(*f) : QByteArray();
                if (b.isEmpty() || !bytes.isEmpty()) continue;
                ext = f->ext;
                if (!b.startsWith("\x89PNG") && !b.startsWith("\xFF\xD8")) {
                    decoded = QImage::fromData(b);
                    if (decoded.isNull()) decoded = systemImage(b);
                    if (decoded.isNull()) continue;
                }
                bytes = b;
            }
        if (bytes.isEmpty()) {
            lost(ext.isEmpty() ? QString("a picture whose data is not in the file (its place is empty)")
                               : "a picture of a kind that cannot be shown (" + ext + "; its place is empty)");
            return {};
        }
        QString mime;
        if (bytes.startsWith("\x89PNG")) mime = "png";
        else if (bytes.startsWith("\xFF\xD8")) mime = "jpeg";
        else {
            const QImage &img = decoded;
            QByteArray png;
            QBuffer to(&png);
            to.open(QIODevice::WriteOnly);
            img.save(&to, "PNG");
            bytes = png;
            mime = "png";
        }
        QSizeF s = imageSize(o);
        if (s.isEmpty()) {
            const QImage img = QImage::fromData(bytes);
            if (img.isNull()) { lost("a damaged picture"); return {}; }
            s = img.size();
        }
        return {{"id", newId()}, {"w", std::round(s.width() * 10) / 10}, {"h", std::round(s.height() * 10) / 10}, {"r", 0},
                {"src", "data:image/" + mime + ";base64," + QString::fromLatin1(bytes.toBase64())}};
    }

    void attachment(const Object &o, double x, double y) {
        const QString name = o.props.text(FileName);
        if (name.isEmpty()) return;
        lost("the attached file \"" + name + "\" (its name is on the page)");
        m_blocks << Block{x, y, 260, 0, "<div dir=\"auto\">" + esc(name) + "</div>", 15};
    }

    // ------------------------------------------------ ink

    /// The strokes of a drawing and of the drawings inside it; what they cover.
    QRectF ink(const Object &o, double x, double y) {
        if (m_depth > 20) return {};
        ++m_depth;
        x += o.props.real(OffsetX) * kUnit;
        y += o.props.real(OffsetY) * kUnit;
        QRectF box;
        const double kx = o.props.real(InkScaleX, 1) * kInk, ky = o.props.real(InkScaleY, 1) * kInk;
        for (const Id &id : o.props.ids(InkData))
            if (const Object *data = m->at(id))
                for (const Id &one : data->props.ids(InkStrokes))
                    if (const Object *s = m->at(one)) box |= stroke(s->props, x, y, kx, ky);
        for (const quint32 list : {quint32(Children), quint32(Content)})
            for (const Id &id : o.props.ids(list))
                if (const Object *in = m->at(id); in && in->kind == InkNode) box |= ink(*in, x, y);
        --m_depth;
        return box;
    }

    QRectF stroke(const Props &p, double x, double y, double kx, double ky) {
        const Object *pen = nullptr;
        for (const Id &id : p.ids(InkPen)) pen = m->at(id);
        QList<qint64> v = numbers(p.data(InkPath));
        if (v.size() < 3) return {};
        const qsizetype total = std::min<qsizetype>(qsizetype(std::max<qint64>(0, v.first())), v.size() - 1);
        // what each point has: across, down, pressure and perhaps more, with 32 bytes said about each
        static const QByteArray kX = QByteArray::fromHex("8f6a8a59c052a04b93afaf357411a561"), kY = QByteArray::fromHex("759f3fb5e0049844a7eec30dbb5a9011"),
                                kForce = QByteArray::fromHex("2d500773f4f9184eb3f22ce1b1a3610c");
        const QByteArray dims = pen ? pen->props.data(InkDimensions) : QByteArray();
        const int nd = dims.size() >= 64 ? int(dims.size() / 32) : 2;
        int ix = 0, iy = 1, ip = -1;
        double most = 32767;
        for (int i = 0; i < nd && dims.size() >= 64; ++i) {
            const QByteArray kind = dims.mid(i * 32, 16);
            if (kind == kX) ix = i;
            else if (kind == kY) iy = i;
            else if (kind == kForce) {
                ip = i;
                qint32 top = 0;
                for (int k = 3; k >= 0; --k) top = qint32(quint32(top) << 8 | quint8(dims[i * 32 + 20 + k]));
                if (top > 0) most = top;
            }
        }
        const qsizetype n = total / nd;
        if (!n) return {};
        const Props none;
        const Props &q = pen ? pen->props : none;
        const bool hl = q.num(RasterOp) == 9; // the pen lets what is under it through
        const double tall = q.real(PenHeight, 53) * kInk, wide = q.real(PenWidth, 53) * kInk;
        const bool force = ip >= 0 && !hl && !q.on(NoPressure);
        Stroke s = Stroke::make(hl, q.has(PenColor) ? colorOf(q, PenColor) : QString(), std::round(std::clamp(std::max(tall, wide), 0.3, 60.0) * 100) / 100);
        if (s.color.isEmpty()) s.setColor("auto");
        s.noPressure = !force;
        qint64 a = 0, b = 0, c = 0;
        QList<QPointF> at;
        QList<double> press;
        for (qsizetype i = 0; i < n; ++i) { // each number is the step from the one before
            a += v[1 + ix * n + i];
            b += v[1 + iy * n + i];
            if (ip >= 0) c += v[1 + ip * n + i];
            at << QPointF(x + double(a) * kx, y + double(b) * ky);
            // OneNote's width runs from 0.25 to 1.75 of the pen, ours from 0.35 to 1.65
            press << (force ? std::clamp((1.5 * std::clamp(double(c) / most, 0.0, 1.0) - 0.1) / 1.3, 0.0, 1.0) : 0.5);
        }
        if (hl && std::min(tall, wide) < s.w * 0.6) flatEnds(at, press, (s.w - std::min(tall, wide)) / 2);
        keepCorners(at, press);
        for (qsizetype i = 0; i < at.size(); ++i) {
            if (!std::isfinite(at[i].x()) || !std::isfinite(at[i].y()) || std::abs(at[i].x()) > 2e5 || std::abs(at[i].y()) > 2e5) return {};
            s.add(at[i].x(), at[i].y(), press[i]);
        }
        s.updateBox();
        m_strokes << s;
        return s.box;
    }

    /// OneNote joins the points by straight lines, we by curves. Points added along a long line keep it
    /// straight and its corners sharp: a rectangle is only five points.
    static void keepCorners(QList<QPointF> &at, QList<double> &press) {
        QList<QPointF> a;
        QList<double> p;
        for (qsizetype i = 0; i < at.size(); ++i) {
            if (i) {
                const QPointF d = at[i] - at[i - 1];
                const double l = std::hypot(d.x(), d.y());
                if (l > 9) {
                    // from each end in steps that grow threefold: evenly enough for a curve to stay on the line
                    QList<double> from;
                    for (double step = 1.5, o = step; o < l / 2; step *= 3, o += step) from << o;
                    for (double o : std::as_const(from)) { a << at[i - 1] + d * (o / l); p << press[i - 1]; }
                    for (qsizetype k = from.size(); k-- > 0;) { a << at[i] - d * (from[k] / l); p << press[i]; }
                }
            }
            a << at[i];
            p << press[i];
        }
        at = a;
        press = p;
    }

    /// A flat tip ends where the stroke does; our round one reaches further, so it is stopped a little earlier.
    static void flatEnds(QList<QPointF> &at, QList<double> &press, double by) {
        double length = 0;
        for (qsizetype i = 1; i < at.size(); ++i) length += QLineF(at[i - 1], at[i]).length();
        by = std::min(by, length / 2 - 0.5);
        if (by <= 0) return;
        for (int end = 0; end < 2; ++end) {
            double left = by;
            while (at.size() > 2) {
                const double d = QLineF(at[0], at[1]).length();
                if (d > left) break;
                left -= d;
                at.removeFirst();
                press.removeFirst();
            }
            const double d = QLineF(at[0], at[1]).length();
            if (d > 0) at[0] += (at[1] - at[0]) * std::min(1.0, left / d);
            std::reverse(at.begin(), at.end());
            std::reverse(press.begin(), press.end());
        }
    }

    // ------------------------------------------------ text

    static QString rawWords(const Props &p) {
        if (p.has(Words)) return p.text(Words);
        QString s = QString::fromLatin1(p.data(AsciiWords));
        while (s.endsWith(QChar(0))) s.chop(1);
        return s;
    }

    /// The text without the addresses hidden in it.
    static QString plainWords(const Props &p) {
        static const QRegularExpression link(QStringLiteral("\uFDDFHYPERLINK \"[^\"]*\""));
        return rawWords(p).remove(link);
    }

    struct Look {
        bool bold = false, italic = false, under = false, strike = false, sup = false, sub = false;
        QString font, color, back;
        int size = 15; // pixels
        void take(const Props &p) {
            auto yes = [&](bool &to, quint32 id) { if (p.has(id)) to = p.on(id); };
            yes(bold, Bold); yes(italic, Italic); yes(under, Underline); yes(strike, Strike); yes(sup, Super); yes(sub, Sub);
            if (p.has(Font)) font = p.text(Font);
            if (p.has(FontSize)) size = std::clamp(int(std::round(p.num(FontSize) / 2.0 * 96 / 72)), 6, 200);
            if (p.has(FontColor)) color = colorOf(p, FontColor);
            if (p.has(Highlight)) back = colorOf(p, Highlight);
        }
        QString dress(const QString &html, bool link) const {
            QStringList css;
            if (!color.isEmpty() && !link) css << "color:" + color;
            if (!back.isEmpty()) css << "background-color:" + back;
            css << QString("font-size:%1px").arg(size);
            if (!font.isEmpty()) css << "font-family:'" + esc(QString(font).remove('\'')) + '\'';
            QString s = "<span style=\"" + css.join(';') + "\">" + html + "</span>";
            if (bold) s = "<b>" + s + "</b>";
            if (italic) s = "<i>" + s + "</i>";
            if (under && !link) s = "<u>" + s + "</u>";
            if (strike) s = "<s>" + s + "</s>";
            if (sub) s = "<sub>" + s + "</sub>";
            if (sup) s = "<sup>" + s + "</sup>";
            return s;
        }
    };

    static QString spaces(const QString &html) {
        QString s = html;
        static const QRegularExpression marks("[\\x{FDD0}-\\x{FDEF}]+"); // where the parts of an equation begin and end
        s.replace(marks, " ");
        s.replace("\r\n", "\n").replace('\r', '\n').replace(QChar(0x0B), "<br>").replace('\n', "<br>").replace('\t', "&nbsp;&nbsp;&nbsp;&nbsp;");
        static const QRegularExpression many(" (?= )|^ |(?<=<br>) | $");
        return s.replace(many, "&nbsp;");
    }

    /// The runs of a paragraph as our HTML. `size` is given the size of its letters.
    QString runs(const Props &p, int *size) {
        QString words = rawWords(p);
        while (words.endsWith('\r') || words.endsWith('\n') || words.endsWith(QChar(0x0B))) words.chop(1); // OneNote shows no line for it
        Look usual;
        for (const Id &id : p.ids(ParagraphStyle))
            if (const Object *s = m->at(id)) usual.take(s->props);
        const QByteArray cuts = p.data(RunEnds);
        const QList<Id> formats = p.ids(RunFormats);
        QString html, url;
        int most = 0;
        qsizetype from = 0;
        for (qsizetype i = 0; i <= cuts.size() / 4; ++i) {
            qsizetype to = words.size();
            if (i < cuts.size() / 4) {
                quint32 v = 0;
                for (int k = 3; k >= 0; --k) v = v << 8 | quint8(cuts[i * 4 + k]);
                to = std::clamp<qsizetype>(qsizetype(v), from, words.size());
            }
            const QString part = words.mid(from, to - from);
            from = to;
            Look look = usual;
            const Object *f = i < formats.size() ? m->at(formats[i]) : nullptr;
            if (f) look.take(f->props);
            most = std::max(most, look.size);
            if (part.isEmpty()) continue;
            if (part.startsWith(QChar(0xFDDF)) || (f && f->props.on(Hidden))) {
                static const QRegularExpression link("HYPERLINK \"([^\"]*)\"");
                if (const auto found = link.match(part); found.hasMatch()) url = found.captured(1);
                continue;
            }
            // how the parts of an equation belong together is not written down anywhere we know of
            if (f && f->props.on(IsMath) && !part.trimmed().isEmpty()) lost("the layout of an equation (its letters are on the page, one after another)");
            const bool isLink = f && f->props.on(IsLink);
            QString one = look.dress(spaces(esc(part)), isLink && !url.isEmpty());
            if (isLink && f->props.has(LinkUrl) && url.isEmpty()) url = f->props.text(LinkUrl);
            if (isLink && url.startsWith("http", Qt::CaseInsensitive)) one = "<a href=\"" + esc(url) + "\">" + one + "</a>";
            if (!isLink) url.clear();
            html += one;
        }
        if (html.isEmpty()) { // an empty line is as high as what would be written on it
            if (const Object *f = formats.isEmpty() ? nullptr : m->at(formats.first()); f && words.isEmpty()) usual.take(f->props);
            html = usual.dress("<br>", false);
        }
        *size = most ? most : usual.size;
        return html;
    }

    static bool latinOnly(const QString &s) {
        bool letters = false;
        for (const QChar c : s) {
            if (c.direction() == QChar::DirR || c.direction() == QChar::DirAL) return false;
            letters |= c.direction() == QChar::DirL;
        }
        return letters;
    }

    static QString directionOf(const Props &element, const Props &text) {
        if (text.has(ReadsRtl)) return text.on(ReadsRtl) ? "rtl" : "ltr";
        if (element.has(ElementRtl)) return element.on(ElementRtl) ? "rtl" : "ltr";
        return "ltr";
    }

    // ------------------------------------------------ outlines

    void elements(const QList<Id> &ids, int level, bool rtl, QList<Line> &out, QHash<int, int> &sizes) {
        if (m_depth > 60) return;
        ++m_depth;
        for (const Id &id : ids) {
            const Object *e = m->at(id);
            if (!e) continue;
            if (e->kind == GroupNode) { elements(e->props.ids(Children), level + 1, rtl, out, sizes); continue; }
            if (e->kind != ElementNode) continue;
            QString list, mark;
            for (const Id &n : e->props.ids(ListNodes))
                if (const Object *number = m->at(n)) numbering(number->props, level, &list, &mark);
            if (e->props.ids(ListNodes).isEmpty()) {
                m_plainList[level] = false; // the count goes on after an empty line, but as a list of its own
                for (const Id &c : e->props.ids(Content))
                    if (const Object *o = m->at(c); o && (o->kind != TextNode || !rawWords(o->props).trimmed().isEmpty())) m_numbers.remove(level);
            }
            bool first = true;
            for (const Id &c : e->props.ids(Content)) {
                const Object *o = m->at(c);
                if (!o) continue;
                Line l;
                l.level = level;
                l.object = o;
                l.dir = e->props.has(ElementRtl) ? (e->props.on(ElementRtl) ? "rtl" : "ltr") : rtl ? "rtl" : "ltr";
                if (o->kind == TextNode) {
                    int size = 15;
                    l.dir = o->props.has(ReadsRtl) || e->props.has(ElementRtl) ? directionOf(e->props, o->props) : l.dir;
                    const quint32 align = o->props.num(ParagraphAlign, 0);
                    l.align = align == 1 ? "center" : align == 2 ? "right" : QString();
                    // Latin alone reads from the left even in a right-to-left line: f() and not ()f
                    if (l.dir == "rtl" && latinOnly(plainWords(o->props))) {
                        l.dir = "ltr";
                        if (l.align.isEmpty()) l.align = "right";
                    }
                    l.html = tags(o->props) + (first ? mark : QString()) + runs(o->props, &size);
                    l.list = first ? list : QString();
                    sizes[size] += 1 + int(rawWords(o->props).size());
                    out << l;
                } else if (o->kind == ImageNode) {
                    if (const QJsonObject i = image(*o); !i.isEmpty()) {
                        m_inText << i;
                        l.align = sideOf(*o);
                        l.html = (first ? mark : QString()) + rich::pictureHtml(i.value("id").toString(), i.value("w").toDouble(), i.value("h").toDouble());
                        l.list = first ? list : QString();
                        out << l;
                    }
                } else if (o->kind == InkNode) {
                    const qsizetype from = m_strokes.size();
                    const QRectF box = ink(*o, 0, 0);
                    if (m_strokes.size() > from) {
                        m_inkInText << Block::Drawing{newId(), from, m_strokes.size(), box.topLeft()};
                        l.html = (first ? mark : QString()) + rich::pictureHtml(m_inkInText.last().room, std::max(1.0, box.width()), std::max(1.0, box.height()));
                        l.list = first ? list : QString();
                        out << l;
                    }
                }
                else if (o->kind == TableNode) { l.what = Line::Table; l.html = table(*o, level, sizes); out << l; }
                else if (o->kind == FileNode) {
                    const QString name = o->props.text(FileName);
                    lost("the attached file \"" + name + "\" (its name is on the page)");
                    l.html = esc(name);
                    out << l;
                }
                first = false;
            }
            elements(e->props.ids(Children), level + 1, l_rtl(e->props, rtl), out, sizes);
        }
        --m_depth;
    }
    static bool l_rtl(const Props &p, bool other) { return p.has(ElementRtl) ? p.on(ElementRtl) : other; }

    QHash<int, int> m_numbers; // the count at each level

    /// A list as we know it, or the mark written out where ours would not look the same.
    void numbering(const Props &p, int level, QString *list, QString *mark) {
        const QString f = p.text(NumberFormat).mid(1); // its length comes first
        const qsizetype at = f.indexOf(QChar(0xFFFD));
        if (at < 0) { *list = "ul"; m_numbers.remove(level); return; }
        const int kind = at + 1 < f.size() ? f[at + 1].unicode() : 0;
        const int restart = int(p.num(ListRestart));
        if (const QString was = m_formats.value(level); was != f) { m_formats[level] = f; if (!was.isEmpty()) m_numbers.remove(level); } // another list
        int &n = m_numbers[level];
        n = restart > 0 ? restart : n + 1;
        for (auto it = m_numbers.begin(); it != m_numbers.end();) it = it.key() > level ? m_numbers.erase(it) : std::next(it);
        const bool usual = f.left(at).isEmpty() && f.mid(at + 2).remove(QChar(0)) == "."; // as ours are written
        if (kind == 0 && usual && (n == 1 || m_plainList.value(level))) {
            m_plainList[level] = true;
            *list = "ol";
            return;
        }
        m_plainList[level] = false;
        QString s = QString::number(n);
        if (kind == 3 || kind == 4) {
            s.clear();
            for (int k = n; k > 0; k = (k - 1) / 26) s.prepend(QChar('A' + (k - 1) % 26));
            if (kind == 4) s = s.toLower();
        } else if (kind == 1 || kind == 2) {
            static const QList<QPair<int, const char *>> roman{{1000, "M"}, {900, "CM"}, {500, "D"}, {400, "CD"}, {100, "C"}, {90, "XC"}, {50, "L"},
                                                               {40, "XL"}, {10, "X"}, {9, "IX"}, {5, "V"}, {4, "IV"}, {1, "I"}};
            s.clear();
            int k = std::min(n, 3999);
            for (const auto &r : roman) for (; k >= r.first; k -= r.first) s += QLatin1String(r.second);
            if (kind == 2) s = s.toLower();
        }
        *mark = esc(f.left(at) + s + f.mid(at + 2)) + "&nbsp; ";
    }
    QHash<int, bool> m_plainList;
    QHash<int, QString> m_formats;

    /// The to-do box in front of a line.
    QString tags(const Props &p) {
        const Value *states = p.get(TagStates);
        if (!states) return {};
        for (const Props &s : states->sets) {
            const Object *d = nullptr;
            for (const Id &id : s.ids(TagDefinition)) d = m->at(id);
            const quint32 shape = d ? d->props.num(TagShape) : 0;
            if ((shape >= 1 && shape <= 12) || (shape >= 28 && shape <= 99))
                return QString("<span class=\"todo\" contenteditable=\"false\" data-on=\"%1\"></span> ").arg(s.num(TagStatus) & 1);
        }
        return {};
    }

    QString cellHtml(const Object &cell, bool rtl, QHash<int, int> &sizes) {
        QList<Line> in;
        elements(cell.props.ids(Children), 0, rtl, in, sizes);
        QString html;
        QList<Line> words;
        for (const Line &l : std::as_const(in)) {
            if (l.what == Line::Text) words << l;
            else lost("a table inside a table");
        }
        return lines(words);
    }

    QString table(const Object &t, int level, QHash<int, int> &sizes) {
        const Props &p = t.props;
        const bool rtl = p.on(ElementRtl); // its own word for it: a table on a right-to-left line may still begin at the left
        QList<double> w;
        const QByteArray d = p.data(ColumnWidths);
        for (qsizetype i = 1; i + 4 <= d.size(); i += 4) {
            w << std::clamp(realAt(d, i) * kUnit, 4.0, 5000.0);
        }
        double sum = 0;
        for (double x : std::as_const(w)) sum += x;
        QString html = "<table";
        if (rtl) html += " dir=\"rtl\"";
        QStringList kind;
        if (p.has(BordersShown) && !p.on(BordersShown)) kind << "nb";
        if (sum > 0) {
            kind << QString("t%1").arg(int(std::round(sum + w.size() * kCellRoom)));
            const QString side = sideOf(t);
            if (side == "center") kind << "mc";
            else if (side == "right") kind << "mr";
            else if (level > 0) kind << QString("i%1").arg(int(level * kIndent));
        }
        if (!kind.isEmpty()) html += " data-id=\"x-" + kind.join('-') + '"';
        html += "><tbody>";
        for (const Id &r : p.ids(Children)) {
            const Object *row = m->at(r);
            if (!row || row->kind != RowNode) continue;
            html += "<tr>";
            int column = 0;
            for (const Id &c : row->props.ids(Children)) {
                const Object *cell = m->at(c);
                if (!cell || cell->kind != CellNode) continue;
                QStringList css;
                if (const QString back = colorOf(cell->props, CellColor); !back.isEmpty()) css << "background-color:" + back;
                if (sum > 0 && column < w.size()) css << QString("width:%1%").arg(std::max(1.0, std::round(w[column] * 100 / sum)));
                html += "<td" + (css.isEmpty() ? QString() : " style=\"" + css.join(';') + '"') + '>' + cellHtml(*cell, rtl, sizes) + "</td>";
                ++column;
            }
            html += "</tr>";
        }
        return html + "</tbody></table>";
    }

    /// Lines of text as our HTML: lists where they are lists, and room in front of what stands further in.
    static QString lines(const QList<Line> &all) {
        static const QString kStep("<span style=\"font-size:15px;font-family:'Calibri'\">%1</span>"); // eleven of these are one level
        QString out;
        QList<QPair<int, QString>> open;
        auto close = [&](int level) { while (!open.isEmpty() && open.last().first > level) out += "</" + open.takeLast().second + '>'; };
        for (qsizetype i = 0; i < all.size(); ++i) {
            const Line &l = all[i];
            // Qt gives an empty line next to a table no room; one with a space in it is a line
            const bool beside = (i > 0 && all[i - 1].what == Line::Table) || (i + 1 < all.size() && all[i + 1].what == Line::Table);
            const QString attrs = " dir=\"" + l.dir + '"' + (l.align.isEmpty() ? QString() : " style=\"text-align:" + l.align + '"');
            if (l.what == Line::Table) {
                close(-1);
                out += l.html;
                continue;
            }
            if (l.list.isEmpty()) {
                close(-1);
                out += "<div" + attrs + '>' + (l.level ? kStep.arg(QString("&nbsp;").repeated(std::min(l.level, 12) * 11)) : QString()) + (beside ? QString(l.html).replace("><br></", ">&nbsp;</") : l.html) + "</div>";
                continue;
            }
            close(l.level);
            if (!open.isEmpty() && open.last().first == l.level && open.last().second != l.list) close(l.level - 1);
            if (open.isEmpty() || open.last().first < l.level) {
                out += '<' + l.list + " dir=\"" + l.dir + "\">";
                open << qMakePair(l.level, l.list);
            }
            out += "<li" + attrs + '>' + l.html + "</li>";
        }
        close(-1);
        return out;
    }

    /// One outline is one box, whatever stands in it.
    void outline(const Object &o, double x, double y) {
        QList<Line> all;
        QHash<int, int> sizes;
        m_numbers.clear();
        m_plainList.clear();
        m_formats.clear();
        m_inText.clear();
        m_inkInText.clear();
        elements(o.props.ids(Children), 0, false, all, sizes);
        bool any = !m_inText.isEmpty() || !m_inkInText.isEmpty();
        for (const Line &l : std::as_const(all)) any |= l.what == Line::Table || !rawWords(l.object->props).trimmed().isEmpty() || l.object->kind == FileNode;
        if (!any) return; // clicked on and left empty
        int size = 15, votes = 0;
        for (auto it = sizes.begin(); it != sizes.end(); ++it) if (it.value() > votes) { votes = it.value(); size = it.key(); }
        const double width = std::max(60.0, o.props.real(MaxWidth, 13) * kUnit);
        Block b{leftOf(o, x, width), y, width, 0, lines(all), size};
        b.pictures = m_inText;
        b.drawings = m_inkInText;
        measure(b);
        m_blocks << b;
    }

    /// Written as the text box will write it, with its height; what is in it is put where the words leave room.
    void measure(Block &b) {
        rich::Style st;
        st.ink = Qt::black;
        st.accent = Qt::darkBlue;
        st.mute = Qt::gray;
        st.size = b.size;
        st.lineHeight = 0;
        QTextDocument doc;
        doc.setProperty("sized", true);
        rich::load(&doc, b.html, st);
        doc.setTextWidth(b.w);
        b.h = doc.size().height();
        QHash<QString, QRectF> at;
        if (!b.pictures.isEmpty() || !b.drawings.isEmpty())
            for (const rich::TextPicture &p : rich::pictures(&doc)) at.insert(p.id, p.rect.translated(b.x, b.y));
        for (QJsonObject &o : b.pictures) {
            const QRectF r = at.value(o.value("id").toString());
            o.insert("x", r.x());
            o.insert("y", r.y());
            o.insert("in", b.id);
            m_images << o;
        }
        for (const Block::Drawing &d : std::as_const(b.drawings)) {
            const QPointF by = at.value(d.room).topLeft() - d.corner;
            for (qsizetype i = d.from; i < d.to; ++i) m_strokes[i].translate(by.x(), by.y());
        }
        b.html = rich::save(&doc);
    }

    // ------------------------------------------------ together

    void finish() {
        for (Block &b : m_blocks) if (b.h <= 0) measure(b);
        // nothing of ours lies left of the page or above it: all of it moves together
        double left = 0, top = 0;
        for (const Stroke &s : std::as_const(m_strokes)) { left = std::min(left, s.box.left()); top = std::min(top, s.box.top()); }
        for (const QJsonObject &o : std::as_const(m_images)) { left = std::min(left, o.value("x").toDouble()); top = std::min(top, o.value("y").toDouble()); }
        for (const Block &b : std::as_const(m_blocks)) { left = std::min(left, b.x); top = std::min(top, b.y); }
        const double dx = left < 0 ? std::ceil(-left) + 8 : 0, dy = top < 0 ? std::ceil(-top) + 8 : 0;
        for (Stroke &s : m_strokes) {
            if (dx || dy) s.translate(dx, dy);
            m_page.strokes << s.toJson();
        }
        auto near = [](double v) { return std::round(v * 10) / 10; };
        for (QJsonObject o : std::as_const(m_images)) {
            o.insert("x", near(o.value("x").toDouble() + dx));
            o.insert("y", near(o.value("y").toDouble() + dy));
            m_page.images << o;
        }
        for (const Block &b : std::as_const(m_blocks))
            m_page.blocks << QJsonObject{{"id", b.id}, {"x", near(b.x + dx)}, {"y", near(b.y + dy)}, {"w", std::ceil(b.w)}, {"html", b.html}, {"fs", b.size}, {"lh", 0}};
    }
};

} // namespace

QList<Page> read(const QByteArray &file, QString *error) {
    Store store;
    if (!open(file, &store, error)) return {};
    Converter make(store);
    // the section names its pages in order; those it does not name come after
    QList<Id> order;
    if (const auto root = store.spaces.constFind(store.root); root != store.spaces.constEnd())
        if (const Object *section = root->root(1))
            for (const Id &s : section->props.ids(Children))
                if (const Object *series = root->at(s)) order << series->props.ids(SpacesOfSeries);
    if (order.isEmpty()) order = store.order;
    QList<Page> pages;
    QSet<Id> done;
    for (const Id &id : std::as_const(order)) {
        const auto space = store.spaces.constFind(id);
        if (space == store.spaces.constEnd() || done.contains(id)) continue;
        done.insert(id);
        const Object *manifest = space->root(1);
        if (!manifest) continue;
        for (const Id &c : manifest->props.ids(Content))
            if (const Object *node = space->at(c); node && node->kind == PageNode) pages << make.page(*space, *node);
    }
    if (pages.isEmpty() && error) *error = "There are no pages in this file";
    return pages;
}

} // namespace sn::one
