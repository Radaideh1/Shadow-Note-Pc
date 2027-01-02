#include "richtext.h"
#include "code.h"
#include "core/library.h"
#include "formulas.h"
#include "tables.h"
#include "textpics.h"
#include <QAbstractTextDocumentLayout>
#include <QFontDatabase>
#include <QRegularExpression>
#include <QSet>
#include <QTextBlock>
#include <QTextDocumentFragment>
#include <QTextList>
#include <QTextTable>
#include <QPainter>
#include <memory>
#include <numeric>
#include <vector>

namespace sn::rich {

// ---------------------------------------------------------------- a small tolerant HTML reader

struct Node {
    QString tag, text; // tag empty: a text node
    QHash<QString, QString> attr;
    std::vector<std::unique_ptr<Node>> kids;
};

static QString decode(const QString &s) {
    static const QHash<QString, QString> named{{"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""},
                                               {"apos", "'"}, {"nbsp", QString(QChar(0xA0))}};
    static const QRegularExpression re("&(#x?[0-9a-fA-F]+|[a-zA-Z]+);");
    QString out;
    qsizetype last = 0;
    auto it = re.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString e = m.captured(1);
        QString r = m.captured(0);
        if (e.startsWith('#')) {
            bool ok = false;
            const uint code = e.size() > 1 && (e[1] == 'x' || e[1] == 'X') ? e.mid(2).toUInt(&ok, 16) : e.mid(1).toUInt(&ok, 10);
            if (ok && code && code <= 0x10FFFF) { const char32_t c = code; r = QString::fromUcs4(&c, 1); }
        } else if (named.contains(e)) {
            r = named.value(e);
        }
        out += s.mid(last, m.capturedStart() - last) + r;
        last = m.capturedEnd();
    }
    return out + s.mid(last);
}

static std::unique_ptr<Node> parse(const QString &html) {
    static const QSet<QString> voids{"br", "hr", "img", "meta", "link", "input"};
    static const QSet<QString> dropped{"script", "style", "head", "title", "iframe", "object", "svg", "noscript",
                                       "template", "video", "audio", "canvas", "select", "textarea", "button"};
    static const QRegularExpression tagRe(
        R"RE(<!--.*?-->|<![^>]*>|<(/?)([a-zA-Z][a-zA-Z0-9:-]*)((?:"[^"]*"|'[^']*'|[^'">])*)>)RE",
        QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression attrRe(R"RE(([^\s=/]+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+)))?)RE");
    auto root = std::make_unique<Node>();
    root->tag = "body";
    std::vector<Node *> stack{root.get()};
    qsizetype last = 0;
    QString skipping;
    auto text = [&](const QString &t) {
        if (t.isEmpty() || !skipping.isEmpty()) return;
        auto n = std::make_unique<Node>();
        n->text = decode(t);
        stack.back()->kids.push_back(std::move(n));
    };
    auto it = tagRe.globalMatch(html);
    while (it.hasNext()) {
        const auto m = it.next();
        text(html.mid(last, m.capturedStart() - last));
        last = m.capturedEnd();
        const QString tag = m.captured(2).toLower();
        if (tag.isEmpty()) continue;
        const bool closing = m.captured(1) == "/";
        if (!skipping.isEmpty()) {
            if (closing && tag == skipping) skipping.clear();
            continue;
        }
        if (closing) {
            for (size_t i = stack.size(); i-- > 1;)
                if (stack[i]->tag == tag) { stack.resize(i); break; }
            continue;
        }
        if (dropped.contains(tag)) {
            if (!m.captured(3).endsWith('/')) skipping = tag;
            continue;
        }
        auto n = std::make_unique<Node>();
        n->tag = tag;
        auto at = attrRe.globalMatch(m.captured(3));
        while (at.hasNext()) {
            const auto a = at.next();
            n->attr.insert(a.captured(1).toLower(), decode(a.captured(2) + a.captured(3) + a.captured(4)));
        }
        Node *raw = n.get();
        stack.back()->kids.push_back(std::move(n));
        if (!voids.contains(tag) && !m.captured(3).endsWith('/') && stack.size() < 200) stack.push_back(raw);
    }
    text(html.mid(last));
    return root;
}

static QHash<QString, QString> styles(const QString &css) {
    QHash<QString, QString> out;
    for (const QString &part : css.split(';', Qt::SkipEmptyParts)) {
        const int i = int(part.indexOf(':'));
        if (i > 0) out.insert(part.left(i).trimmed().toLower(), part.mid(i + 1).trimmed());
    }
    return out;
}

static QColor cssColor(const QString &v) {
    static const QRegularExpression rgb("rgba?\\(\\s*(\\d+)[ ,]+(\\d+)[ ,]+(\\d+)(?:[ ,/]+([\\d.]+))?");
    const auto m = rgb.match(v);
    if (m.hasMatch()) {
        QColor c(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt());
        if (!m.captured(4).isEmpty()) c.setAlphaF(float(m.captured(4).toDouble()));
        return c;
    }
    return QColor::fromString(v);
}

static bool has(const Node &n, const char *cls) { return n.attr.value("class").split(' ').contains(QLatin1String(cls)); }

static QString textOf(const Node &n) {
    QString s = n.text;
    for (const auto &k : n.kids) s += k->tag == "br" ? QString("\n") : textOf(*k);
    return s;
}

static const Node *findTag(const Node &n, const QString &tag) {
    if (n.tag == tag) return &n;
    for (const auto &k : n.kids)
        if (const Node *f = findTag(*k, tag)) return f;
    return nullptr;
}

/// MathML, as browsers and Word give it, in LaTeX.
static QString mathTex(const Node &n) {
    const QString &t = n.tag;
    if (t == "annotation" || t == "annotation-xml") return {};
    if (t.isEmpty()) return n.text.simplified();
    std::vector<const Node *> kids;
    for (const auto &k : n.kids)
        if (!k->tag.isEmpty() || !k->text.trimmed().isEmpty()) kids.push_back(k.get());
    auto kid = [&](size_t i) { return i < kids.size() ? '{' + mathTex(*kids[i]) + '}' : QString("{}"); };
    QString all;
    for (const Node *k : kids) all += mathTex(*k) + (t == "mtr" && k != kids.back() ? " & " : t == "mtable" && k != kids.back() ? " \\\\ " : "");
    if (t == "mfrac") return "\\frac" + kid(0) + kid(1);
    if (t == "msup") return kid(0) + '^' + kid(1);
    if (t == "msub") return kid(0) + '_' + kid(1);
    if (t == "msubsup" || t == "munderover") return kid(0).mid(1).chopped(1) + '_' + kid(1) + '^' + kid(2);
    if (t == "msqrt") return "\\sqrt{" + all + '}';
    if (t == "mroot") return "\\sqrt[" + kid(1).mid(1).chopped(1) + ']' + kid(0);
    if (t == "munder") return kid(0).mid(1).chopped(1) + '_' + kid(1);
    if (t == "mover") {
        const QString over = kids.size() > 1 ? mathTex(*kids[1]).trimmed() : QString();
        const QString mark = over == "^" || over == QChar(0x2C6) ? "hat" : over == QChar(0xAF) || over == QChar(0x2015) || over == QChar(0x203E) ? "overline"
                             : over == QChar(0x2192) || over == QChar(0x20D7) ? "vec" : over == QChar(0x2D9) || over == "." ? "dot" : over == "~" ? "tilde" : "";
        return mark.isEmpty() ? "\\overset" + kid(1) + kid(0) : '\\' + mark + kid(0);
    }
    if (t == "mtable") return "\\begin{matrix}" + all + "\\end{matrix}";
    if (t == "mtext" || t == "ms") return "\\text{" + textOf(n) + '}';
    if (t == "mspace") return "\\,";
    if (t == "mfenced") return "\\left" + n.attr.value("open", "(") + all + "\\right" + n.attr.value("close", ")");
    if (t == "mi" && all.size() > 1) {
        static const QSet<QString> known{"sin", "cos", "tan", "cot", "sec", "csc", "ln", "log", "exp", "lim", "max", "min", "det"};
        return known.contains(all) ? '\\' + all + ' ' : "\\mathrm{" + all + '}';
    }
    if (t == "mo" && all == QString(QChar(0x2061))) return {};
    return all;
}

/// The LaTeX of a formula drawn on a web page (KaTeX, MathJax, Gemini, plain MathML); empty when `n` is not one.
static QString formulaIn(const Node &n, bool *ownLine) {
    for (const char *a : {"data-math", "data-latex", "data-tex"})
        if (const QString tex = n.attr.value(QLatin1String(a)); !tex.isEmpty()) {
            *ownLine = n.attr.value("class").contains("block") || n.attr.value("class").contains("display");
            return tex;
        }
    if (n.tag != "math") return {};
    *ownLine = n.attr.value("display") == "block";
    if (const Node *a = findTag(n, "annotation"); a && a->attr.value("encoding").contains("tex", Qt::CaseInsensitive)) return textOf(*a).trimmed();
    if (const QString alt = n.attr.value("alttext"); !alt.isEmpty()) return alt;
    return mathTex(n).trimmed();
}

bool mostlyArabic(const QString &text) {
    int ar = 0, latin = 0;
    for (QChar c : text) {
        if (!c.isLetter()) continue;
        if (c.script() == QChar::Script_Arabic) ++ar;
        else ++latin;
    }
    return ar > latin;
}

// ---------------------------------------------------------------- formulas in the text

static QTextCharFormat formulaFormat(QTextCharFormat cf, const QString &tex, bool ownLine, const Style &st) {
    cf.setObjectType(MathObject);
    cf.setProperty(TexProp, tex.simplified());
    cf.setProperty(TexLineProp, ownLine);
    cf.setProperty(TexInkProp, st.ink);
    cf.setVerticalAlignment(QTextCharFormat::AlignMiddle);
    if (!cf.hasProperty(QTextFormat::FontPixelSize)) cf.setProperty(QTextFormat::FontPixelSize, st.size);
    return cf;
}

// ---------------------------------------------------------------- HTML -> document

static double headingScale(const QString &tag) {
    if (tag == "h1") return 1.7;
    if (tag == "h2") return 1.32;
    if (tag == "h3") return 1.1;
    if (tag == "pre") return 0.8;
    return 1.0;
}

static QString monoFamily() {
    return QFontDatabase::hasFamily("JetBrains Mono") ? "JetBrains Mono" : "Consolas";
}

void setLineHeight(QTextBlockFormat &bf, double least) {
    // Lines as high as their letters ask (a box from OneNote): Qt rounds each one up to whole pixels, and on a long
    // page those add up. This is what is left of 30 for 18 point Calibri, 29.3 high.
    if (least > 0) bf.setLineHeight(least, QTextBlockFormat::MinimumHeight);
    else bf.setLineHeight(97.7, QTextBlockFormat::ProportionalHeight);
}

static void styleBlock(QTextBlockFormat &bf, const QString &tag, const Style &st) {
    bf.setProperty(TagProp, tag);
    const double lh = tag == "h1" ? st.lineHeight * 2 : st.lineHeight;
    setLineHeight(bf, lh);
    const bool code = tag == "pre"; // it stands on a card, which is drawn by code.cpp
    bf.setLeftMargin(tag == "blockquote" || code ? 14 : 0);
    bf.setRightMargin(code ? 14 : 0);
    bf.setTopMargin(code ? code::kAbove : 0);
    bf.setBottomMargin(code ? code::kBelow : 0);
    bf.clearBackground();
    if (!code) bf.clearProperty(LangProp);
}

QString bareId(const QString &stored, QString *language) {
    static const QRegularExpression re("^(.*)-lg-([a-z]+)$");
    const auto m = re.match(stored);
    if (!m.hasMatch()) return stored;
    if (language) *language = code::known(m.captured(2));
    return m.captured(1);
}

QString storedId(const QTextBlockFormat &bf) {
    const QString id = bf.stringProperty(IdProp), language = bf.stringProperty(LangProp);
    return id.isEmpty() || language.isEmpty() ? id : id + "-lg-" + language;
}

static void styleForTag(QTextCharFormat &cf, const QString &tag, const Style &st) {
    cf.setProperty(QTextFormat::FontPixelSize, int(std::round(st.size * headingScale(tag))));
    if (tag == "h1" || tag == "h2" || tag == "h3") cf.setFontWeight(QFont::DemiBold);
    if (tag == "h3" || tag == "blockquote") {
        cf.setForeground(tag == "h3" ? st.accent : st.mute);
        cf.setProperty(AutoInkProp, true);
    }
    if (tag == "pre") cf.setFontFamilies({monoFamily()});
}

static QTextCharFormat pictureFormat(const QTextCharFormat &around, const QString &id, double w, double h) {
    QTextCharFormat pf = typing(around);
    pf.setObjectType(PictureObject);
    pf.setProperty(PictureProp, id);
    pf.setProperty(PictureWidthProp, w);
    pf.setProperty(PictureHeightProp, h);
    return pf;
}

/// The room of a picture is exact: a line with one in it is not drawn together.
static void wholeLine(QTextCursor c, const Style &st) {
    if (st.lineHeight > 0) return;
    QTextBlockFormat whole;
    whole.setLineHeight(100, QTextBlockFormat::ProportionalHeight);
    c.mergeBlockFormat(whole);
}

static Qt::Alignment alignmentOf(const QString &align) {
    return align == "center" ? Qt::AlignHCenter : align == "right" ? Qt::AlignRight | Qt::AlignAbsolute
         : align == "left" ? Qt::AlignLeft | Qt::AlignAbsolute : Qt::Alignment(Qt::AlignLeft);
}

/// left | center | right, from the attributes of a tag.
static QString alignIn(const Node &n) {
    QString a = styles(n.attr.value("style")).value("text-align").toLower();
    if (a.isEmpty()) a = n.attr.value("align").toLower();
    for (const QString &part : n.attr.value("data-id").split('-'))
        if (n.attr.value("data-id").startsWith("x-") && part.size() == 2 && part[0] == 'a')
            a = part[1] == 'c' ? "center" : part[1] == 'r' ? "right" : "left";
    return a == "center" || a == "right" || a == "left" ? a : QString();
}

struct Builder {
    QTextCursor c;
    Style st;
    bool fresh = true; // the current block is still empty and unused
    bool pasting = false; // from another program, not from a note
    bool split = false; // what comes next starts a line of its own (after a formula that has one)
    QString lastDir = "auto";
    QTextList *wordList = nullptr; // the list made of Word's numbered paragraphs
    bool oneLine = false; // the last block was a line of code

    static const Node *findClass(const Node &n, const char *cls) {
        if (has(n, cls)) return &n;
        for (const auto &k : n.kids) if (const Node *f = findClass(*k, cls)) return f;
        return nullptr;
    }
    /// From "language-python" on the code, or the name written in the bar above it.
    static QString languageIn(const Node &pre, const Node *code) {
        static const QRegularExpression cls("\\b(?:language|lang|highlight-source|brush:)-?\\s*([\\w+#-]+)");
        for (const Node *n : {code, &pre}) {
            if (!n) continue;
            if (const QString l = code::known(cls.match(n->attr.value("class")).captured(1)); !l.isEmpty()) return l;
        }
        if (code)
            for (const auto &k : pre.kids) {
                if (k.get() == code) break;
                static const QRegularExpression buttons("\\s*(Copy code|Copy|Edit|Run).*$", QRegularExpression::DotMatchesEverythingOption);
                if (const QString l = code::known(textOf(*k).trimmed().remove(buttons)); !l.isEmpty()) return l;
            }
        return {};
    }

    void startBlock(const QString &tag, const Node *n, const QString &dir, QTextCharFormat cf) {
        QTextBlockFormat bf;
        styleBlock(bf, tag, st);
        const QString d = n && n->attr.contains("dir") ? n->attr.value("dir").toLower() : dir;
        split = false;
        lastDir = dir;
        bf.setProperty(DirProp, d);
        if (const QString a = n ? alignIn(*n) : QString(); !a.isEmpty() && !(pasting && a == "left")) {
            bf.setProperty(AlignProp, a);
            bf.setAlignment(alignmentOf(a));
        }
        bf.setLayoutDirection(d == "rtl" ? Qt::RightToLeft : d == "ltr" ? Qt::LeftToRight : Qt::LayoutDirectionAuto);
        if (n && n->attr.contains("data-id") && n->tag != "td" && n->tag != "th") {
            QString language;
            const QString id = tag == "pre" ? bareId(n->attr.value("data-id"), &language) : n->attr.value("data-id");
            if (!id.isEmpty()) bf.setProperty(IdProp, id);
            if (!language.isEmpty()) bf.setProperty(LangProp, language);
        }
        styleForTag(cf, tag, st);
        if (fresh) {
            c.setBlockFormat(bf);
            setLineFormat(c, cf);
            c.setCharFormat(cf);
        } else {
            c.insertBlock(bf, cf);
        }
        fresh = false;
    }

    static bool isBlockTag(const QString &t) {
        static const QSet<QString> b{"div", "p", "ul", "ol", "li", "h1", "h2", "h3", "h4", "h5", "h6",
                                     "pre", "blockquote", "table", "hr"};
        return b.contains(t);
    }

    void insert(QString text, const QTextCharFormat &cf) {
        if (split) {
            text = text.trimmed();
            if (text.isEmpty()) return;
            startBlock("div", nullptr, lastDir, cf);
        }
        fresh = false;
        c.insertText(text, cf);
    }

    void formula(const QString &tex, bool ownLine, const QTextCharFormat &cf, const QString &dir, const QString &tag) {
        if (tex.trimmed().isEmpty()) return;
        const bool apart = ownLine && pasting && tag != "li"; // in a list it stays with its item, and what is stored stays as it was
        if ((apart && !c.block().text().trimmed().isEmpty()) || split) startBlock("div", nullptr, dir, cf);
        fresh = false;
        c.insertText(QString(QChar::ObjectReplacementCharacter), formulaFormat(cf, tex, ownLine, st));
        if (apart) { split = true; lastDir = dir; }
    }

    /// Words, with the formulas written among them.
    void words(const QString &t, const QTextCharFormat &cf, const QString &dir, const QString &tag) {
        static const QRegularExpression math(R"RE((\\{1,2})(?:\((.+?)\1\)|\[(.+?)\1\]))RE");
        qsizetype last = 0;
        if (tag != "pre" && !cf.boolProperty(CodeProp) && t.contains('\\')) {
            auto it = math.globalMatch(t);
            while (it.hasNext()) {
                const auto m = it.next();
                if (m.capturedStart() > last) insert(t.mid(last, m.capturedStart() - last), cf);
                formula(m.captured(2) + m.captured(3), !m.captured(3).isEmpty(), cf, dir, tag);
                last = m.capturedEnd();
            }
        }
        if (last < t.size()) insert(last ? t.mid(last) : t, cf);
    }

    void children(const Node &n, const QTextCharFormat &cf, const QString &dir, const QString &tag, int depth) {
        bool afterBlock = false;
        for (size_t i = 0; i < n.kids.size(); ++i) {
            const Node &k = *n.kids[i];
            const bool block = !k.tag.isEmpty() && isBlockTag(k.tag);
            if (!block && afterBlock) {
                if (k.tag.isEmpty() && k.text.trimmed().isEmpty()) continue;
                startBlock("div", nullptr, dir, cf);
            }
            node(k, cf, dir, tag, depth, i + 1 == n.kids.size());
            if (k.tag == "span" && k.attr.value("class").contains("todo")) { // a space between the box and its words
                const Node *next = i + 1 < n.kids.size() ? n.kids[i + 1].get() : nullptr;
                if (!next || !next->tag.isEmpty() || next->text.isEmpty() || !next->text[0].isSpace()) insert(" ", cf);
            }
            afterBlock = block;
        }
    }

    void node(const Node &n, QTextCharFormat cf, QString dir, const QString &tag, int depth, bool isLast) {
        if (n.tag.isEmpty()) {
            QString t = n.text;
            if (tag != "pre") {
                static const QRegularExpression ws("[ \\t\\r\\n]+");
                t.replace(ws, " ");
                if (c.atBlockStart() && t == " ") return;
            } else {
                t.replace("\r", "").replace('\n', QChar::LineSeparator);
            }
            if (!t.isEmpty()) words(t, cf, dir, tag);
            return;
        }
        const QString &t = n.tag;
        if (has(n, "katex-html") || t == "annotation") return; // the drawn copy of a formula
        if (bool own = false; t == "math" || (pasting && !n.attr.isEmpty())) {
            if (const QString tex = formulaIn(n, &own); !tex.isEmpty() || t == "math") { formula(tex, own, cf, dir, tag); return; }
        }
        if (t == "img") { // of a pasted page nothing is known but an address
            const QString id = n.attr.value("data-id");
            const double w = n.attr.value("width").toDouble(), h = n.attr.value("height").toDouble();
            if ((pasting && !c.document()->property("given").toStringList().contains(id.mid(2))) || !id.startsWith("x-") || id.size() < 3 || !(w > 0 && w < 1e5) || !(h > 0 && h < 1e5)) return;
            insert(QString(QChar::ObjectReplacementCharacter), pictureFormat(cf, id.mid(2), w, h));
            wholeLine(c, st);
            return;
        }
        if (t == "br") {
            if (split) return;
            if (!isLast) insert(QString(QChar::LineSeparator), cf);
            else fresh = false;
            if (isLast && st.lineHeight <= 0 && c.block().text().isEmpty()) setLineFormat(c, cf); // an empty line is as high as its letters would be
            return;
        }
        if (n.attr.contains("style")) {
            const auto s = styles(n.attr.value("style"));
            if (pasting && (s.value("mso-list") == "Ignore" || s.value("display") == "none")) return;
            if (pasting && s.contains("direction") && !n.attr.contains("dir")) dir = s.value("direction").toLower() == "rtl" ? "rtl" : "ltr";
            if (const QColor col = cssColor(s.value("color")); col.isValid()) { cf.setForeground(col); cf.clearProperty(AutoInkProp); }
            if (const QColor col = cssColor(s.value("background-color")); col.isValid() && col.alpha() && t != "td" && t != "th") cf.setBackground(col);
            if (s.contains("font-size")) {
                const QString v = s.value("font-size");
                const double px = v.endsWith("px") ? v.chopped(2).toDouble() : v.endsWith("pt") ? v.chopped(2).toDouble() * 4 / 3 : 0;
                if (px > 0) cf.setProperty(QTextFormat::FontPixelSize, int(std::round(std::min(px, 200.0))));
            }
            if (s.contains("font-family")) {
                QString f = s.value("font-family").split(',').first().trimmed();
                f.remove('"').remove('\'');
                cf.setFontFamilies({f});
            }
            const QString w = s.value("font-weight");
            if (w == "bold" || w.toInt() >= 600) cf.setFontWeight(QFont::Bold);
            if (s.value("font-style") == "italic") cf.setFontItalic(true);
            const QString deco = s.value("text-decoration-line") + s.value("text-decoration");
            if (deco.contains("underline")) cf.setFontUnderline(true);
            if (deco.contains("line-through")) cf.setFontStrikeOut(true);
        }
        const bool lightB = styles(n.attr.value("style")).value("font-weight") == "normal"; // Google Docs wraps everything in one
        if ((t == "b" || t == "strong") && !lightB) cf.setFontWeight(QFont::Bold);
        else if (t == "i" || t == "em") cf.setFontItalic(true);
        else if (t == "u") cf.setFontUnderline(true);
        else if (t == "s" || t == "strike" || t == "del") cf.setFontStrikeOut(true);
        else if (t == "sub") cf.setVerticalAlignment(QTextCharFormat::AlignSubScript);
        else if (t == "sup") cf.setVerticalAlignment(QTextCharFormat::AlignSuperScript);
        else if (t == "code" && tag != "pre") {
            cf.setProperty(CodeProp, true);
            cf.setFontFamilies({monoFamily()});
        } else if (t == "mark") {
            cf.setProperty(MarkProp, true);
            if (!cf.hasProperty(QTextFormat::BackgroundBrush)) cf.setBackground(QColor("#fff3a3"));
            cf.setForeground(QColor("#1d1d1f"));
        } else if (t == "span" && n.attr.value("class").contains("todo")) {
            const int on = n.attr.value("data-on") == "1" ? 1 : 0;
            QTextCharFormat box = cf;
            box.setProperty(TodoProp, on);
            box.setForeground(on ? st.accent : st.mute);
            box.setFontFamilies({"Segoe UI Symbol"});
            insert(QString(QChar(on ? 0x2611 : 0x2610)), box);
            return;
        } else if (t == "a") {
            if (n.attr.value("class").contains("nlink")) {
                cf.setProperty(LinkPProp, n.attr.value("data-p"));
                cf.setProperty(LinkBProp, n.attr.value("data-b"));
                QColor bg = st.accent;
                bg.setAlpha(46);
                cf.setBackground(bg);
                cf.setForeground(st.accent);
            } else {
                const QString href = n.attr.value("href");
                if (href.startsWith("http://", Qt::CaseInsensitive) || href.startsWith("https://", Qt::CaseInsensitive)) {
                    cf.setAnchor(true);
                    cf.setAnchorHref(href);
                    cf.setFontUnderline(true);
                    cf.setForeground(st.accent);
                }
            }
        }

        if (t == "hr") {
            startBlock("hr", &n, dir, cf);
            QTextBlockFormat bf = c.blockFormat();
            bf.setProperty(QTextFormat::BlockTrailingHorizontalRulerWidth, QTextLength(QTextLength::PercentageLength, 100));
            c.setBlockFormat(bf);
            return;
        }
        if (t == "ul" || t == "ol") {
            if (n.attr.contains("dir")) dir = n.attr.value("dir").toLower();
            QTextList *list = nullptr;
            for (const auto &kid : n.kids) {
                if (kid->tag != "li") {
                    if (!kid->tag.isEmpty()) node(*kid, cf, dir, tag, depth + 1, false);
                    continue;
                }
                startBlock("li", kid.get(), dir, cf);
                if (!list) {
                    QTextListFormat lf;
                    lf.setStyle(t == "ol" ? QTextListFormat::ListDecimal
                                          : depth % 2 ? QTextListFormat::ListCircle : QTextListFormat::ListDisc);
                    lf.setIndent(depth + 1);
                    list = c.createList(lf);
                } else {
                    list->add(c.block());
                }
                for (const auto &inner : kid->kids) {
                    // a line wrapper inside an item stays on the item's line
                    if (inner->tag == "div" || inner->tag == "p") children(*inner, cf, dir, "li", depth + 1);
                    else node(*inner, cf, dir, "li", depth + 1, inner.get() == kid->kids.back().get());
                }
            }
            return;
        }
        if (t == "table") { table(n, cf, dir, depth); return; }
        if (pasting && t == "p" && styles(n.attr.value("style")).value("mso-list").startsWith("l")) { wordItem(n, cf, dir, depth); return; }
        wordList = nullptr;
        if (pasting && t == "pre") { // only the code, without the bar above it
            const Node *code = findTag(n, "code");
            if (!code) code = findClass(n, "cm-content");
            startBlock("pre", &n, "ltr", cf);
            if (const QString language = languageIn(n, code); !language.isEmpty()) {
                QTextBlockFormat bf = c.blockFormat();
                bf.setProperty(LangProp, language);
                c.setBlockFormat(bf);
            }
            styleForTag(cf, "pre", st);
            QString text = textOf(code ? *code : n);
            while (text.endsWith('\n')) text.chop(1);
            insert(text.remove('\r').replace('\n', QChar::LineSeparator), cf);
            return;
        }
        // code whose lines are each a <pre> of their own, as they were written here before, is one piece
        if (t == "pre" && !fresh && oneLine && !textOf(n).contains('\n') && c.atBlockEnd() && !n.attr.value("data-id").contains("-lg-")
            && c.blockFormat().stringProperty(TagProp) == "pre" && c.block().length() > 1 && !textOf(n).isEmpty()) {
            c.insertText(QString(QChar::LineSeparator), c.charFormat());
            styleForTag(cf, "pre", st);
            fresh = true;
            children(n, cf, dir, "pre", depth);
            fresh = false;
            return;
        }
        oneLine = t == "pre" && !textOf(n).contains('\n') && !n.attr.value("data-id").contains("-lg-");
        if (isBlockTag(t)) {
            QString bt = t == "h4" || t == "h5" || t == "h6" ? QStringLiteral("h3") : t;
            if (tag == "blockquote" && (t == "p" || t == "div")) bt = tag;
            startBlock(bt, &n, dir, cf);
            if (n.attr.contains("dir")) dir = n.attr.value("dir").toLower();
            styleForTag(cf, bt, st);
            fresh = true; // a block inside takes this line over
            children(n, cf, dir, bt, depth);
            fresh = false;
            return;
        }
        for (size_t i = 0; i < n.kids.size(); ++i) node(*n.kids[i], cf, dir, tag, depth, isLast && i + 1 == n.kids.size());
    }

    /// Word writes its lists as paragraphs with a mark in front.
    void wordItem(const Node &n, const QTextCharFormat &cf, const QString &dir, int depth) {
        static const QRegularExpression level("level(\\d+)");
        const QString how = styles(n.attr.value("style")).value("mso-list");
        const int deep = std::max(1, level.match(how).captured(1).toInt());
        std::function<QString(const Node &)> mark = [&](const Node &x) -> QString {
            if (styles(x.attr.value("style")).value("mso-list") == "Ignore") return textOf(x).trimmed();
            for (const auto &k : x.kids)
                if (const QString m = mark(*k); !m.isEmpty()) return m;
            return {};
        };
        static const QRegularExpression counted("^\\(?[0-9a-zA-Z]{1,4}[.)]");
        startBlock("li", &n, dir, cf);
        QTextListFormat lf;
        lf.setStyle(counted.match(mark(n)).hasMatch() ? QTextListFormat::ListDecimal : QTextListFormat::ListDisc);
        lf.setIndent(deep);
        if (wordList && wordList->format().indent() == deep && wordList->format().style() == lf.style()) wordList->add(c.block());
        else wordList = c.createList(lf);
        for (const auto &k : n.kids) node(*k, cf, dir, "li", depth + 1, k.get() == n.kids.back().get());
    }

    QTextTable *table(const Node &n, const QTextCharFormat &cf, const QString &around, int depth) {
        std::vector<const Node *> rows;
        std::function<void(const Node &)> find = [&](const Node &x) {
            for (const auto &kid : x.kids) {
                if (kid->tag == "tr") rows.push_back(kid.get());
                else if (kid->tag == "thead" || kid->tag == "tbody" || kid->tag == "tfoot") find(*kid);
            }
        };
        find(n);
        // where each cell stands, the joined ones pushing the others along
        struct Cell { const Node *n; int row, col, rows, cols; double width; };
        std::vector<Cell> cells;
        QSet<QPair<int, int>> taken;
        int cols = 0;
        const int count = std::min<int>(int(rows.size()), 2000);
        for (int r = 0; r < count; ++r) {
            int at = 0;
            for (const auto &kid : rows[size_t(r)]->kids) {
                if (kid->tag != "td" && kid->tag != "th") continue;
                while (taken.contains({r, at})) ++at;
                Cell cell{kid.get(), r, at, 1, std::clamp(kid->attr.value("colspan").toInt(), 1, 60), 0};
                cell.rows = kid->attr.value("rowspan").toInt();
                const QString w = styles(kid->attr.value("style")).value("width");
                if (w.endsWith('%') && !pasting) cell.width = w.chopped(1).toDouble();
                const QString code = kid->attr.value("data-id");
                if (code.startsWith("x-"))
                    for (const QString &part : code.split('-')) {
                        if (part.startsWith('r')) cell.rows = std::max(cell.rows, part.mid(1).toInt());
                        if (part.startsWith('w')) cell.width = part.mid(1).toDouble();
                    }
                cell.rows = std::clamp(cell.rows, 1, count - r);
                if (at + cell.cols > 60) break;
                for (int y = 0; y < cell.rows; ++y)
                    for (int x = 0; x < cell.cols; ++x) taken.insert({r + y, at + x});
                at += cell.cols;
                cols = std::max(cols, at);
                cells.push_back(cell);
            }
        }
        if (cells.empty() || cols == 0) return nullptr;
        QString d = n.attr.value("dir").toLower();
        if (pasting && d != "rtl" && d != "ltr") d = around == "rtl" || around == "ltr" ? around : mostlyArabic(textOf(n)) ? "rtl" : "ltr";
        const bool right = d == "rtl";
        // on a line of its own, after what is there already
        if (!fresh && !c.block().text().isEmpty()) c.movePosition(QTextCursor::EndOfBlock);
        split = false;
        QTextTable *t = tbl::create(c, count, cols, right, st);
        QTextTableFormat tf = t->format();
        if (const QString code = n.attr.value("data-id"); !pasting && code.startsWith("x-"))
            for (const QString &part : code.mid(2).split('-')) {
                if (part == "nb") tf.setProperty(TablePlainProp, true);
                else if (part == "mc") tf.setAlignment(Qt::AlignHCenter);
                else if (part == "mr") tf.setAlignment(Qt::AlignRight);
                else if (part.startsWith('i')) tf.setLeftMargin(std::clamp(part.mid(1).toInt(), 0, 2000));
                else if (const int w = part.startsWith('t') ? part.mid(1).toInt() : 0; w >= 10 && w <= 20000) {
                    tf.setWidth(QTextLength(QTextLength::FixedLength, w)); // a table with a width of its own is a tighter one, from OneNote
                    tf.setCellPadding(3);
                }
            }
        QList<double> widths(cols, 0.0);
        for (const Cell &k : cells)
            if (k.row == 0 && k.width > 0)
                for (int x = 0; x < k.cols; ++x) widths[right ? cols - 1 - k.col - x : k.col + x] = k.width / k.cols;
        if (!widths.contains(0.0)) {
            const double sum = std::accumulate(widths.begin(), widths.end(), 0.0);
            QList<QTextLength> lengths;
            for (double w : std::as_const(widths)) lengths << QTextLength(QTextLength::PercentageLength, w * 100 / sum);
            tf.setColumnWidthConstraints(lengths);
        }
        t->setFormat(tf);
        for (const Cell &k : cells)
            if (k.rows > 1 || k.cols > 1) t->mergeCells(k.row, right ? cols - k.col - k.cols : k.col, k.rows, k.cols);
        for (const Cell &k : cells) {
            QTextTableCell cell = t->cellAt(k.row, right ? cols - k.col - k.cols : k.col);
            QTextCharFormat look = cell.format();
            if (k.n->tag == "th") look.setProperty(HeadProp, true);
            const QString shade = styles(k.n->attr.value("style")).value("background-color");
            if (!pasting && cssColor(shade).isValid()) look.setProperty(ShadeProp, cssColor(shade));
            cell.setFormat(look);
            c = cell.firstCursorPosition();
            fresh = true;
            QTextCharFormat text = cf;
            if (k.n->tag == "th") {
                text.setFontWeight(QFont::Bold);
                text.setForeground(st.accent);
                text.setProperty(AutoInkProp, true);
            }
            const QString cd = k.n->attr.contains("dir") ? k.n->attr.value("dir").toLower() : QString("auto");
            startBlock("div", k.n, cd, text);
            fresh = true;
            children(*k.n, text, cd, "div", depth);
            split = false;
        }
        tbl::dress(t, st);
        c = t->lastCursorPosition();
        c.movePosition(QTextCursor::NextBlock);
        fresh = true;
        return t;
    }
};

static void freeSpaces(QTextDocument *doc);

static void build(QTextDocument *doc, const QString &html, const Style &st, bool pasting) {
    doc->setUndoRedoEnabled(false);
    doc->clear();
    doc->setDocumentMargin(0);
    doc->setIndentWidth(27);
    QFont f(QFontDatabase::hasFamily("IBM Plex Sans Arabic") ? "IBM Plex Sans Arabic" : "Segoe UI");
    f.setPixelSize(st.size);
    doc->setDefaultFont(f);
    QTextOption opt = doc->defaultTextOption();
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    opt.setTextDirection(Qt::LayoutDirectionAuto);
    doc->setDefaultTextOption(opt);

    Builder b{QTextCursor(doc), st, true, pasting};
    const auto root = parse(html);
    QTextCharFormat cf;
    cf.setProperty(QTextFormat::FontPixelSize, st.size);
    const bool startsWithBlock = !root->kids.empty() && !root->kids.front()->tag.isEmpty()
                                 && Builder::isBlockTag(root->kids.front()->tag);
    if (!startsWithBlock) {
        b.startBlock("div", nullptr, "auto", cf);
        b.fresh = true;
    }
    b.children(*root, cf, "auto", "div", 0);
    if (!pasting) freeSpaces(doc);
    centreFormulas(doc);
    if (!pasting) roomForCode(doc);
    join(doc);
    doc->documentLayout()->registerHandler(MathObject, Formulas::get()); // last: with a layout there, every step above would lay the text out
    doc->documentLayout()->registerHandler(PictureObject, TextPictures::get());
    doc->setUndoRedoEnabled(true);
    doc->setModified(false);
}

void load(QTextDocument *doc, const QString &html, const Style &st) { build(doc, html, st, false); }

static bool isFormula(const QTextCharFormat &cf) { return cf.objectType() == MathObject; }

void roomForCode(QTextDocument *doc) {
    const auto code = [](const QTextBlock &b) { return b.blockFormat().stringProperty(TagProp) == "pre" && !QTextCursor(b).currentTable(); };
    QTextFrameFormat f = doc->rootFrame()->frameFormat();
    const double edge = doc->documentMargin(), top = edge + (code(doc->begin()) ? code::kAbove : 0), bottom = edge + (code(doc->lastBlock()) ? code::kBelow : 0);
    if (f.topMargin() == top && f.bottomMargin() == bottom) return;
    f.setTopMargin(top);
    f.setBottomMargin(bottom);
    QTextCursor c(doc);
    c.joinPreviousEditBlock(); // part of the change that brought it there
    doc->rootFrame()->setFrameFormat(f);
    c.endEditBlock();
}

void centreFormulas(QTextDocument *doc) {
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        const QString text = b.text();
        if (!text.contains(QChar::ObjectReplacementCharacter) || b.textList()) continue;
        if (b.blockFormat().hasProperty(AlignProp)) continue;
        QTextCursor c(b);
        c.movePosition(QTextCursor::NextCharacter);
        const bool alone = text.trimmed().size() == 1 && isFormula(c.charFormat()) && c.charFormat().boolProperty(TexLineProp);
        const Qt::Alignment want = alone ? Qt::AlignHCenter : Qt::AlignLeft;
        if (alone == (b.blockFormat().alignment() == Qt::AlignHCenter) || (!alone && b.blockFormat().alignment() != Qt::AlignHCenter)) continue;
        QTextBlockFormat f;
        f.setAlignment(want);
        c.joinPreviousEditBlock();
        c.mergeBlockFormat(f);
        c.endEditBlock();
    }
}

// ---------------------------------------------------------------- joined letters

static constexpr ushort kZwj = 0x200D;

static bool arabic(QChar c) { return c.script() == QChar::Script_Arabic || c.script() == QChar::Script_Syriac; }
/// A letter or one of the marks that sit on letters.
static bool arabicLetter(QChar c) { return (arabic(c) && c.isLetter()) || (c.unicode() >= 0x064B && c.unicode() <= 0x065F); }

/// A joiner of ours: one next to Arabic, or alone at the edge of a run. Those inside emoji stay.
static bool ours(const QString &t, qsizetype i) {
    if (t[i].unicode() != kZwj) return false;
    return i == 0 || i + 1 == t.size() || arabic(t[i - 1]) || arabic(t[i + 1]) || t[i - 1].unicode() == kZwj || t[i + 1].unicode() == kZwj;
}

QString plain(const QString &text) {
    if (!text.contains(QChar(kZwj))) return text;
    QString out;
    out.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i)
        if (!ours(text, i)) out += text[i];
    return out;
}

