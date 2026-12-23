#include "richtext.h"
#include "core/library.h"
#include <QFontDatabase>
#include <QRegularExpression>
#include <QSet>
#include <QTextBlock>
#include <QTextList>
#include <QTextTable>
#include <memory>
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
                                       "template", "video", "audio", "canvas", "select", "textarea", "math"};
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

static void styleBlock(QTextBlockFormat &bf, const QString &tag, const Style &st) {
    bf.setProperty(TagProp, tag);
    const double lh = tag == "h1" ? st.lineHeight * 2 : st.lineHeight;
    bf.setLineHeight(lh, QTextBlockFormat::MinimumHeight);
    bf.setLeftMargin(tag == "blockquote" || tag == "pre" ? 14 : 0);
    if (tag == "pre") bf.setBackground(QColor(128, 128, 128, 36));
    else bf.clearBackground();
}

static void styleForTag(QTextCharFormat &cf, const QString &tag, const Style &st) {
    cf.setProperty(QTextFormat::FontPixelSize, int(std::round(st.size * headingScale(tag))));
    if (tag == "h1" || tag == "h2" || tag == "h3") cf.setFontWeight(QFont::DemiBold);
    if (tag == "h3") cf.setForeground(st.accent);
    if (tag == "pre") cf.setFontFamilies({monoFamily()});
    if (tag == "blockquote") cf.setForeground(st.mute);
}

struct Builder {
    QTextCursor c;
    Style st;
    bool fresh = true; // the current block is still empty and unused

