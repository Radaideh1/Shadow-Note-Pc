#include "markdown.h"
#include "code.h"
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>

namespace sn::md {

using Re = QRegularExpression;

// a formula or a piece of code set aside while the rest is read: kOpen, its number, kShut
static constexpr ushort kOpen = 0xE000, kShut = 0xE001, kEscaped = 0xE100;

/// Every way a formula is written. Leftmost first, so a bracket inside one is never taken for another.
static const Re &formulas() {
    static const Re re(
        R"RE((?<a>\\{1,2})\[(?<d1>.+?)\\{1,2}\])RE"                                    // \[ … \], also with doubled backslashes
        R"RE(|(?<b>\\{1,2})\((?<i1>.+?)\\{1,2}\))RE"                                   // \( … \)
        R"RE(|\$\$(?<d2>.+?)\$\$)RE"                                                   // $$ … $$
        R"RE(|(?<d3>\\begin\{(?<env>align|equation|gather|aligned|gathered|multline|eqnarray|cases|[pbvBV]?matrix)(?<star>\*?)\}.*?\\end\{\k<env>\k<star>\}))RE"
        R"RE(|(?<![\\$\w])\$(?=\S)(?<i2>[^$\n]{1,400}?)(?<=\S)\$(?![\w$]))RE"          // $ … $
        // the backslashes lost on the way: [ … ] and ( … ) around something that is plainly LaTeX
        R"RE(|(?:(?<=\n)|^)[ \t]*\[[ \t]*\n(?<d4>(?:(?!\n[ \t]*\n).)+?)\n[ \t]*\][ \t]*(?=\n|$))RE"
        R"RE(|(?:(?<=\n)|^)[ \t]*\[ (?<d5>[^\n]*(?:\\[a-zA-Z]|[\^_=])[^\n]*) \][ \t]*(?=\n|$))RE"
        R"RE(|(?<![\w\\}])\((?<i3>(?:[^()\n]|\([^()\n]*\))*\\[a-zA-Z]+(?:[^()\n]|\([^()\n]*\))*)\))RE",
        Re::DotMatchesEverythingOption);
    return re;
}

static bool isDollarFormula(const QString &s) {
    static const Re sign(R"([\\^_={}+*/<>])"), money(R"(^\d[\d.,]*( \w+)*$)"), word(R"([A-Za-z]{4,} [A-Za-z]{3,})");
    if (money.match(s).hasMatch()) return false;
    if (s.contains(sign)) return s.contains('\\') || !s.contains(word);
    return s.size() <= 3;
}

static const Re &tableRule() {
    static const Re re(R"(^\s*\|?\s*:?-{1,}:?\s*(\|\s*:?-{1,}:?\s*)*\|?\s*$)");
    return re;
}
static const Re &listItem() {
    static const Re re(R"(^(\s*)(?:([-*+•])|(\d{1,3})[.)])\s+(.*)$)");
    return re;
}

static bool tabTable(const QStringList &lines, qsizetype i) {
    const qsizetype n = lines[i].count('\t');
    return n > 0 && i + 1 < lines.size() && lines[i + 1].count('\t') == n && !lines[i].trimmed().isEmpty();
}

bool looksLike(const QString &text) {
    static const Re mark(R"RE((^|\n)#{1,6} \S|\*\*\S[^\n]*?\*\*|(^|\n)\s*(```|~~~)|(^|\n)> \S|(^|\n)\s*- \[[ xX]\] )RE");
    if (mark.match(text).hasMatch()) return true;
    auto it = formulas().globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        if (m.captured("i2").isEmpty() || isDollarFormula(m.captured("i2"))) return true;
    }
    const QStringList lines = text.split('\n');
    int items = 0;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (i && lines[i].contains('|') && lines[i].contains('-') && lines[i - 1].contains('|') && tableRule().match(lines[i]).hasMatch()) return true;
        if (tabTable(lines, i)) return true;
        items += listItem().match(lines[i]).hasMatch();
    }
    return items >= 2;
}

static QString esc(const QString &s) { return s.toHtmlEscaped(); }