static bool joinsForward(QChar c) {
    // alef, dal, thal, reh, zain, waw, teh marbuta and their kin never join the letter after them
    static const QString stops = QString::fromUtf8("\u0621\u0622\u0623\u0624\u0625\u0627\u0629\u062F\u0630\u0631\u0632\u0648\u0649");
    return arabicLetter(c) && (!stops.contains(c) || c.unicode() == 0x0649);
}

bool join(QTextDocument *doc) {
    struct Edit { int pos; bool insert; QTextCharFormat format; };
    QList<Edit> edits;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        // the block's real characters, with where each is and how it looks
        struct Ch { QChar c; int pos; int format; };
        QList<Ch> real;
        QList<int> joiners;
        for (auto it = b.begin(); !it.atEnd(); ++it) {
            const QTextFragment fr = it.fragment();
            const QString text = fr.text();
            for (int i = 0; i < text.size(); ++i) {
                if (text[i].unicode() == kZwj && ours(text, i)) joiners << fr.position() + i;
                else real << Ch{text[i], fr.position() + i, fr.charFormatIndex()};
            }
        }
        // where joiners belong: one at each side of a change of format inside a joined word
        QHash<int, QList<int>> have; // index of the real character they precede -> their positions
        for (int p : std::as_const(joiners)) {
            const auto at = std::lower_bound(real.begin(), real.end(), p, [](const Ch &c, int pos) { return c.pos < pos; });
            have[int(at - real.begin())] << p;
        }
        for (int i = 0; i <= real.size(); ++i) {
            const bool want = i > 0 && i < real.size() && real[i - 1].format != real[i].format
                              && joinsForward(real[i - 1].c) && arabicLetter(real[i].c) && real[i].c.unicode() != 0x0621;
            const QList<int> there = have.value(i);
            if (want && there.size() == 2) continue;
            for (int p : there) edits << Edit{p, false, {}};
            if (!want) continue;
            const int at = real[i - 1].pos + 1;
            const QTextCharFormat before = doc->allFormats().value(real[i - 1].format).toCharFormat();
            const QTextCharFormat after = doc->allFormats().value(real[i].format).toCharFormat();
            edits << Edit{at, true, after} << Edit{at, true, before}; // same spot: the second lands in front
        }
    }
    if (edits.isEmpty()) return false;
    std::stable_sort(edits.begin(), edits.end(), [](const Edit &a, const Edit &b) { return a.pos > b.pos; });
    QTextCursor c(doc);
    c.joinPreviousEditBlock();
    for (const Edit &e : std::as_const(edits)) {
        c.setPosition(e.pos);
        if (e.insert) c.insertText(QString(QChar(kZwj)), e.format);
        else { c.setPosition(e.pos + 1, QTextCursor::KeepAnchor); c.removeSelectedText(); }
    }
    c.endEditBlock();
    return true;
}