    void startBlock(const QString &tag, const Node *n, const QString &dir, QTextCharFormat cf) {
        QTextBlockFormat bf;
        styleBlock(bf, tag, st);
        const QString d = n && n->attr.contains("dir") ? n->attr.value("dir").toLower() : dir;
        bf.setProperty(DirProp, d);
        bf.setLayoutDirection(d == "rtl" ? Qt::RightToLeft : d == "ltr" ? Qt::LeftToRight : Qt::LayoutDirectionAuto);
        if (n && n->attr.contains("data-id")) bf.setProperty(IdProp, n->attr.value("data-id"));
        styleForTag(cf, tag, st);
        if (fresh) {
            c.setBlockFormat(bf);
            c.setBlockCharFormat(cf);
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

    void insert(const QString &text, const QTextCharFormat &cf) {
        fresh = false;
        c.insertText(text, cf);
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
            if (!t.isEmpty()) insert(t, cf);
            return;
        }
        const QString &t = n.tag;
        if (t == "br") {
            if (!isLast) insert(QString(QChar::LineSeparator), cf);
            else fresh = false;
            return;
        }
        if (n.attr.contains("style")) {
            const auto s = styles(n.attr.value("style"));
            if (s.contains("color")) cf.setForeground(cssColor(s.value("color")));
            if (s.contains("background-color")) cf.setBackground(cssColor(s.value("background-color")));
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
        if (t == "b" || t == "strong") cf.setFontWeight(QFont::Bold);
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
            insert(" ", cf);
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
        if (t == "table") {
            std::vector<const Node *> rows;
            std::function<void(const Node &)> find = [&](const Node &x) {
                for (const auto &kid : x.kids) {
                    if (kid->tag == "tr") rows.push_back(kid.get());
                    else if (kid->tag == "thead" || kid->tag == "tbody") find(*kid);
                }
            };
            find(n);
            auto cells = [](const Node *row) {
                std::vector<const Node *> v;
                for (const auto &kid : row->kids)
                    if (kid->tag == "td" || kid->tag == "th") v.push_back(kid.get());
                return v;
            };
            int cols = 1;
            for (const Node *r : rows) cols = std::max<int>(cols, int(cells(r).size()));
            if (rows.empty()) return;
            QTextTableFormat tf;
            tf.setBorder(1);
            tf.setBorderCollapse(true);
            tf.setCellPadding(4);
            tf.setBorderBrush(st.mute);
            tf.setWidth(QTextLength(QTextLength::PercentageLength, 100));
            QTextTable *table = c.insertTable(int(rows.size()), std::min(cols, 40), tf);
            for (int r = 0; r < table->rows(); ++r) {
                const auto v = cells(rows[r]);
                for (int k = 0; k < int(v.size()) && k < table->columns(); ++k) {
                    c = table->cellAt(r, k).firstCursorPosition();
                    fresh = true;
                    QTextCharFormat cell = cf;
                    if (v[k]->tag == "th") cell.setFontWeight(QFont::Bold);
                    startBlock("div", v[k], dir, cell);
                    children(*v[k], cell, dir, "div", depth);
                }
            }
            c = table->lastCursorPosition();
            c.movePosition(QTextCursor::NextBlock);
            fresh = true;
            return;
        }
        if (isBlockTag(t)) {
            const QString bt = t == "h4" || t == "h5" || t == "h6" ? QStringLiteral("h3") : t;
            const bool wrapper = !n.kids.empty() && !n.kids.front()->tag.isEmpty() && isBlockTag(n.kids.front()->tag);
            if (!wrapper) startBlock(bt, &n, dir, cf);
            else if (n.attr.contains("dir")) dir = n.attr.value("dir").toLower();
            styleForTag(cf, bt, st);
            children(n, cf, dir, bt, depth);
            return;
        }
        for (size_t i = 0; i < n.kids.size(); ++i) node(*n.kids[i], cf, dir, tag, depth, isLast && i + 1 == n.kids.size());
    }
};

void load(QTextDocument *doc, const QString &html, const Style &st) {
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

    Builder b{QTextCursor(doc), st, true};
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
    join(doc);
    doc->setUndoRedoEnabled(true);
    doc->setModified(false);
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

static QString inlineHtml(const QTextBlock &block, const QString &tag, int baseSize) {
    QString out;
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment fr = it.fragment();
        if (!fr.isValid()) continue;
        const QTextCharFormat cf = fr.charFormat();
        QString text = plain(fr.text());
        if (text.isEmpty()) continue;
        if (cf.hasProperty(TodoProp)) {
            for (QChar ch : text)
                out += QString("<span class=\"todo\" contenteditable=\"false\" data-on=\"%1\"></span>").arg(ch == QChar(0x2611) ? 1 : 0);
            continue;
        }
        QString html = esc(text);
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
        const bool defaultFg = tag == "h3" || tag == "blockquote" || link || mark;
        if (!defaultFg && cf.hasProperty(QTextFormat::ForegroundBrush)) css << "color:" + colorCss(cf.foreground().color());
        if (cf.hasProperty(QTextFormat::BackgroundBrush) && !(mark && cf.background().color() == QColor("#fff3a3")))
            css << "background-color:" + colorCss(cf.background().color());
        const int px = cf.intProperty(QTextFormat::FontPixelSize);
        if (px && px != int(std::round(baseSize * headingScale(tag)))) css << QString("font-size:%1px").arg(px);
        const bool code = cf.boolProperty(CodeProp);
        const QStringList fam = cf.fontFamilies().toStringList();
        if (!fam.isEmpty() && !code && tag != "pre") css << "font-family:'" + esc(fam.first()) + "'";

        if (!css.isEmpty()) html = "<span style=\"" + css.join(';') + "\">" + html + "</span>";
        if (code) html = "<code>" + html + "</code>";
        if (mark) html = "<mark>" + html + "</mark>";
        if (cf.fontWeight() >= QFont::Bold && !heading) html = "<b>" + html + "</b>";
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
    return QString(" dir=\"%1\" data-id=\"%2\"").arg(dir, esc(id));
}

static QString framesHtml(QTextFrame::iterator it, int baseSize, QSet<QString> &ids);

static QString framesHtml(QTextFrame::iterator it, int baseSize, QSet<QString> &ids) {
    QString out;
    QStringList open; // list tags
    auto closeLists = [&](int to) {
        while (open.size() > to) out += "</" + open.takeLast() + ">";
    };
    for (; !it.atEnd(); ++it) {
        if (QTextFrame *f = it.currentFrame()) {
            closeLists(0);
            if (auto *t = qobject_cast<QTextTable *>(f)) {
                out += "<table><tbody>";
                for (int r = 0; r < t->rows(); ++r) {
                    out += "<tr>";
                    for (int c = 0; c < t->columns(); ++c) {
                        const QTextTableCell cell = t->cellAt(r, c);
                        if (cell.row() != r || cell.column() != c) continue;
                        QString inner;
                        for (auto i = cell.begin(); !i.atEnd(); ++i) {
                            const QTextBlock b = i.currentBlock();
                            if (!b.isValid()) continue;
                            if (!inner.isEmpty()) inner += "<br>";
                            inner += inlineHtml(b, "div", baseSize);
                        }
                        out += cell.columnSpan() > 1 ? QString("<td colspan=\"%1\">").arg(cell.columnSpan()) : QString("<td>");
                        out += inner + "</td>";
                    }
                    out += "</tr>";
                }
                out += "</tbody></table>";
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
            out += "<li" + attrs(b, ids) + ">" + (in.isEmpty() ? "<br>" : in) + "</li>";
            continue;
        }
        closeLists(0);
        if (tag == "li") tag = "div";
        // a table is always followed by an empty line in the editor; it is not stored
        if (b.text().isEmpty() && !b.next().isValid() && b.previous().isValid()
            && QTextCursor(b.previous()).currentTable()) continue;
        if (tag == "hr") { out += "<hr>"; continue; }
        const QString in = inlineHtml(b, tag, baseSize);
        out += "<" + tag + attrs(b, ids) + ">" + (in.isEmpty() ? "<br>" : in) + "</" + tag + ">";
    }
    closeLists(0);
    return out;
}

QString save(QTextDocument *doc) {
    QSet<QString> ids;
    return framesHtml(doc->rootFrame()->begin(), doc->defaultFont().pixelSize(), ids);
}

void setBlockTag(QTextCursor c, const QString &tag, const Style &st) {
    c.beginEditBlock();
    QTextBlockFormat bf = c.blockFormat();
    styleBlock(bf, tag, st);
    c.setBlockFormat(bf);
    QTextCursor all = c;
    all.movePosition(QTextCursor::StartOfBlock);
    all.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    QTextCharFormat cf;
    cf.setProperty(QTextFormat::FontPixelSize, st.size);
    cf.setFontWeight(QFont::Normal);
    cf.setForeground(st.ink);
    cf.setFontFamilies({c.document()->defaultFont().family()});
    styleForTag(cf, tag, st);
    all.mergeCharFormat(cf);
    all.mergeBlockCharFormat(cf);
    c.endEditBlock();
}

void setDirection(QTextCursor c, const QString &dir) {
    QTextBlockFormat bf;
    bf.setProperty(DirProp, dir);
    bf.setLayoutDirection(dir == "rtl" ? Qt::RightToLeft : dir == "ltr" ? Qt::LeftToRight : Qt::LayoutDirectionAuto);
    c.mergeBlockFormat(bf);
}

QString cleanPaste(const QString &html) {
    QTextDocument doc;
    Style st;
    st.ink = Qt::black;
    load(&doc, html, st);
    // pasted text takes the page's own colours and fonts
    QTextCursor all(&doc);
    all.select(QTextCursor::Document);
    for (auto b = doc.begin(); b.isValid(); b = b.next())
        for (auto it = b.begin(); !it.atEnd(); ++it) {
            const QTextFragment fr = it.fragment();
            QTextCharFormat cf = fr.charFormat();
            if (cf.hasProperty(LinkPProp) || cf.hasProperty(TodoProp)) continue;
            cf.clearForeground();
            cf.clearBackground();
            cf.clearProperty(QTextFormat::FontFamilies);
            cf.clearProperty(QTextFormat::FontPixelSize);
            QTextCursor c(&doc);
            c.setPosition(fr.position());
            c.setPosition(fr.position() + fr.length(), QTextCursor::KeepAnchor);
            c.setCharFormat(cf);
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
           && !html.contains("<hr") && !html.contains("<table");
}

} // namespace sn::rich