/// The direction to write on a line: Arabic sentences that open with a Latin word still run from the right.
static QString dirOf(const QString &s) {
    int ar = 0, latin = 0;
    QChar::Script first = QChar::Script_Common;
    bool aside = false;
    for (QChar c : s) {
        if (c.unicode() == kOpen) aside = true;
        if (c.unicode() == kShut) aside = false;
        if (aside || !c.isLetter() || c.unicode() >= 0xE000) continue;
        const bool a = c.script() == QChar::Script_Arabic;
        ++(a ? ar : latin);
        if (first == QChar::Script_Common) first = a ? QChar::Script_Arabic : QChar::Script_Latin;
    }
    return first == QChar::Script_Latin && ar * 2 >= latin && ar > 0 ? "rtl" : "auto";
}

class Writer {
public:
    QString write(QString text) {
        text.remove('\r');
        text.replace(QChar(0x2028), '\n').replace(QChar(0x2029), '\n');
        setAside(text);
        lines = text.split('\n');
        for (i = 0; i < lines.size(); ++i) line();
        closeLists();
        // no empty lines at either end
        static const Re ends("^(<div dir=\"auto\"><br></div>)+|(<div dir=\"auto\"><br></div>)+$");
        return out.remove(ends);
    }

private:
    QStringList aside, lines;
    QString out;
    qsizetype i = 0;
    struct Level { qsizetype indent; QString tag; };
    QList<Level> open;
    bool afterText = false; // an empty line here parts two paragraphs

    QString keep(const QString &html) {
        aside << html;
        return QChar(kOpen) + QString::number(aside.size() - 1) + QChar(kShut);
    }

    static QString entities(QString s) {
        static const Re num("&#(x[0-9a-fA-F]+|[0-9]+);");
        for (auto m = num.match(s); m.hasMatch(); m = num.match(s)) {
            const QString e = m.captured(1);
            const uint c = e.startsWith('x') ? e.mid(1).toUInt(nullptr, 16) : e.toUInt();
            const char32_t u = c && c <= 0x10FFFF ? char32_t(c) : U' ';
            s.replace(m.capturedStart(), m.capturedLength(), u == U'&' ? QString("&amp;") : QString::fromUcs4(&u, 1));
        }
        return s.replace("&nbsp;", QString(QChar(0xA0))).replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&amp;", "&");
    }

    void setAside(QString &text) {
        auto swap = [&](const Re &re, auto fn) {
            QString done;
            qsizetype last = 0;
            auto it = re.globalMatch(text);
            while (it.hasNext()) {
                const auto m = it.next();
                done += text.mid(last, m.capturedStart() - last) + fn(m);
                last = m.capturedEnd();
            }
            text = done + text.mid(last);
        };
        static const Re fence(R"RE((^|\n)([ \t]*)(```+|~~~+)([^\n]*)\n(.*?)(?:\n[ \t]*\3[ \t]*(?=\n|$)|$))RE", Re::DotMatchesEverythingOption);
        swap(fence, [&](const QRegularExpressionMatch &m) { 
            static const Re first("[\\w+#-]+");
            const QString language = code::known(first.match(m.captured(4)).captured());
            return m.captured(1) + '\n' + keep("<pre dir=\"ltr\"" + (language.isEmpty() ? QString() : " data-id=\"-lg-" + language + '"') + '>' + esc(m.captured(5)) + "</pre>") + '\n';
        });
        static const Re code("`([^`\\n]+)`");
        swap(code, [&](const QRegularExpressionMatch &m) { return keep("<code>" + esc(m.captured(1)) + "</code>"); });
        text = entities(text);
        swap(formulas(), [&](const QRegularExpressionMatch &m) {
            const QString dollar = m.captured("i2");
            if (!dollar.isEmpty() && !isDollarFormula(dollar)) return m.captured();
            QString in = m.captured("i1") + dollar + m.captured("i3"), own = m.captured("d1") + m.captured("d2") + m.captured("d3") + m.captured("d4") + m.captured("d5");
            if (!own.isEmpty()) return '\n' + keep("\\[" + esc(own.simplified()) + "\\]") + '\n';
            return keep("\\(" + esc(in.simplified()) + "\\)");
        });
    }