// ---------------------------------------------------------------- document -> HTML

static QString esc(QString s) {
    return s.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;").replace('"', "&quot;")
        .replace(QChar(0xA0), "&nbsp;");
}

static QString colorCss(const QColor &c) {
    return c.alpha() == 255 ? c.name()
                            : QString("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alphaF(), 0, 'f', 2);
}

static bool endsWords(const QString &line, qsizetype i) {
    return i < 0 || i >= line.size() || line[i] == ' ' || line[i] == QChar::Nbsp || line[i] == QChar::LineSeparator;
}

/// Fixed spaces that stand for several in a row, or for one at the end of a line, are ordinary again.
static void freeSpaces(QTextDocument *doc) {
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        const QString line = b.text();
        if (!line.contains(QChar::Nbsp)) continue;
        for (qsizetype i = 0; i < line.size(); ++i) {
            if (line[i] != QChar::Nbsp || !(endsWords(line, i - 1) || endsWords(line, i + 1))) continue;
            QTextCursor c(b);
            c.setPosition(b.position() + int(i));
            c.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
            c.insertText(" ", c.charFormat());
        }
    }
}

static QString inlineHtml(const QTextBlock &block, const QString &tag, int baseSize) {
    QString out;
    const QString line = block.text();
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment fr = it.fragment();
        if (!fr.isValid()) continue;
        const QTextCharFormat cf = fr.charFormat();
        QString text = fr.text();
        // HTML joins spaces into one and drops those at the ends: the ones that count are written as fixed
        if (tag != "pre")
            for (qsizetype i = 0, at = fr.position() - block.position(); i < text.size(); ++i, ++at)
                if (text[i] == ' ' && (endsWords(line, at - 1) || at + 1 >= line.size() || line[at + 1] == QChar::LineSeparator)) text[i] = QChar::Nbsp;
        text = plain(text);
        if (text.isEmpty()) continue;
        if (cf.hasProperty(TodoProp)) {
            for (QChar ch : text)
                out += QString("<span class=\"todo\" contenteditable=\"false\" data-on=\"%1\"></span>").arg(ch == QChar(0x2611) ? 1 : 0);
            continue;
        }
        if (cf.objectType() == PictureObject) {
            out += pictureHtml(cf.stringProperty(PictureProp), cf.doubleProperty(PictureWidthProp), cf.doubleProperty(PictureHeightProp));
            continue;
        }
        QString html = esc(text);
        if (isFormula(cf)) {
            const QString one = esc((cf.boolProperty(TexLineProp) ? "\\[" : "\\(") + cf.stringProperty(TexProp) + (cf.boolProperty(TexLineProp) ? "\\]" : "\\)"));
            html = one.repeated(text.count(QChar::ObjectReplacementCharacter));
        }
        html.replace(QChar::LineSeparator, tag == "pre" ? "\n" : "<br>").remove(QChar::ObjectReplacementCharacter);
        if (cf.hasProperty(LinkPProp)) {
            out += QString("<a class=\"nlink\" contenteditable=\"false\" data-p=\"%1\" data-b=\"%2\" href=\"#\">%3</a>")
                       .arg(esc(cf.stringProperty(LinkPProp)), esc(cf.stringProperty(LinkBProp)), html);
            continue;
        }
        const bool heading = tag == "h1" || tag == "h2" || tag == "h3";
        QStringList css;
        const bool link = cf.isAnchor() && !cf.anchorHref().isEmpty();
        const bool mark = cf.boolProperty(MarkProp);
        const bool own = !cf.boolProperty(AutoInkProp);
        const bool defaultFg = !own || link || mark;
        if (!defaultFg && cf.hasProperty(QTextFormat::ForegroundBrush)) css << "color:" + colorCss(cf.foreground().color());
        if (cf.background().style() != Qt::NoBrush && !(mark && cf.background().color() == QColor("#fff3a3")))
            css << "background-color:" + colorCss(cf.background().color());
        const int px = cf.intProperty(QTextFormat::FontPixelSize);
        if (px && px != int(std::round(baseSize * headingScale(tag)))) css << QString("font-size:%1px").arg(px);
        const bool code = cf.boolProperty(CodeProp);
        const QStringList fam = cf.fontFamilies().toStringList();
        if (!fam.isEmpty() && !code && tag != "pre") css << "font-family:'" + esc(fam.first()) + "'";

        if (!css.isEmpty()) html = "<span style=\"" + css.join(';') + "\">" + html + "</span>";
        if (code) html = "<code>" + html + "</code>";
        if (mark) html = "<mark>" + html + "</mark>";
        if (cf.fontWeight() >= QFont::Bold && !heading && !(cf.boolProperty(AutoInkProp) && tag == "th")) html = "<b>" + html + "</b>";
        if (cf.fontItalic()) html = "<i>" + html + "</i>";
        if (cf.fontUnderline() && !link) html = "<u>" + html + "</u>";
        if (cf.fontStrikeOut()) html = "<s>" + html + "</s>";
        if (cf.verticalAlignment() == QTextCharFormat::AlignSubScript) html = "<sub>" + html + "</sub>";
        if (cf.verticalAlignment() == QTextCharFormat::AlignSuperScript) html = "<sup>" + html + "</sup>";
        if (link) html = "<a href=\"" + esc(cf.anchorHref()) + "\" target=\"_blank\" rel=\"noopener\">" + html + "</a>";
        out += html;
    }
    return out;
}

static QString attrs(const QTextBlock &b, QSet<QString> &ids) {
    const QTextBlockFormat bf = b.blockFormat();
    QString dir = bf.stringProperty(DirProp);
    if (dir.isEmpty()) dir = "auto";
    QString id = bf.stringProperty(IdProp);
    if (id.isEmpty() || ids.contains(id)) {
        // a split line keeps its id on the first half only; the new half is stamped here
        id = newId();
        QTextCursor c(b);
        QTextBlockFormat f = c.blockFormat();
        f.setProperty(IdProp, id);
        c.joinPreviousEditBlock();
        c.setBlockFormat(f);
        c.endEditBlock();
    }
    ids.insert(id);
    const QString align = bf.stringProperty(AlignProp);
    if (const QString language = bf.stringProperty(LangProp); !language.isEmpty()) id += "-lg-" + language;
    return QString(" dir=\"%1\" data-id=\"%2\"").arg(dir, esc(id)) + (align.isEmpty() ? QString() : " style=\"text-align:" + align + '"');
}

/// The letter size that need not be written. A box with a size of its own writes every size, for the versions that do not know it.
static int baseOf(const QTextDocument *doc) { return doc->property("sized").toBool() ? 0 : doc->defaultFont().pixelSize(); }

static QString framesHtml(QTextFrame::iterator it, int baseSize, QSet<QString> &ids, bool head = false);