    bool isAside(const QString &l, const char *start) const {
        const QString t = l.trimmed();
        if (t.size() < 3 || t[0].unicode() != kOpen || t.indexOf(QChar(kShut)) != t.size() - 1) return false;
        return aside.value(t.mid(1, t.size() - 2).toInt()).startsWith(QLatin1String(start));
    }

    QString inlined(QString s) {
        static const Re escaped(R"(\\([\\*_#~`|\[\]{}()!<>.+-]))");
        for (auto m = escaped.match(s); m.hasMatch(); m = escaped.match(s, m.capturedStart() + 1))
            s.replace(m.capturedStart(), 2, QChar(ushort(kEscaped + m.captured(1)[0].unicode())));
        static const Re image(R"(!\[([^\]\n]*)\]\([^)\s]+\))");
        s.replace(image, "\\1");
        static const Re link(R"(\[([^\]\n]+)\]\((https?://[^)\s]+)(?: "[^"]*")?\))");
        for (auto m = link.match(s); m.hasMatch(); m = link.match(s)) {
            const QString a = keep("<a href=\"" + esc(m.captured(2)) + "\">"), z = keep("</a>");
            s.replace(m.capturedStart(), m.capturedLength(), a + m.captured(1) + z);
        }
        static const Re bare(R"((?<![\w"/])https?://[^\s<>"\x{E000}]+[^\s<>".,;:!?)\]\x{E000}*'])");
        for (auto m = bare.match(s); m.hasMatch(); m = bare.match(s))
            s.replace(m.capturedStart(), m.capturedLength(), keep("<a href=\"" + esc(m.captured()) + "\">" + esc(m.captured()) + "</a>"));
        s = esc(s);
        static const Re both(R"(\*\*\*(\S(?:.*?\S)?)\*\*\*)"), bold(R"(\*\*(.+?)\*\*)"), bold2(R"((?<!\w)__(\S(?:.*?\S)?)__(?!\w))"),
            strike(R"(~~(\S(?:.*?\S)?)~~)"), it(R"((?<![\*\w])\*(?=\S)([^*]+?)(?<=\S)\*(?![\*\w]))"), it2(R"((?<!\w)_(?=\S)([^_]+?)(?<=\S)_(?!\w))"),
            br("&lt;br\\s*/?&gt;", Re::CaseInsensitiveOption), tags("&lt;(/?)(b|i|u|s|sub|sup|strong|em)&gt;", Re::CaseInsensitiveOption);
        s.replace(both, "<b><i>\\1</i></b>").replace(bold, "<b>\\1</b>").replace(bold2, "<b>\\1</b>").replace(strike, "<s>\\1</s>");
        s.replace(it, "<i>\\1</i>").replace(it2, "<i>\\1</i>").replace(br, "<br>").replace(tags, "<\\1\\2>");
        return back(s);
    }

    /// What was set aside, in its place again.
    QString back(const QString &s) const {
        QString r;
        for (qsizetype k = 0; k < s.size(); ++k) {
            const ushort c = s[k].unicode();
            if (c == kOpen) {
                const qsizetype z = s.indexOf(QChar(kShut), k);
                if (z < 0) break;
                r += back(aside.value(s.mid(k + 1, z - k - 1).toInt()));
                k = z;
            } else if (c >= kEscaped && c < kEscaped + 128) r += esc(QString(QChar(ushort(c - kEscaped))));
            else r += s[k];
        }
        return r;
    }

    void closeLists(qsizetype to = 0) {
        while (open.size() > to) out += "</" + open.takeLast().tag + '>';
    }

    void block(const QString &tag, const QString &text) {
        out += '<' + tag + " dir=\"" + dirOf(text) + "\">" + inlined(text) + "</" + tag + '>';
    }

    static QStringList cells(QString row) {
        row = row.trimmed();
        if (row.startsWith('|')) row.remove(0, 1);
        if (row.endsWith('|') && !row.endsWith("\\|")) row.chop(1);
        QStringList list;
        QString one;
        for (qsizetype k = 0; k < row.size(); ++k) {
            if (row[k] == '\\' && k + 1 < row.size() && row[k + 1] == '|') { one += "\\|"; ++k; }
            else if (row[k] == '|') { list << one.trimmed(); one.clear(); }
            else one += row[k];
        }
        return list << one.trimmed();
    }

    void table(const QList<QStringList> &rows, const QStringList &align, bool head) {
        closeLists();
        QString all;
        int ar = 0, latin = 0;
        for (const QStringList &r : rows) all += r.join(' ');
        for (QChar c : std::as_const(all))
            if (c.isLetter() && c.unicode() < 0xE000) ++(c.script() == QChar::Script_Arabic ? ar : latin);
        out += ar > latin || (ar > 0 && dirOf(rows.first().join(' ')) == "rtl") || (ar * 2 > latin && rows.first().first().contains(Re("\\p{Arabic}")))
                   ? "<table dir=\"rtl\"><tbody>" : "<table><tbody>";
        qsizetype cols = 0;
        for (const QStringList &r : rows) cols = std::max(cols, r.size());
        for (qsizetype r = 0; r < rows.size(); ++r) {
            const QString tag = head && r == 0 ? "th" : "td";
            out += "<tr>";
            for (qsizetype c = 0; c < cols; ++c) {
                const QString a = align.value(c), text = rows[r].value(c);
                out += '<' + tag + (dirOf(text) == "rtl" ? " dir=\"rtl\"" : "") + (a.isEmpty() ? QString() : " style=\"text-align:" + a + '"') + '>'
                       + inlined(text) + "</" + tag + '>';
            }
            out += "</tr>";
        }
        out += "</tbody></table>";
        afterText = false;
    }

    void line() {
        const QString l = lines[i], t = l.trimmed();
        if (t.isEmpty()) {
            // an empty line shows only between two paragraphs
            qsizetype next = i + 1;
            while (next < lines.size() && lines[next].trimmed().isEmpty()) ++next;
            if (next >= lines.size()) return;
            const bool item = listItem().match(lines[next]).hasMatch();
            static const Re special(R"(^\s*(#{1,6} |> |([-*_])( *\2){2,}\s*$))");
            if (!open.isEmpty() && (item || lines[next].startsWith("  ") || isAside(lines[next], "\\["))) { i = next - 1; return; }
            closeLists();
            if (afterText && !item && !lines[next].contains(special) && !isAside(lines[next], "\\[") && !isAside(lines[next], "<pre")
                && !(next + 1 < lines.size() && lines[next].contains('|') && tableRule().match(lines[next + 1]).hasMatch()))
                out += "<div dir=\"auto\"><br></div>";
            i = next - 1;
            return;
        }
        if (isAside(l, "<pre")) { closeLists(); out += back(t); afterText = false; return; }
        if (isAside(l, "\\[")) {
            if (!open.isEmpty() && out.endsWith("</li>")) { out.chop(5); out += "<br>" + back(t) + "</li>"; return; } // stays with its item
            closeLists();
            out += "<div dir=\"ltr\">" + back(t) + "</div>";
            afterText = false;
            return;
        }
        static const Re heading(R"(^\s{0,3}(#{1,6})\s+(.*?)\s*#*\s*$)"), rule(R"(^\s*([-*_])(\s*\1){2,}\s*$)"), quote(R"(^\s*>\s?(.*)$)"),
            wrapped(R"(^\*\*(.*)\*\*$)");
        if (const auto m = heading.match(l); m.hasMatch()) {
            closeLists();
            QString text = m.captured(2);
            if (const auto w = wrapped.match(text); w.hasMatch() && !w.captured(1).contains("**")) text = w.captured(1);
            else text.remove("**");
            block(QString("h%1").arg(std::min<qsizetype>(3, m.capturedLength(1))), text);
            afterText = false;
            return;
        }
        if (l.contains('|') && i + 1 < lines.size() && lines[i + 1].contains('-') && (lines[i + 1].contains('|') || cells(l).size() == 1)
            && tableRule().match(lines[i + 1]).hasMatch()) {
            QStringList align;
            for (const QString &a : cells(lines[i + 1]))
                align << (a.startsWith(':') && a.endsWith(':') ? "center" : a.endsWith(':') ? "right" : "");
            QList<QStringList> rows{cells(l)};
            for (i += 2; i < lines.size() && lines[i].contains('|') && !lines[i].trimmed().isEmpty(); ++i) rows << cells(lines[i]);
            --i;
            table(rows, align, true);
            return;
        }
        if (tabTable(lines, i)) {
            const qsizetype n = l.count('\t');
            QList<QStringList> rows;
            for (; i < lines.size() && lines[i].count('\t') == n; ++i) rows << lines[i].split('\t');
            --i;
            table(rows, {}, false);
            return;
        }
        if (rule.match(l).hasMatch()) { closeLists(); out += "<hr>"; afterText = false; return; }
        if (const auto m = quote.match(l); m.hasMatch()) {
            closeLists();
            QString text = m.captured(1);
            while (i + 1 < lines.size() && quote.match(lines[i + 1]).hasMatch()) text += '\n' + quote.match(lines[++i]).captured(1);
            out += "<blockquote dir=\"" + dirOf(text) + "\">" + inlined(text).replace('\n', "<br>") + "</blockquote>";
            afterText = false;
            return;
        }
        if (const auto m = listItem().match(l); m.hasMatch()) {
            const QString tag = m.captured(3).isEmpty() ? "ul" : "ol";
            QString text = m.captured(4);
            const qsizetype indent = QString(m.captured(1)).replace('\t', "    ").size();
            while (!open.isEmpty() && indent < open.last().indent) closeLists(open.size() - 1);
            if (!open.isEmpty() && indent <= open.last().indent + 1 && open.last().tag != tag) closeLists(open.size() - 1);
            if (open.isEmpty() || indent > open.last().indent + 1) {
                if (open.isEmpty() && tag == "ol" && m.captured(3).toInt() > 1) { // its number would be lost: it stays as words
                    block("div", t);
                    afterText = true;
                    return;
                }
                if (open.size() < 6) { out += '<' + tag + " dir=\"auto\">"; open << Level{indent, tag}; }
            }
            static const Re todo(R"(^\[([ xX])\]\s+)");
            QString box;
            if (const auto b = todo.match(text); b.hasMatch()) {
                box = QString("<span class=\"todo\" contenteditable=\"false\" data-on=\"%1\"></span> ").arg(b.captured(1) == " " ? 0 : 1);
                text = text.mid(b.capturedLength());
            }
            if (!box.isEmpty()) { // a box takes the place of the bullet
                closeLists();
                out += "<div dir=\"" + dirOf(text) + "\">" + box + inlined(text) + "</div>";
            } else {
                out += "<li dir=\"" + dirOf(text) + "\">" + inlined(text) + "</li>";
            }
            afterText = false;
            return;
        }
        if (!open.isEmpty() && l.startsWith("  ") && out.endsWith("</li>")) { // the rest of an item
            out.chop(5);
            out += "<br>" + inlined(t) + "</li>";
            return;
        }
        closeLists();
        block("div", t);
        afterText = true;
    }
};

QString toHtml(const QString &text) { return Writer().write(text); }

QString plainToHtml(const QString &text) {
    static const Re url(R"((https?://[^\s<>"]+[^\s<>".,;:!?)\]']))");
    QString html;
    for (QString l : QString(text).remove('\r').split('\n')) {
        if (l.trimmed().isEmpty()) { html += "<div dir=\"auto\"><br></div>"; continue; }
        QString line;
        qsizetype last = 0;
        auto it = url.globalMatch(l);
        while (it.hasNext()) {
            const auto m = it.next();
            line += esc(l.mid(last, m.capturedStart() - last)) + "<a href=\"" + esc(m.captured()) + "\">" + esc(m.captured()) + "</a>";
            last = m.capturedEnd();
        }
        html += "<div dir=\"" + dirOf(l) + "\">" + line + esc(l.mid(last)) + "</div>";
    }
    return html;
}

} // namespace sn::md