/// Where every size is written, so is that of an empty line: it is as high as its letters would be.
static QString emptyLine(const QTextBlock &b, int baseSize) {
    const QTextCharFormat cf = b.charFormat();
    const int px = cf.intProperty(QTextFormat::FontPixelSize);
    const QStringList fam = cf.fontFamilies().toStringList();
    if (baseSize || !px) return "<br>";
    return QString("<span style=\"font-size:%1px%2\"><br></span>").arg(px).arg(fam.isEmpty() ? QString() : ";font-family:'" + esc(fam.first()) + "'");
}

static QString tableOut(QTextTable *t, int baseSize, QSet<QString> &ids) {
    const bool right = tbl::rtl(t);
    const QTextTableFormat tf = t->format();
    QString out = "<table";
    if (right) out += " dir=\"rtl\"";
    QStringList kind;
    if (tf.boolProperty(TablePlainProp)) kind << "nb";
    if (tf.width().type() == QTextLength::FixedLength) {
        kind << QString("t%1").arg(int(std::round(tf.width().rawValue())));
        if (tf.alignment() & Qt::AlignHCenter) kind << "mc";
        else if (tf.alignment() & Qt::AlignRight) kind << "mr";
        if (tf.leftMargin() > 0) kind << QString("i%1").arg(int(tf.leftMargin()));
    }
    if (!kind.isEmpty()) out += " data-id=\"x-" + kind.join('-') + '"';
    out += "><tbody>";
    const auto widths = tf.columnWidthConstraints();
    const int cols = t->columns();
    for (int r = 0; r < t->rows(); ++r) {
        out += "<tr>";
        for (int i = 0; i < cols; ++i) {
            const int c = right ? cols - 1 - i : i;
            const QTextTableCell cell = t->cellAt(r, c);
            const int first = right ? cell.column() + cell.columnSpan() - 1 : cell.column();
            if (cell.row() != r || first != c) continue;
            const QTextCharFormat look = cell.format();
            const bool head = look.boolProperty(HeadProp);
            // one plain line is written straight into the cell
            int lines = 0;
            for (auto k = cell.begin(); !k.atEnd(); ++k) lines += k.currentFrame() ? 2 : 1;
            const QTextBlock b = cell.firstCursorPosition().block();
            const QTextBlockFormat bf = b.blockFormat();
            const QString tag = bf.stringProperty(TagProp);
            const bool simple = lines == 1 && !b.textList() && (tag.isEmpty() || tag == "div" || tag == "p") && bf.stringProperty(IdProp).isEmpty();
            QStringList css, code;
            QString at;
            if (simple) {
                const QString dir = bf.stringProperty(DirProp), align = bf.stringProperty(AlignProp);
                if (dir == "rtl" || dir == "ltr") at += " dir=\"" + dir + '"';
                if (!align.isEmpty()) { css << "text-align:" + align; code << QString("a") + align[0]; }
            }
            if (cell.columnSpan() > 1) at += QString(" colspan=\"%1\"").arg(cell.columnSpan());
            if (cell.rowSpan() > 1) { at += QString(" rowspan=\"%1\"").arg(cell.rowSpan()); code << QString("r%1").arg(cell.rowSpan()); }
            if (look.hasProperty(ShadeProp)) css << "background-color:" + colorCss(look.colorProperty(ShadeProp));
            if (r == 0 && widths.size() == cols && widths[0].type() == QTextLength::PercentageLength) {
                double w = 0;
                for (int k = cell.column(); k < cell.column() + cell.columnSpan(); ++k) w += widths[k].rawValue();
                const int whole = std::max(1, int(std::round(w)));
                css << QString("width:%1%").arg(whole);
                code << QString("w%1").arg(whole);
            }
            if (!css.isEmpty()) at += " style=\"" + css.join(';') + '"';
            if (!code.isEmpty()) at += " data-id=\"x-" + code.join('-') + '"';
            const QString name = head ? "th" : "td";
            out += '<' + name + at + '>' + (simple ? inlineHtml(b, head ? "th" : "div", baseSize) : framesHtml(cell.begin(), baseSize, ids, head))
                   + "</" + name + '>';
        }
        out += "</tr>";
    }
    return out + "</tbody></table>";
}

QString tableHtml(QTextTable *t) {
    QSet<QString> ids;
    return tableOut(t, baseOf(t->document()), ids);
}

QTextTable *insertTable(QTextCursor &c, const QString &html, const Style &st) {
    const auto root = parse(html);
    const Node *n = findTag(*root, "table");
    if (!n) return nullptr;
    c.movePosition(QTextCursor::EndOfBlock);
    Builder b{c, st, true};
    QTextCharFormat cf;
    cf.setProperty(QTextFormat::FontPixelSize, st.size);
    QTextTable *made = b.table(*n, cf, "auto", 0);
    // the table left a line of its own behind it: one is enough, unless another table follows
    QTextCursor after = b.c;
    if (made && after.block().text().isEmpty() && after.block().next().isValid() && c.document()->characterAt(after.position()) == QChar::ParagraphSeparator)
        after.deleteChar();
    return made;
}

static QString framesHtml(QTextFrame::iterator it, int baseSize, QSet<QString> &ids, bool head) {
    QString out;
    QStringList open; // list tags
    auto closeLists = [&](int to) {
        while (open.size() > to) out += "</" + open.takeLast() + ">";
    };
    for (; !it.atEnd(); ++it) {
        if (QTextFrame *f = it.currentFrame()) {
            closeLists(0);
            if (auto *t = qobject_cast<QTextTable *>(f)) {
                out += tableOut(t, baseSize, ids);
            }
            continue;
        }
        const QTextBlock b = it.currentBlock();
        if (!b.isValid()) continue;
        QString tag = b.blockFormat().stringProperty(TagProp);
        if (tag.isEmpty()) tag = "div";
        if (QTextList *list = b.textList()) {
            const QString lt = list->format().style() == QTextListFormat::ListDecimal ? "ol" : "ul";
            const int level = std::max(1, list->format().indent());
            closeLists(level);
            if (open.size() == level && open.last() != lt) closeLists(level - 1);
            while (open.size() < level) {
                out += "<" + lt + " dir=\"auto\">";
                open << lt;
            }
            const QString in = inlineHtml(b, "li", baseSize);
            out += "<li" + attrs(b, ids) + ">" + (in.isEmpty() ? emptyLine(b, baseSize) : in) + "</li>";
            continue;
        }
        closeLists(0);
        if (tag == "li") tag = "div";
        // a table is always followed by an empty line in the editor; it is not stored
        if (b.text().isEmpty() && !b.next().isValid() && b.previous().isValid()
            && QTextCursor(b.previous()).currentTable()) continue;
        // and one that opens with a table has an empty line in front, for the same reason
        if (b.text().isEmpty() && b.position() == 0 && b.next().isValid() && QTextCursor(b.next()).currentTable()) continue;
        if (tag == "hr") { out += "<hr>"; continue; }
        const QString in = inlineHtml(b, head && tag == "div" ? "th" : tag, baseSize);
        out += "<" + tag + attrs(b, ids) + ">" + (in.isEmpty() ? emptyLine(b, baseSize) : in) + "</" + tag + ">";
    }
    closeLists(0);
    return out;
}

QString save(QTextDocument *doc) {
    QSet<QString> ids;
    return framesHtml(doc->rootFrame()->begin(), baseOf(doc), ids);
}

// ---------------------------------------------------------------- what a cursor covers

QList<QPair<int, int>> ranges(const QTextCursor &c) {
    QList<QPair<int, int>> out;
    if (!c.hasSelection()) return {{c.position(), c.position()}};
    if (QTextTable *t = c.hasComplexSelection() ? c.currentTable() : nullptr) {
        const tbl::Range s = tbl::selected(c, t);
        for (int r = s.row; r < s.row + s.rows; ++r)
            for (int k = s.column; k < s.column + s.columns; ++k) {
                const QTextTableCell cell = t->cellAt(r, k);
                const QPair<int, int> p{cell.firstPosition(), cell.lastPosition()};
                if (!out.contains(p)) out << p;
            }
        return out;
    }
    return {{c.selectionStart(), c.selectionEnd()}};
}

QList<QTextBlock> blocks(const QTextCursor &c) {
    QList<QTextBlock> out;
    for (const auto &[from, to] : ranges(c))
        for (QTextBlock b = c.document()->findBlock(from); b.isValid() && b.position() <= to; b = b.next()) {
            if (b.position() == to && to > from && b.position() > from) break; // only its start was reached
            out << b;
        }
    return out;
}

void reformat(QTextCursor &c, const std::function<void(QTextCharFormat &)> &change) {
    if (!c.hasSelection()) {
        QTextCharFormat cf = typing(c.charFormat());
        change(cf);
        c.setCharFormat(cf);
        if (c.block().text().isEmpty()) setLineFormat(c, cf);
        return;
    }
    struct Piece { int from, to; QTextCharFormat cf; };
    QList<Piece> pieces;
    QList<QTextBlock> empty;
    for (const auto &[from, to] : ranges(c))
        for (QTextBlock b = c.document()->findBlock(from); b.isValid() && b.position() <= to; b = b.next()) {
            if (b.text().isEmpty()) empty << b;
            for (auto it = b.begin(); !it.atEnd(); ++it) {
                const QTextFragment fr = it.fragment();
                const int a = std::max(from, fr.position()), z = std::min(to, fr.position() + fr.length());
                if (a < z) pieces << Piece{a, z, fr.charFormat()};
            }
        }
    QTextCursor e(c.document());
    e.beginEditBlock();
    for (Piece &p : pieces) {
        QTextCharFormat cf = p.cf;
        change(cf);
        if (isFormula(p.cf)) cf.setVerticalAlignment(QTextCharFormat::AlignMiddle);
        e.setPosition(p.from);
        e.setPosition(p.to, QTextCursor::KeepAnchor);
        e.setCharFormat(cf);
    }
    for (const QTextBlock &b : std::as_const(empty)) {
        QTextCharFormat cf = b.charFormat();
        change(cf);
        setLineFormat(QTextCursor(b), cf);
    }
    e.endEditBlock();
}

static constexpr QChar kCellMark(0xFDD0);
static bool startsCell(const QTextBlock &b) { return b.position() > 0 && b.document()->characterAt(b.position() - 1) == kCellMark; }

/// What belongs to the cell and not to the words in it.
static QList<int> cellProperties(const QTextCharFormat &f) {
    QList<int> out;
    const auto all = f.properties();
    for (auto it = all.cbegin(); it != all.cend(); ++it)
        if ((it.key() >= QTextFormat::TableCellRowSpan && it.key() <= QTextFormat::TableCellRightBorderStyle + 8) || it.key() == HeadProp || it.key() == ShadeProp)
            out << it.key();
    return out;
}

void setLineFormat(QTextCursor c, QTextCharFormat cf) {
    const QTextBlock b = c.block();
    // Qt keeps the format of a cell's first line in the cell's own: joined cells, header and shading must stay.
    // (Found by the mark the cell begins with: the cursor knows of a new table only once the edit is over.)
    if (startsCell(b)) {
        const QTextCharFormat was = b.charFormat();
        for (int p : cellProperties(was)) cf.setProperty(p, was.property(p));
        cf.setProperty(QTextFormat::ObjectType, QTextFormat::TableCellObject);
        if (was.hasProperty(QTextFormat::BackgroundBrush)) cf.setBackground(was.background());
        else cf.clearBackground();
    }
    c.setBlockCharFormat(cf);
}

QTextCharFormat typing(QTextCharFormat cf) {
    if (const QList<int> cell = cellProperties(cf); !cell.isEmpty()) {
        for (int p : cell) cf.clearProperty(p);
        cf.clearBackground();
    }
    if (isFormula(cf) || cf.hasProperty(TexProp)) cf.clearProperty(QTextFormat::TextVerticalAlignment);
    if (cf.hasProperty(TodoProp) || cf.hasProperty(LinkPProp)) {
        cf.clearForeground();
        cf.clearBackground();
        if (cf.hasProperty(TodoProp)) cf.clearProperty(QTextFormat::FontFamilies);
    }
    for (int p : {int(QTextFormat::ObjectType), int(TexProp), int(TexLineProp), int(TexInkProp), int(TodoProp), int(LinkPProp), int(LinkBProp),
                  int(PictureProp), int(PictureWidthProp), int(PictureHeightProp)})
        cf.clearProperty(p);
    return cf;
}

void setBlockTag(QTextCursor c, const QString &tag, const Style &st) {
    c.beginEditBlock();
    for (const QTextBlock &b : blocks(c)) {
        if (QTextList *l = b.textList(); l && tag != "div") l->remove(b);
        QTextCursor one(b);
        QTextBlockFormat bf = b.blockFormat();
        styleBlock(bf, tag, st);
        bf.clearProperty(QTextFormat::BlockTrailingHorizontalRulerWidth);
        one.setBlockFormat(bf);
        // the look of the old kind of line goes; what was coloured or made bold by hand stays
        auto look = [&](QTextCharFormat &cf) {
            if (cf.boolProperty(AutoInkProp)) { cf.clearForeground(); cf.clearProperty(AutoInkProp); }
            if (cf.fontWeight() == QFont::DemiBold) cf.clearProperty(QTextFormat::FontWeight);
            if (cf.fontFamilies().toStringList().contains(monoFamily()) && !cf.boolProperty(CodeProp)) cf.clearProperty(QTextFormat::FontFamilies);
            cf.setProperty(QTextFormat::FontPixelSize, st.size);
            const QBrush chosen = cf.foreground();
            const bool coloured = cf.hasProperty(QTextFormat::ForegroundBrush);
            styleForTag(cf, tag, st);
            if (coloured) { cf.setForeground(chosen); cf.clearProperty(AutoInkProp); }
        };
        one.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        if (one.hasSelection()) reformat(one, look);
        QTextCharFormat cf = b.charFormat();
        look(cf);
        setLineFormat(QTextCursor(b), cf);
    }
    c.endEditBlock();
}

QTextCursor toggleCode(QTextCursor c, const Style &st) {
    const QList<QTextBlock> lines = blocks(c);
    const bool code = std::all_of(lines.begin(), lines.end(), [](const QTextBlock &b) { return b.blockFormat().stringProperty(TagProp) == "pre"; });
    if (code) { setBlockTag(c, "div", st); return c; }
    // lines of one frame, without pictures or formulas: they can be put into one
    QTextTable *in = QTextCursor(lines.first()).currentTable();
    bool one = true;
    QStringList words;
    for (const QTextBlock &b : lines) {
        const QTextCursor at(b);
        one &= at.currentTable() == in && (!in || in->cellAt(at) == in->cellAt(QTextCursor(lines.first()))) && !b.text().contains(QChar::ObjectReplacementCharacter);
        words << plain(b.text());
    }
    if (!one || lines.size() == 1) { setBlockTag(c, "pre", st); setDirection(c, "ltr"); return c; }
    c.beginEditBlock();
    QTextCursor all(lines.first());
    all.setPosition(lines.last().position() + lines.last().length() - 1, QTextCursor::KeepAnchor);
    if (QTextList *l = lines.first().textList()) l->remove(lines.first());
    QTextCharFormat cf;
    cf.setProperty(QTextFormat::FontPixelSize, st.size);
    all.insertText(words.join(QChar::LineSeparator).replace(QChar::Nbsp, ' '), cf);
    setBlockTag(all, "pre", st);
    setDirection(all, "ltr");
    c.endEditBlock();
    return all;
}

void setLanguage(QTextCursor c, const QString &language) {
    QTextBlockFormat bf = c.blockFormat();
    if (language.isEmpty()) bf.clearProperty(LangProp);
    else bf.setProperty(LangProp, language);
    c.setBlockFormat(bf);
}

static void eachLine(QTextCursor c, const std::function<void(QTextBlockFormat &)> &change) {
    c.beginEditBlock();
    for (const QTextBlock &b : blocks(c)) {
        QTextBlockFormat bf = b.blockFormat();
        change(bf);
        QTextCursor(b).setBlockFormat(bf);
    }
    c.endEditBlock();
}

void setDirection(QTextCursor c, const QString &dir) {
    eachLine(c, [&](QTextBlockFormat &bf) {
        bf.setProperty(DirProp, dir);
        bf.setLayoutDirection(dir == "rtl" ? Qt::RightToLeft : dir == "ltr" ? Qt::LeftToRight : Qt::LayoutDirectionAuto);
        // the line goes to the side it is written from
        if (bf.stringProperty(AlignProp) != "center") {
            bf.clearProperty(AlignProp);
            if (bf.alignment() != Qt::AlignHCenter) bf.setAlignment(Qt::AlignLeft);
        }
    });
}

void setAlign(QTextCursor c, const QString &align) {
    eachLine(c, [&](QTextBlockFormat &bf) {
        if (align.isEmpty()) bf.clearProperty(AlignProp);
        else bf.setProperty(AlignProp, align);
        bf.setAlignment(alignmentOf(align));
    });
}

void insertFormula(QTextCursor &c, const QString &tex, bool ownLine, const Style &st) {
    c.beginEditBlock();
    const QTextCharFormat cf = typing(c.charFormat());
    c.insertText(QString(QChar::ObjectReplacementCharacter), formulaFormat(cf, tex, ownLine, st));
    c.endEditBlock();
    c.setCharFormat(cf);
    centreFormulas(c.document());
}

// ---------------------------------------------------------------- copy and paste

QString selected(const QTextCursor &c) {
    QTextDocument tmp;
    tmp.setDefaultFont(c.document()->defaultFont());
    tmp.setProperty("sized", c.document()->property("sized"));
    tmp.setUndoRedoEnabled(false);
    QTextCursor(&tmp).insertFragment(c.selection());
    return save(&tmp);
}

// ---------------------------------------------------------------- pictures in the text

QString pictureHtml(const QString &id, double w, double h) {
    return QString("<img data-id=\"x-%1\" width=\"%2\" height=\"%3\">").arg(esc(id)).arg(std::round(w * 10) / 10).arg(std::round(h * 10) / 10);
}

bool namesPicture(const QString &html, const QString &id) { return !id.isEmpty() && html.contains("<img data-id=\"x-" + esc(id) + '"'); }

QList<TextPicture> pictures(const QTextDocument *doc) {
    QList<TextPicture> out;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        if (!b.text().contains(QChar::ObjectReplacementCharacter)) continue;
        for (auto it = b.begin(); !it.atEnd(); ++it) {
            const QTextFragment fr = it.fragment();
            const QTextCharFormat cf = fr.charFormat();
            if (cf.objectType() != PictureObject) continue;
            const QRectF at = doc->documentLayout()->blockBoundingRect(b);
            QSizeF size = TextPictures::get()->intrinsicSize(const_cast<QTextDocument *>(doc), 0, cf);
            for (int i = 0; i < fr.length(); ++i) { // two of the same are one fragment
                const int pos = fr.position() + i - b.position();
                const QTextLine line = b.layout()->lineForTextPosition(pos);
                TextPicture p{cf.stringProperty(PictureProp), {}, fr.position() + i};
                if (line.isValid())
                    p.rect = QRectF(at.x() + std::min(line.cursorToX(pos), line.cursorToX(pos + 1)), at.y() + line.y() + line.ascent() - size.height(), size.width(), size.height());
                out << p;
            }
        }
    }
    return out;
}

void givePicture(QTextDocument *doc, const QJsonObject &picture) {
    PictureStore *store = PictureStore::of(doc);
    if (!store) {
        store = new PictureStore(doc);
        doc->setProperty("pictures", QVariant::fromValue(static_cast<QObject *>(store)));
    }
    store->all.insert(picture.value("id").toString(), picture);
}

QJsonObject pictureOf(const QTextDocument *doc, const QString &id) {
    const PictureStore *store = PictureStore::of(doc);
    return store ? store->all.value(id) : QJsonObject();
}

void showPictures(QTextDocument *doc, const std::function<void()> &ready) {
    if (PictureStore *store = PictureStore::of(doc)) store->ready = ready;
}

void dropPictures(const QTextDocument *doc) {
    if (PictureStore *store = PictureStore::of(doc)) store->shown.clear();
}

/// The side a line is written from. One without letters is as the lines before it.
static bool fromRight(QTextBlock b) {
    for (; b.isValid(); b = b.previous()) {
        const QString dir = b.blockFormat().stringProperty(DirProp);
        if (dir == "rtl" || dir == "ltr") return dir == "rtl";
        const QString text = b.text();
        if (std::any_of(text.begin(), text.end(), [](QChar ch) { return ch.isLetter(); })) return b.textDirection() == Qt::RightToLeft;
    }
    return false;
}

/// Write a picture into an empty line.
static void fillLine(QTextCursor line, const QTextCharFormat &pf, bool rtl, const QString &align, const Style &st) {
    if (line.blockFormat().stringProperty(TagProp) != "div") setBlockTag(line, "div", st);
    setDirection(line, rtl ? "rtl" : "ltr");
    setAlign(line, align);
    wholeLine(line, st);
    line.insertText(QString(QChar::ObjectReplacementCharacter), pf);
}

static QTextBlockFormat newLine(QTextBlockFormat bf) {
    bf.clearProperty(IdProp);
    return bf;
}

void insertPicture(QTextCursor &c, const QString &id, double w, double h, const Style &st) {
    c.beginEditBlock();
    if (c.hasSelection()) c.removeSelectedText();
    const QTextCharFormat cf = typing(c.charFormat()), pf = pictureFormat(cf, id, w, h);
    if (c.currentList()) { // under the words of the item
        if (!c.atBlockStart()) c.insertText(QString(QChar::LineSeparator), cf);
        c.insertText(QString(QChar::ObjectReplacementCharacter), pf);
        wholeLine(c, st);
        if (!c.atBlockEnd()) c.insertText(QString(QChar::LineSeparator), cf);
    } else {
        const bool rtl = fromRight(c.block());
        const QString align = c.blockFormat().stringProperty(AlignProp);
        if (!c.atBlockStart()) c.insertBlock(newLine(c.blockFormat()), cf);
        c.insertBlock(newLine(c.blockFormat()), cf); // what followed the cursor, or an empty line to go on in
        fillLine(QTextCursor(c.block().previous()), pf, rtl, align == "center" ? align : QString(), st);
        if (c.block().text().isEmpty() && c.blockFormat().stringProperty(TagProp).startsWith('h')) setBlockTag(c, "div", st);
    }
    c.endEditBlock();
    c.setCharFormat(typing(c.block().text().isEmpty() ? c.blockCharFormat() : cf));
}

void setPicture(QTextCursor c, bool after, const QString &id, double w, double h, const QString &align, const Style &st) {
    c.beginEditBlock();
    c.movePosition(after ? QTextCursor::EndOfBlock : QTextCursor::StartOfBlock);
    const QTextCharFormat cf = typing(c.charFormat()), pf = pictureFormat(cf, id, w, h);
    if (c.currentList()) {
        if (after) c.insertText(QString(QChar::LineSeparator), cf);
        c.insertText(QString(QChar::ObjectReplacementCharacter), pf);
        if (!after) c.insertText(QString(QChar::LineSeparator), cf);
        wholeLine(c, st);
    } else {
        const bool rtl = fromRight(c.block());
        if (!c.block().text().isEmpty()) {
            const QTextBlockFormat bf = c.blockFormat();
            c.insertBlock(newLine(bf), cf);
            if (!after) { // the words keep their line's id
                c.setBlockFormat(bf);
                c.movePosition(QTextCursor::PreviousBlock);
                c.setBlockFormat(newLine(bf));
            }
        }
        fillLine(c, pf, rtl, align, st);
    }
    c.endEditBlock();
}

void takePicture(QTextCursor c) {
    auto place = [](const QTextBlock &b) { // lines of one cell, or of the text outside the tables
        QTextCursor at(b);
        QTextTable *t = at.currentTable();
        return std::pair<QTextTable *, int>(t, t ? t->cellAt(at).firstPosition() : -1);
    };
    c.beginEditBlock();
    c.removeSelectedText();
    const QTextBlock b = c.block();
    if (plain(b.text()).isEmpty() && !b.textList()) {
        if (b.previous().isValid() && place(b.previous()) == place(b)) c.deletePreviousChar();
        else if (b.next().isValid() && place(b.next()) == place(b)) c.deleteChar();
    } else if (!c.atBlockStart() && c.document()->characterAt(c.position() - 1) == QChar::LineSeparator
               && (c.atBlockEnd() || c.document()->characterAt(c.position()) == QChar::LineSeparator)) {
        c.deletePreviousChar(); // it had a line of its own within the item
    } else if (c.atBlockStart() && c.document()->characterAt(c.position()) == QChar::LineSeparator) {
        c.deleteChar();
    }
    c.endEditBlock();
}

QString forClipboard(QString html, const QHash<QString, QString> &pictures) {
    for (auto it = pictures.begin(); it != pictures.end(); ++it) html.replace("<img data-id=\"x-" + esc(it.key()) + '"', "<img src=\"" + it.value() + '"');
    static const QRegularExpression ids(" (data-id|contenteditable)=\"[^\"]*\"");
    html.remove(ids);
    html.replace("<table", "<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\" style=\"border-collapse:collapse\"");
    return html;
}

QString selectedText(const QTextCursor &c) {
    QString out;
    const QTextTable *lastTable = nullptr;
    int lastRow = -1, lastCell = -1;
    const auto parts = ranges(c);
    bool first = true;
    for (const auto &[from, to] : parts)
        for (QTextBlock b = c.document()->findBlock(from); b.isValid() && b.position() <= to; b = b.next()) {
            const QTextCursor at(b);
            const QTextTable *t = at.currentTable();
            const QTextTableCell cell = t ? t->cellAt(at) : QTextTableCell();
            if (!first) out += t && t == lastTable && cell.row() == lastRow ? (cell.firstPosition() == lastCell ? ' ' : '\t') : '\n';
            first = false;
            lastTable = t;
            lastRow = t ? cell.row() : -1;
            lastCell = t ? cell.firstPosition() : -1;
            for (auto it = b.begin(); !it.atEnd(); ++it) {
                const QTextFragment fr = it.fragment();
                const int a = std::max(from, fr.position()), z = std::min(to, fr.position() + fr.length());
                if (a >= z) continue;
                const QTextCharFormat cf = fr.charFormat();
                if (isFormula(cf)) out += "\\(" + cf.stringProperty(TexProp) + "\\)";
                else out += plain(fr.text().mid(a - fr.position(), z - a)).replace(QChar::LineSeparator, '\n');
            }
        }
    return out;
}

void insert(QTextCursor &c, const QString &html, const Style &st) {
    QTextDocument tmp;
    load(&tmp, html, st);
    for (auto b = tmp.begin(); b.isValid(); b = b.next()) { // pasted lines get their own ids
        QTextCursor bc(b);
        QTextBlockFormat bf = bc.blockFormat();
        bf.clearProperty(IdProp);
        bc.setBlockFormat(bf);
    }
    c.beginEditBlock();
    if (c.hasSelection()) c.removeSelectedText();
    const int start = c.position();
    const bool onEmpty = c.block().text().isEmpty();
    const bool lines = tmp.blockCount() > 1 || !QTextCursor(tmp.begin()).blockFormat().stringProperty(TagProp).startsWith("div")
                       || tmp.begin().blockFormat().alignment() == Qt::AlignHCenter;
    const QTextBlockFormat firstLine = tmp.begin().blockFormat();
    QTextList *list = tmp.begin().textList();
    const QTextListFormat listLook = list ? list->format() : QTextListFormat();
    c.insertFragment(QTextDocumentFragment(&tmp));
    if (const QTextBlock line = c.document()->findBlock(start); line.text().contains(QChar::ObjectReplacementCharacter) && !pictures(&tmp).isEmpty()) wholeLine(QTextCursor(line), st);
    if (onEmpty && lines) { // Qt leaves the look of the line it was put on
        QTextCursor f(c.document());
        f.setPosition(start);
        if (list && !f.currentList()) {
            QTextList *next = f.block().next().textList();
            f.setBlockFormat(firstLine);
            if (next && next->format().style() == listLook.style() && next->format().indent() == listLook.indent()) next->add(f.block());
            else f.createList(listLook);
        } else if (!list) {
            f.setBlockFormat(firstLine);
        }
    }
    c.endEditBlock();
    centreFormulas(c.document());
}

QString cleanPaste(const QString &html, const QStringList &pictures) {
    QTextDocument doc;
    doc.setProperty("given", pictures);
    Style st;
    st.ink = Qt::black;
    build(&doc, html, st, true);
    // pasted text takes the page's own colours and fonts
    struct Piece { int from, to; QTextCharFormat cf; };
    QList<Piece> pieces;
    for (auto b = doc.begin(); b.isValid(); b = b.next())
        for (auto it = b.begin(); !it.atEnd(); ++it) {
            const QTextFragment fr = it.fragment();
            QTextCharFormat cf = fr.charFormat();
            if (cf.hasProperty(LinkPProp) || cf.hasProperty(TodoProp)) continue;
            cf.clearForeground();
            cf.clearBackground();
            cf.clearProperty(QTextFormat::FontFamilies);
            cf.clearProperty(QTextFormat::FontPixelSize);
            pieces << Piece{fr.position(), fr.position() + fr.length(), cf};
        }
    QTextCursor c(&doc);
    for (const Piece &p : std::as_const(pieces)) {
        c.setPosition(p.from);
        c.setPosition(p.to, QTextCursor::KeepAnchor);
        c.setCharFormat(p.cf);
    }
    return save(&doc);
}

QString plainText(const QString &html) {
    static const QRegularExpression br("<(br|/div|/p|/li|/h[1-3]|/tr|/pre|/blockquote)[^>]*>", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tags("<[^>]*>");
    QString s = html;
    s.replace(br, "\n").remove(tags);
    return decode(s).trimmed();
}

bool isEmpty(const QString &html) {
    return plainText(html).isEmpty() && !html.contains("todo") && !html.contains("nlink")
           && !html.contains("<hr") && !html.contains("<table") && !html.contains("<img data-id=\"x-");
}

} // namespace sn::rich
