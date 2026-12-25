#include "tex.h"
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QHash>
#include <QPainter>
#include <QPainterPathStroker>
#include <QRegularExpression>
#include <cmath>
#include <vector>

namespace sn::tex {

namespace {

struct Box {
    QPainterPath glyphs, rules;
    double w = 0, a = 0, d = 0; // width, above the baseline, below it

    void put(const Box &b, double x, double y) {
        if (!b.glyphs.isEmpty()) glyphs.addPath(b.glyphs.translated(x, y));
        if (!b.rules.isEmpty()) rules.addPath(b.rules.translated(x, y));
    }
};

enum Cls { Ord, Op, Bin, Rel, Open, Close, Punct, Inner, Space };

struct Atom {
    Box box;
    Cls cls = Ord;
    bool limits = false; // scripts go above and below
    bool letter = false; // a single character
    double lean = 0;     // how far it leans out of its width
};
using Atoms = std::vector<Atom>;

struct St {
    double base = 18;
    int level = 0; // 0 display, 1 text, 2 script, 3 script of a script
    QString face;  // "", rm, bf, bb, cal, frak, sf, it
    double size() const { return base * (level < 2 ? 1.0 : level == 2 ? 0.72 : 0.56); }
    St script() const { St s = *this; s.level = std::max(2, std::min(3, level + 1)); return s; }
    St part() const { St s = *this; s.level = std::min(3, level + 1); return s; }
};

// ---------------------------------------------------------------- letters

const QString &mathFamily() {
    static const QString family = [] {
        for (const char *f : {"Cambria Math", "STIX Two Math", "Latin Modern Math", "XITS Math", "DejaVu Math TeX Gyre", "DejaVu Serif"})
            if (QFontDatabase::hasFamily(f)) return QString(f);
        return QString("serif");
    }();
    return family;
}

const QString &textFamily() {
    static const QString family = QFontDatabase::hasFamily("Cambria") ? QString("Cambria") : mathFamily();
    return family;
}

bool hasArabic(const QString &s) {
    for (QChar c : s) if (c.script() == QChar::Script_Arabic) return true;
    return false;
}

constexpr double kEm = 100; // shapes are kept at this size and scaled

/// Text as a shape. `kind`: m = maths symbols, r = upright, i = italic, b = bold.
Box glyphs(const QString &s, double size, char kind) {
    struct Kept { QPainterPath path; double advance; QRectF box; };
    static QHash<QString, Kept> cache;
    const QString key = QChar(kind) + s;
    auto it = cache.constFind(key);
    if (it == cache.constEnd()) {
        QFont f(hasArabic(s) ? QStringLiteral("IBM Plex Sans Arabic") : kind == 'm' ? mathFamily() : textFamily());
        f.setPixelSize(int(kEm));
        f.setHintingPreference(QFont::PreferNoHinting);
        f.setItalic(kind == 'i');
        f.setBold(kind == 'b');
        Kept k;
        k.path.addText(0, 0, f, s);
        k.path.setFillRule(Qt::WindingFill);
        k.advance = QFontMetricsF(f).horizontalAdvance(s);
        k.box = k.path.boundingRect();
        if (cache.size() > 1500) cache.clear();
        it = cache.insert(key, k);
    }
    const double z = size / kEm;
    Box b;
    b.glyphs = QTransform::fromScale(z, z).map(it->path);
    b.w = it->advance * z;
    b.a = std::max(0.0, -it->box.top() * z);
    b.d = std::max(0.0, it->box.bottom() * z);
    return b;
}

bool inMathFont(char32_t c) {
    static QHash<char32_t, bool> known;
    auto it = known.constFind(c);
    if (it != known.constEnd()) return *it;
    QFont f(mathFamily());
    f.setPixelSize(int(kEm));
    return *known.insert(c, QFontMetricsF(f).inFontUcs4(c));
}

/// A letter in one of the mathematical alphabets.
char32_t styled(char32_t c, const QString &face) {
    const bool up = c >= 'A' && c <= 'Z', low = c >= 'a' && c <= 'z', digit = c >= '0' && c <= '9';
    auto other = [&](std::initializer_list<std::pair<char32_t, char32_t>> l) -> char32_t {
        for (const auto &p : l) if (p.first == c) return p.second;
        return 0;
    };
    if (face == "bf") {
        if (up) return 0x1D400 + (c - 'A');
        if (low) return 0x1D41A + (c - 'a');
        if (digit) return 0x1D7CE + (c - '0');
        if (c >= 0x3B1 && c <= 0x3C9) return 0x1D6C2 + (c - 0x3B1);
        return c;
    }
    if (face == "bb") {
        if (char32_t o = other({{'C', 0x2102}, {'H', 0x210D}, {'N', 0x2115}, {'P', 0x2119}, {'Q', 0x211A}, {'R', 0x211D}, {'Z', 0x2124}})) return o;
        return up ? 0x1D538 + (c - 'A') : low ? 0x1D552 + (c - 'a') : digit ? 0x1D7D8 + (c - '0') : c;
    }
    if (face == "cal") {
        if (char32_t o = other({{'B', 0x212C}, {'E', 0x2130}, {'F', 0x2131}, {'H', 0x210B}, {'I', 0x2110}, {'L', 0x2112}, {'M', 0x2133}, {'R', 0x211B}})) return o;
        return up ? 0x1D49C + (c - 'A') : c;
    }
    if (face == "frak") {
        if (char32_t o = other({{'C', 0x212D}, {'H', 0x210C}, {'I', 0x2111}, {'R', 0x211C}, {'Z', 0x2128}})) return o;
        return up ? 0x1D504 + (c - 'A') : low ? 0x1D51E + (c - 'a') : c;
    }
    if (face == "sf") return up ? 0x1D5A0 + (c - 'A') : low ? 0x1D5BA + (c - 'a') : digit ? 0x1D7E2 + (c - '0') : c;
    if (face == "rm") return c;
    if (c == 'h') return 0x210E;
    if (up) return 0x1D434 + (c - 'A');
    if (low) return 0x1D44E + (c - 'a');
    if (c >= 0x3B1 && c <= 0x3C9) return 0x1D6FC + (c - 0x3B1);
    if (c == 0x3D5) return 0x1D719;
    if (c == 0x3F5) return 0x1D716;
    if (c == 0x3D1) return 0x1D717;
    return c;
}

Atom letter(char32_t c, const St &st, Cls cls = Ord) {
    const char32_t s = styled(c, st.face);
    Atom a;
    const char32_t use = inMathFont(s) ? s : c;
    a.box = glyphs(QString::fromUcs4(&use, 1), st.size(), s != c && use == c ? (st.face == "bf" ? 'b' : st.face.isEmpty() ? 'i' : 'm') : 'm');
    const double right = a.box.glyphs.boundingRect().right();
    a.lean = std::max(0.0, right - a.box.w);
    a.box.w += a.lean;
    a.cls = cls;
    a.letter = true;
    return a;
}

double axis(double size) { // the height of the minus sign, on which everything is centred
    static const double at = [] {
        const Box m = glyphs(QString(QChar(0x2212)), kEm, 'm');
        return -m.glyphs.boundingRect().center().y() / kEm;
    }();
    return at * size;
}
double rule(double size) { return std::max(0.6, size * 0.055); }

QPainterPath stroke(const QPainterPath &p, double width, Qt::PenJoinStyle join = Qt::MiterJoin) {
    QPainterPathStroker s;
    s.setWidth(width);
    s.setJoinStyle(join);
    s.setCapStyle(Qt::FlatCap);
    QPainterPath out = s.createStroke(p);
    out.setFillRule(Qt::WindingFill);
    return out;
}

// ---------------------------------------------------------------- brackets

/// A bracket `height` tall, centred on the axis.
Box bracket(QString c, double height, double size) {
    Box b;
    if (c.isEmpty() || c == ".") { b.w = size * 0.12; return b; }
    const double mid = -axis(size);
    const Box plain = glyphs(c, size, 'm');
    const QRectF r = plain.glyphs.boundingRect();
    if (height <= r.height() * 1.12) {
        b = plain;
        const double shift = mid - r.center().y();
        b.glyphs.translate(0, shift);
        b.a = std::max(0.0, plain.a - shift);
        b.d = std::max(0.0, plain.d + shift);
        return b;
    }
    const double t = rule(size) * 1.15, y0 = mid - height / 2, y1 = mid + height / 2, pad = size * 0.07;
    b.a = -y0;
    b.d = y1;
    QPainterPath p;
    const QChar k = c[0];
    if (k == '(' || k == ')') {
        const double w = std::min(size * 0.55, size * 0.26 + height * 0.055), in = t * 1.9;
        p.moveTo(w, y0);
        p.cubicTo(-w * 0.28, y0 + height * 0.3, -w * 0.28, y1 - height * 0.3, w, y1);
        p.cubicTo(-w * 0.28 + in, y1 - height * 0.3, -w * 0.28 + in, y0 + height * 0.3, w, y0);
        p.closeSubpath();
        b.rules = k == '(' ? p : QTransform(-1, 0, 0, 1, w, 0).map(p);
        b.rules.translate(pad, 0);
        b.w = w + 2 * pad;
    } else if (k == '{' || k == '}') {
        const double w = size * 0.42, q = std::min(size * 0.45, height / 4), m = w / 2;
        p.moveTo(w, y0 + t / 2);
        p.cubicTo(m, y0 + t / 2, m, y0 + q * 0.5, m, y0 + q);
        p.lineTo(m, mid - q);
        p.cubicTo(m, mid - q * 0.4, m * 0.6, mid, 0, mid);
        p.cubicTo(m * 0.6, mid, m, mid + q * 0.4, m, mid + q);
        p.lineTo(m, y1 - q);
        p.cubicTo(m, y1 - q * 0.5, m, y1 - t / 2, w, y1 - t / 2);
        const QPainterPath s = stroke(p, t * 1.15, Qt::RoundJoin);
        b.rules = k == '{' ? s : QTransform(-1, 0, 0, 1, w, 0).map(s);
        b.rules.translate(pad, 0);
        b.w = w + 2 * pad;
    } else if (QString::fromUtf8("[]⌊⌋⌈⌉").contains(k)) {
        const double w = size * 0.26;
        const bool left = k == '[' || k == QChar(0x230A) || k == QChar(0x2308);
        const bool top = k == '[' || k == ']' || k == QChar(0x2308) || k == QChar(0x2309);
        const bool bottom = k == '[' || k == ']' || k == QChar(0x230A) || k == QChar(0x230B);
        p.moveTo(top ? w : t / 2, y0 + t / 2);
        p.lineTo(t / 2, y0 + t / 2);
        p.lineTo(t / 2, y1 - t / 2);
        p.lineTo(bottom ? w : t / 2, y1 - t / 2);
        const QPainterPath s = stroke(p, t);
        b.rules = left ? s : QTransform(-1, 0, 0, 1, w, 0).map(s);
        b.rules.translate(pad, 0);
        b.w = w + 2 * pad;
    } else if (k == QChar(0x27E8) || k == QChar(0x27E9)) {
        const double w = std::min(size * 0.5, size * 0.25 + height * 0.05);
        p.moveTo(w, y0);
        p.lineTo(t / 2, mid);
        p.lineTo(w, y1);
        const QPainterPath s = stroke(p, t);
        b.rules = k == QChar(0x27E8) ? s : QTransform(-1, 0, 0, 1, w, 0).map(s);
        b.rules.translate(pad, 0);
        b.w = w + 2 * pad;
    } else if (k == '|' || k == QChar(0x2016) || k == QChar(0x2223)) {
        b.rules.addRect(pad, y0, t, height);
        b.w = 2 * pad + t;
        if (k == QChar(0x2016)) { b.rules.addRect(pad + t * 3.2, y0, t, height); b.w += t * 3.2; }
    } else { // arrows and slashes: the letter made larger
        const double z = height / std::max(1.0, r.height());
        b.glyphs = QTransform::fromScale(std::min(z, 1.6), z).map(plain.glyphs);
        b.glyphs.translate(0, mid - b.glyphs.boundingRect().center().y());
        b.w = plain.w * std::min(z, 1.6);
    }
    return b;
}

// ---------------------------------------------------------------- names

struct Symbol { char32_t c; Cls cls; };

const QHash<QString, Symbol> &symbols() {
    static const QHash<QString, Symbol> table = [] {
        QHash<QString, Symbol> m;
        auto add = [&m](Cls cls, const char *list) {
            const QStringList parts = QString::fromUtf8(list).split(' ', Qt::SkipEmptyParts);
            for (int i = 0; i + 1 < parts.size(); i += 2) m.insert(parts[i], {parts[i + 1].toUcs4().value(0), cls});
        };
        add(Ord, "alpha α beta β gamma γ delta δ epsilon ϵ varepsilon ε zeta ζ eta η theta θ vartheta ϑ iota ι kappa κ lambda λ mu μ nu ν "
                 "xi ξ omicron ο pi π varpi ϖ rho ρ varrho ϱ sigma σ varsigma ς tau τ upsilon υ phi ϕ varphi φ chi χ psi ψ omega ω "
                 "Gamma Γ Delta Δ Theta Θ Lambda Λ Xi Ξ Pi Π Sigma Σ Upsilon Υ Phi Φ Psi Ψ Omega Ω "
                 "infty ∞ partial ∂ nabla ∇ hbar ℏ ell ℓ Re ℜ Im ℑ aleph ℵ emptyset ∅ varnothing ∅ forall ∀ exists ∃ nexists ∄ neg ¬ lnot ¬ "
                 "prime ′ angle ∠ measuredangle ∡ triangle △ square □ Box □ blacksquare ■ diamond ⋄ dagger † ddagger ‡ checkmark ✓ degree ° "
                 "top ⊤ bot ⊥ flat ♭ sharp ♯ natural ♮ clubsuit ♣ diamondsuit ♢ heartsuit ♡ spadesuit ♠ imath ı jmath ȷ wp ℘ mho ℧ "
                 "ldots … dots … dotsc … dotso … cdots ⋯ dotsb ⋯ dotsm ⋯ vdots ⋮ ddots ⋱ pounds £ S § P ¶ copyright © star ⋆ "
                 "lbrack [ rbrack ] backslash \\ vert | Vert ‖ | ‖ % % $ $ # # & & _ _ euro €");
        add(Bin, "pm ± mp ∓ times × div ÷ cdot ⋅ ast ∗ circ ∘ bullet • cap ∩ cup ∪ setminus ∖ smallsetminus ∖ land ∧ wedge ∧ lor ∨ vee ∨ "
                 "oplus ⊕ ominus ⊖ otimes ⊗ oslash ⊘ odot ⊙ uplus ⊎ sqcap ⊓ sqcup ⊔ amalg ⨿ wr ≀ ltimes ⋉ rtimes ⋊ bmod ∣");
        add(Rel, "leq ≤ le ≤ leqslant ⩽ geq ≥ ge ≥ geqslant ⩾ neq ≠ ne ≠ approx ≈ approxeq ≊ sim ∼ simeq ≃ cong ≅ equiv ≡ propto ∝ ll ≪ gg ≫ "
                 "lt < gt > in ∈ notin ∉ ni ∋ subset ⊂ supset ⊃ subseteq ⊆ supseteq ⊇ subsetneq ⊊ nsubseteq ⊈ sqsubseteq ⊑ perp ⟂ parallel ∥ "
                 "nparallel ∦ mid ∣ nmid ∤ models ⊨ vdash ⊢ dashv ⊣ prec ≺ succ ≻ preceq ⪯ succeq ⪰ asymp ≍ doteq ≐ triangleq ≜ coloneqq ≔ "
                 "to → rightarrow → gets ← leftarrow ← leftrightarrow ↔ Rightarrow ⇒ implies ⟹ impliedby ⟸ Leftarrow ⇐ Leftrightarrow ⇔ iff ⟺ "
                 "longrightarrow ⟶ longleftarrow ⟵ longleftrightarrow ⟷ Longrightarrow ⟹ Longleftarrow ⟸ Longleftrightarrow ⟺ mapsto ↦ "
                 "longmapsto ⟼ hookrightarrow ↪ hookleftarrow ↩ uparrow ↑ downarrow ↓ updownarrow ↕ Uparrow ⇑ Downarrow ⇓ nearrow ↗ searrow ↘ "
                 "swarrow ↙ nwarrow ↖ rightharpoonup ⇀ leftharpoonup ↼ rightleftharpoons ⇌ leftrightharpoons ⇋ therefore ∴ because ∵ "
                 "leadsto ⇝ rightsquigarrow ⇝ nrightarrow ↛ nleftarrow ↚ lesssim ≲ gtrsim ≳ vartriangle △ colon :");
        add(Open, "langle ⟨ lfloor ⌊ lceil ⌈ lbrace { { { lvert | lVert ‖ lparen (");
        add(Close, "rangle ⟩ rfloor ⌋ rceil ⌉ rbrace } } } rvert | rVert ‖ rparen )");
        add(Op, "sum ∑ prod ∏ coprod ∐ int ∫ iint ∬ iiint ∭ oint ∮ oiint ∯ bigcup ⋃ bigcap ⋂ bigoplus ⨁ bigotimes ⨂ bigodot ⨀ bigvee ⋁ "
                "bigwedge ⋀ biguplus ⨄ bigsqcup ⨆ smallint ∫");
        return m;
    }();
    return table;
}

Cls classOf(char32_t c) {
    static const QHash<char32_t, Cls> table = [] {
        QHash<char32_t, Cls> m;
        for (const Symbol &s : symbols()) if (s.cls != Ord) m.insert(s.c, s.cls);
        for (char32_t c : U"+-*") if (c) m.insert(c, Bin);
        for (char32_t c : U"=<>:") if (c) m.insert(c, Rel);
        for (char32_t c : U"([") if (c) m.insert(c, Open);
        for (char32_t c : U")]") if (c) m.insert(c, Close);
        for (char32_t c : U",;،؛") if (c) m.insert(c, Punct);
        for (char32_t c : {U'|', U'‖', U'/', U'\\'}) m.insert(c, Ord);
        m.insert(U'∣', Rel);
        return m;
    }();
    return table.value(c, Ord);
}

bool isFunction(const QString &n, bool *limits) {
    static const QSet<QString> plain{"sin", "cos", "tan", "cot", "sec", "csc", "arcsin", "arccos", "arctan", "arccot", "sinh", "cosh", "tanh",
                                     "coth", "sech", "csch", "ln", "log", "lg", "exp", "arg", "deg", "dim", "hom", "ker"};
    static const QSet<QString> over{"lim", "max", "min", "sup", "inf", "det", "gcd", "Pr", "limsup", "liminf", "argmax", "argmin"};
    *limits = over.contains(n);
    return *limits || plain.contains(n);
}

// ---------------------------------------------------------------- reading and laying out, in one pass

class Reader {
public:
    explicit Reader(const QString &s) : t(s) {}

    Box all(const St &st) { return table({}, st, true); }

private:
    const QString t;
    qsizetype i = 0;
    int depth = 0;

    bool end() const { return i >= t.size(); }
    void blanks() { while (!end() && t[i].isSpace()) ++i; }
    bool at(const char *s) const { return QStringView(t).mid(i).startsWith(QLatin1String(s)); }
    /// The name after a backslash at the cursor, without moving.
    QString name(qsizetype *after = nullptr) const {
        if (end() || t[i] != '\\') return {};
        qsizetype k = i + 1;
        if (k >= t.size()) { if (after) *after = k; return QString(""); }
        if (t[k].isLetter() && t[k].unicode() < 128) { while (k < t.size() && t[k].isLetter() && t[k].unicode() < 128) ++k; }
        else ++k;
        if (after) *after = k;
        return t.mid(i + 1, k - i - 1);
    }
    bool take(const char *command) {
        qsizetype after;
        blanks();
        if (name(&after) != QLatin1String(command)) return false;
        i = after;
        return true;
    }
    /// The text of a {group}, as it is.
    QString raw() {
        blanks();
        if (end()) return {};
        if (t[i] != '{') {
            if (t[i] == '\\') { qsizetype after; const QString n = name(&after); i = after; return '\\' + n; }
            return t.mid(i++, 1);
        }
        int open = 0;
        const qsizetype from = ++i;
        for (; i < t.size(); ++i) {
            if (t[i] == '\\') { ++i; continue; }
            if (t[i] == '{') ++open;
            else if (t[i] == '}' && open-- == 0) break;
        }
        const QString s = t.mid(from, std::max<qsizetype>(0, std::min(i, t.size()) - from));
        i = std::min(i + 1, t.size());
        return s;
    }
    QString option() { // [ … ]
        blanks();
        if (end() || t[i] != '[') return {};
        const qsizetype close = t.indexOf(']', i);
        if (close < 0) return {};
        const QString s = t.mid(i + 1, close - i - 1);
        i = close + 1;
        return s;
    }
    static Box sub(const QString &s, const St &st, int depth) {
        Reader r(s);
        r.depth = depth + 1;
        return r.all(st);
    }

    /// One argument: a group or a single token.
    Box arg(const St &st) {
        blanks();
        if (end()) return {};
        if (t[i] == '{') return group(st);
        Atoms one;
        St s = st;
        if (stops()) return {};
        token(one, s);
        return join(one, st);
    }
    Box group(const St &st) {
        ++i; // {
        const Box b = join(list(st), st);
        if (!end() && t[i] == '}') ++i;
        return b;
    }
    QString bracketName() {
        blanks();
        if (end()) return ".";
        if (t[i] == '\\') {
            qsizetype after;
            const QString n = name(&after);
            i = after;
            const auto it = symbols().constFind(n);
            if (it == symbols().constEnd()) return ".";
            const char32_t c = it->c == U'∣' ? U'|' : it->c;
            return QString::fromUcs4(&c, 1);
        }
        const QChar c = t[i++];
        return c == '<' ? QString(QChar(0x27E8)) : c == '>' ? QString(QChar(0x27E9)) : QString(c);
    }

    /// True where a list ends: the end of a group, cell, row or bracket pair.
    bool stops() const {
        if (end()) return true;
        if (t[i] == '}' || t[i] == '&') return true;
        if (t[i] != '\\') return false;
        const QString n = name();
        return n == "\\" || n == "end" || n == "right" || n == "middle" || n == "cr" || n == "newline";
    }

    Atoms list(St st) {
        Atoms out;
        if (++depth > 60) { i = t.size(); --depth; return out; }
        for (blanks(); !stops(); blanks()) {
            token(out, st);
            if (out.empty()) continue;
            scripts(out, st);
        }
        --depth;
        return out;
    }

    /// Everything hung on the last atom: primes, powers, indices.
    void scripts(Atoms &out, const St &st) {
        Box sup, sub;
        bool hasSup = false, hasSub = false;
        for (;;) {
            blanks();
            if (end()) break;
            if (take("limits")) { out.back().limits = true; continue; }
            if (take("nolimits")) { out.back().limits = false; continue; }
            const QChar c = t[i];
            if (c == '\'' || c == QChar(0x2019) || c == QChar(0x2032)) {
                ++i;
                const Box p = glyphs(QString(QChar(0x2032)), st.script().size(), 'm');
                Box b = sup;
                const double low = st.size() * 0.26; // the sign is drawn high already
                b.put(p, sup.w, low);
                b.w = sup.w + p.w;
                b.a = std::max(sup.a, p.a - low);
                b.d = std::max(sup.d, p.d);
                sup = b;
                hasSup = true;
            } else if (c == '^' || c == '_') {
                ++i;
                const Box a = arg(st.script());
                Box &to = c == '^' ? sup : sub;
                Box b = to;
                b.put(a, to.w, 0);
                b.w = to.w + a.w;
                b.a = std::max(to.a, a.a);
                b.d = std::max(to.d, a.d);
                to = b;
                (c == '^' ? hasSup : hasSub) = true;
            } else break;
        }
        if (!hasSup && !hasSub) return;
        Atom &n = out.back();
        const double size = st.size(), t0 = rule(size);
        Box b;
        if (n.limits && st.level == 0) {
            const double w = std::max({n.box.w, sup.w, sub.w}), gap = size * 0.14;
            b.w = w;
            b.a = n.box.a;
            b.d = n.box.d;
            b.put(n.box, (w - n.box.w) / 2, 0);
            if (hasSup) {
                const double y = -(n.box.a + gap + sup.d);
                b.put(sup, (w - sup.w) / 2 + n.lean / 2, y);
                b.a = -y + sup.a;
            }
            if (hasSub) {
                const double y = n.box.d + gap + sub.a;
                b.put(sub, (w - sub.w) / 2 - n.lean / 2, y);
                b.d = y + sub.d;
            }
        } else {
            const double x = size * 0.45; // height of an x
            double up = std::max({size * (st.level == 0 ? 0.42 : 0.37), n.letter ? 0.0 : n.box.a - size * 0.3, sup.d + x * 0.28});
            double down = std::max({size * (hasSup ? 0.24 : 0.16), n.letter ? 0.0 : n.box.d + size * 0.05, sub.a - x * 0.8});
            if (hasSup && hasSub) {
                const double gap = (up - sup.d) - (sub.a - down);
                if (gap < 3 * t0) down += 3 * t0 - gap;
            }
            b = n.box;
            const double subX = n.box.w - n.lean, end = size * 0.05;
            if (hasSup) { b.put(sup, n.box.w + size * 0.03, -up); b.a = std::max(b.a, up + sup.a); }
            if (hasSub) { b.put(sub, subX + size * 0.02, down); b.d = std::max(b.d, down + sub.d); }
            b.w = std::max(hasSup ? n.box.w + sup.w : 0.0, hasSub ? subX + sub.w : 0.0) + end;
        }
        n.box = b;
        n.letter = false;
        n.lean = 0;
    }

    /// Atoms side by side with the spaces TeX puts between them.
    static Box join(const Atoms &atoms, const St &st, bool afterSomething = false) {
        Box b;
        const double mu = st.size() / 18;
        Cls prev = afterSomething ? Ord : Space;
        for (size_t k = 0; k < atoms.size(); ++k) {
            const Atom &a = atoms[k];
            Cls c = a.cls;
            if (c == Space) { b.w = std::max(0.0, b.w + a.box.w); continue; }
            if (c == Bin) {
                const bool lone = prev == Space || prev == Bin || prev == Op || prev == Rel || prev == Open || prev == Punct;
                size_t n = k + 1;
                while (n < atoms.size() && atoms[n].cls == Space) ++n;
                const bool last = n < atoms.size() && (atoms[n].cls == Rel || atoms[n].cls == Close || atoms[n].cls == Punct);
                if (lone || last) c = Ord;
            }
            double gap = 0;
            if (prev != Space) {
                const bool small = st.level >= 2;
                if (prev == Rel || c == Rel) gap = prev == c || c == Close || c == Punct || prev == Open ? 0 : small ? 0 : 5;
                else if (prev == Bin || c == Bin) gap = small ? 0 : 4;
                else if (prev == Op) gap = c == Open || c == Close || c == Punct ? 0 : 3;
                else if (c == Op) gap = prev == Open ? 0 : 3;
                else if (prev == Punct) gap = small ? 0 : 3;
                else if (prev == Inner) gap = small || c == Close ? 0 : 3;
                else if (c == Inner) gap = small || prev == Open ? 0 : 3;
            }
            b.w += gap * mu;
            b.put(a.box, b.w, 0);
            b.w += a.box.w;
            b.a = std::max(b.a, a.box.a);
            b.d = std::max(b.d, a.box.d);
            prev = c;
        }
        return b;
    }

    static Atom made(const Box &b, Cls cls = Ord) { Atom a; a.box = b; a.cls = cls; return a; }
    static Atom space(double w) { Atom a; a.box.w = w; a.cls = Space; return a; }

    static Atom words(const QString &s, const St &st, char kind = 'r', Cls cls = Ord) {
        // the spaces at the ends count too
        Atom a = made(glyphs(s, st.size(), kind), cls);
        return a;
    }

    static Box fraction(const Box &n, const Box &d, const St &st, bool line = true) {
        const double size = st.size(), t0 = line ? rule(size) : 0, ax = axis(size), gap = size * (st.level == 0 ? 0.17 : 0.09);
        const double up = std::max(ax + t0 / 2 + gap + n.d, size * (st.level == 0 ? 0.62 : 0.36));
        const double down = std::max(gap + t0 / 2 + d.a - ax, size * (st.level == 0 ? 0.62 : 0.3));
        const double w = std::max(n.w, d.w) + size * 0.16, side = size * 0.06;
        Box b;
        b.w = w + 2 * side;
        b.put(n, side + (w - n.w) / 2, -up);
        b.put(d, side + (w - d.w) / 2, down);
        if (line) b.rules.addRect(side, -ax - t0 / 2, w, t0);
        b.a = up + n.a;
        b.d = down + d.d;
        return b;
    }

    static Box root(const Box &in, const Box &index, const St &st) {
        const double size = st.size(), t0 = rule(size), gap = size * (st.level == 0 ? 0.14 : 0.1);
        const double top = -(std::max(in.a, size * 0.5) + gap + t0 / 2), bottom = std::max(in.d, size * 0.05) + size * 0.04, h = bottom - top;
        const double sign = size * 0.62, x0 = std::max(0.0, index.w - size * 0.22), hook = bottom - std::min(h * 0.55, size * 0.62);
        Box b;
        QPainterPath thin, thick;
        thin.moveTo(x0, hook + size * 0.07);
        thin.lineTo(x0 + size * 0.14, hook);
        thick.moveTo(x0 + size * 0.13, hook);
        thick.lineTo(x0 + size * 0.33, bottom);
        QPainterPath up;
        up.moveTo(x0 + size * 0.32, bottom);
        up.lineTo(x0 + sign, top);
        up.lineTo(x0 + sign + in.w + size * 0.1, top);
        b.rules.addPath(stroke(thin, t0));
        b.rules.addPath(stroke(thick, t0 * 1.9));
        b.rules.addPath(stroke(up, t0, Qt::BevelJoin));
        b.rules.setFillRule(Qt::WindingFill);
        b.put(in, x0 + sign + size * 0.04, 0);
        b.a = -top + t0 / 2;
        b.d = bottom;
        if (index.w > 0) {
            const double y = hook - size * 0.1 - index.d;
            b.put(index, 0, y);
            b.a = std::max(b.a, -y + index.a);
        }
        b.w = x0 + sign + in.w + size * 0.14;
        return b;
    }

    /// A mark over (or under) something: hat, bar, arrow, brace.
    static Box marked(const Box &in, double lean, const QString &what, const St &st) {
        const double size = st.size(), t0 = rule(size), gap = size * 0.09;
        Box b = in;
        const bool below = what.startsWith("under");
        const bool wide = what.startsWith("wide") || what.startsWith("over") || below;
        const double span = wide ? std::max(in.w, size * 0.4) : size * 0.42;
        const double mid = in.w / 2 + (wide ? 0 : lean / 2);
        const double x0 = mid - span / 2, x1 = mid + span / 2;
        const double y = below ? in.d + gap : -(std::max(in.a, wide ? 0.0 : size * 0.4) + gap);
        QPainterPath p;
        double h = t0;
        if (what == "bar" || what == "overline" || what == "underline") {
            b.rules.addRect(x0, below ? y : y - t0, span, t0);
        } else if (what == "hat" || what == "widehat") {
            h = size * 0.16;
            p.moveTo(x0, y);
            p.lineTo(mid, y - h);
            p.lineTo(x1, y);
            b.rules.addPath(stroke(p, t0));
        } else if (what == "check") {
            h = size * 0.16;
            p.moveTo(x0, y - h);
            p.lineTo(mid, y);
            p.lineTo(x1, y - h);
            b.rules.addPath(stroke(p, t0));
        } else if (what == "tilde" || what == "widetilde") {
            h = size * 0.14;
            p.moveTo(x0, y);
            p.cubicTo(x0 + span * 0.3, y - h * 1.8, x1 - span * 0.3, y + h * 0.8, x1, y - h);
            b.rules.addPath(stroke(p, t0));
        } else if (what == "dot" || what == "ddot" || what == "dddot") {
            h = size * 0.12;
            const int n = what == "dot" ? 1 : what == "ddot" ? 2 : 3;
            for (int k = 0; k < n; ++k) b.rules.addEllipse(QPointF(mid + (k - (n - 1) / 2.0) * size * 0.2, y - h / 2), h / 2, h / 2);
        } else if (what == "vec" || what.endsWith("arrow")) {
            h = size * 0.17;
            const double m = below ? y + h / 2 : y - h / 2;
            p.moveTo(x0, m);
            p.lineTo(x1, m);
            if (!what.contains("left") || what.contains("leftright")) {
                p.moveTo(x1 - h * 0.8, m - h / 2);
                p.lineTo(x1, m);
                p.lineTo(x1 - h * 0.8, m + h / 2);
            }
            if (what.contains("left")) {
                p.moveTo(x0 + h * 0.8, m - h / 2);
                p.lineTo(x0, m);
                p.lineTo(x0 + h * 0.8, m + h / 2);
            }
            b.rules.addPath(stroke(p, t0));
        } else { // overbrace, underbrace
            h = size * 0.3;
            const double s = below ? 1 : -1, e = std::min(size * 0.3, span / 4), y1 = y + s * h / 2;
            p.moveTo(x0, y);
            p.cubicTo(x0, y1, x0 + e * 0.4, y1, x0 + e, y1);
            p.lineTo(mid - e, y1);
            p.cubicTo(mid - e * 0.4, y1, mid, y1, mid, y + s * h);
            p.cubicTo(mid, y1, mid + e * 0.4, y1, mid + e, y1);
            p.lineTo(x1 - e, y1);
            p.cubicTo(x1 - e * 0.4, y1, x1, y1, x1, y);
            b.rules.addPath(stroke(p, t0 * 1.2, Qt::RoundJoin));
        }
        b.rules.setFillRule(Qt::WindingFill);
        if (below) b.d = in.d + gap + h;
        else b.a = -y + h;
        b.w = std::max(in.w, wide ? x1 : in.w);
        return b;
    }

    static Box framed(const Box &in, const St &st) {
        const double pad = st.size() * 0.32, t0 = rule(st.size());
        Box b;
        b.w = in.w + 2 * (pad + t0);
        b.a = in.a + pad + t0;
        b.d = in.d + pad + t0;
        b.put(in, pad + t0, 0);
        const QRectF o(0, -b.a, b.w, b.a + b.d);
        b.rules.addRect(QRectF(o.left(), o.top(), o.width(), t0));
        b.rules.addRect(QRectF(o.left(), o.bottom() - t0, o.width(), t0));
        b.rules.addRect(QRectF(o.left(), o.top() + t0, t0, o.height() - 2 * t0));
        b.rules.addRect(QRectF(o.right() - t0, o.top() + t0, t0, o.height() - 2 * t0));
        return b;
    }

    static Box stacked(const Box &base, const Box &over, const Box &under, const St &st) {
        const double gap = st.size() * 0.12, w = std::max({base.w, over.w, under.w});
        Box b;
        b.w = w;
        b.a = base.a;
        b.d = base.d;
        b.put(base, (w - base.w) / 2, 0);
        if (over.w > 0) { b.put(over, (w - over.w) / 2, -(base.a + gap + over.d)); b.a = base.a + gap + over.d + over.a; }
        if (under.w > 0) { b.put(under, (w - under.w) / 2, base.d + gap + under.a); b.d = base.d + gap + under.a + under.d; }
        return b;
    }

    /// Rows and columns up to \end{env}; with `whole`, everything there is.
    Box table(const QString &env, const St &st, bool whole = false) {
        const QString kind = QString(env).remove('*');
        QString spec;
        if (kind == "array" || kind == "tabular") { option(); spec = raw(); }
        else if (kind.startsWith("alignat") || kind == "alignedat") raw();
        else if (kind == "aligned" || kind == "gathered") { if (!end() && t[i] == '[') option(); }
        const bool aligned = whole || kind.startsWith("align") || kind == "split" || kind == "eqnarray" || kind == "flalign";
        const bool gathered = kind.startsWith("gather") || kind == "multline" || kind == "equation" || kind == "math" || kind == "displaymath";
        const bool matrix = kind.endsWith("matrix") || kind == "array" || kind == "tabular";
        St in = st;
        if (kind == "smallmatrix") in.level = 2;
        else if (matrix || kind == "cases") in.level = std::max(1, st.level);
        else if (!whole && in.level == 1) in.level = 0;

        std::vector<std::vector<Box>> rows(1);
        std::vector<double> extra(1, 0.0);
        std::vector<int> lines; // rows with a line above them
        const double size = in.size();
        for (;;) {
            blanks();
            while (take("hline") || take("midrule") || take("toprule") || take("bottomrule")) { lines.push_back(int(rows.size()) - 1); blanks(); }
            const qsizetype from = i;
            const Atoms cell = list(in);
            rows.back().push_back(join(cell, in, aligned && rows.back().size() % 2 == 1));
            if (end()) break;
            if (t[i] == '&') { ++i; continue; }
            qsizetype after;
            const QString n = name(&after);
            if (n == "\\" || n == "cr" || n == "newline") {
                i = after;
                if (!end() && t[i] == '*') ++i;
                double more = 0;
                if (!end() && t[i] == '[') { // a height, unless it is a bracket of the formula
                    static const QRegularExpression len(R"(^\[\s*(-?[\d.]+)\s*(pt|em|ex|mm|cm|px)\s*\])");
                    const auto m = len.match(t.mid(i, 24));
                    if (m.hasMatch()) {
                        const double v = m.captured(1).toDouble();
                        const QString u = m.captured(2);
                        more = u == "em" ? v * size : u == "ex" ? v * size * 0.45 : u == "mm" ? v * 3.8 : u == "cm" ? v * 38 : v * 1.33;
                        i += m.capturedLength();
                    }
                }
                extra.back() = more;
                rows.emplace_back();
                extra.push_back(0);
                if (rows.size() > 500) i = t.size();
                continue;
            }
            if (n == "end") {
                if (!whole) { i = after; raw(); break; }
                i = after;
                raw();
            } else if (whole) { // something without its partner: passed over
                i = n.isNull() ? i + 1 : after;
            } else if (i == from || !n.isEmpty() || t[i] == '}') {
                break; // closed by what is around it
            }
        }
        // an empty last row is only the end of the one before
        if (rows.size() > 1 && rows.back().size() == 1 && rows.back()[0].w == 0) rows.pop_back();
        if (rows.size() == 1 && rows[0].size() == 1 && (whole || gathered)) return rows[0][0];

        size_t cols = 0;
        for (const auto &r : rows) cols = std::max(cols, r.size());
        std::vector<double> width(cols, 0.0);
        for (const auto &r : rows)
            for (size_t c = 0; c < r.size(); ++c) width[c] = std::max(width[c], r[c].w);
        QString place; // l, c or r for each column
        std::vector<int> bars; // lines before these columns
        for (QChar c : std::as_const(spec)) {
            if (c == 'l' || c == 'c' || c == 'r') place += c;
            else if (c == '|') bars.push_back(int(place.size()));
        }
        while (place.size() < qsizetype(cols)) place += aligned ? (place.size() % 2 ? 'l' : 'r') : kind == "cases" ? 'l' : 'c';
        // several lines without a sign to line up on: from the left
        if (whole && cols == 1) place = "l";
        auto before = [&](size_t c) { // the room before a column
            if (c == 0) return 0.0;
            if (aligned) return c % 2 ? 0.0 : size * 1.6;
            return kind == "cases" ? size : kind == "smallmatrix" ? size * 0.4 : size * 0.9;
        };
        const double side = bars.empty() ? 0 : size * 0.4;
        std::vector<double> x(cols + 1, 0.0);
        double w = side;
        for (size_t c = 0; c < cols; ++c) { w += before(c); x[c] = w; w += width[c]; }
        w += side;
        const double gap = matrix ? size * 0.12 : kind == "cases" ? size * 0.16 : size * 0.38;
        std::vector<double> base(rows.size()), top(rows.size() + 1);
        double y = 0;
        for (size_t r = 0; r < rows.size(); ++r) {
            double a = size * 0.72, d = size * 0.24;
            for (const Box &b : rows[r]) { a = std::max(a, b.a); d = std::max(d, b.d); }
            top[r] = y;
            y += a;
            base[r] = y;
            y += d + (r + 1 < rows.size() ? gap + extra[r] : 0);
        }
        top[rows.size()] = y + gap;
        const double lift = y / 2 + axis(st.size()); // centred on the axis
        Box b;
        b.w = w;
        b.a = lift;
        b.d = y - lift;
        for (size_t r = 0; r < rows.size(); ++r)
            for (size_t c = 0; c < rows[r].size(); ++c) {
                const double free = width[c] - rows[r][c].w;
                b.put(rows[r][c], x[c] + (place[qsizetype(c)] == 'l' ? 0 : place[qsizetype(c)] == 'r' ? free : free / 2), base[r] - lift);
            }
        const double t0 = rule(size);
        for (int c : bars) {
            const double at = c == 0 ? 0 : c >= int(cols) ? w - t0 : x[size_t(c)] - before(size_t(c)) / 2;
            b.rules.addRect(at, -lift - gap / 2, t0, y + gap);
        }
        for (int r : lines) b.rules.addRect(0, std::min(y, top[size_t(std::min<int>(r, int(rows.size())))] - gap / 2) - lift, w, t0);
        const QString shut = kind == "pmatrix" ? "()" : kind == "bmatrix" ? "[]" : kind == "Bmatrix" ? "{}" : kind == "vmatrix" ? "||"
                           : kind == "Vmatrix" ? QString::fromUtf8("‖‖") : kind == "cases" ? "{." : QString();
        return shut.isEmpty() ? b : inside(b, shut.left(1), shut.mid(1), st);
    }

    static Box inside(const Box &in, const QString &left, const QString &right, const St &st) {
        const double size = st.size(), ax = axis(size), reach = std::max(in.a - ax, in.d + ax);
        const double h = std::max(reach * 2 * 0.95, reach * 2 - size * 0.35);
        const Box l = bracket(left, h, size), r = bracket(right, h, size);
        Box b;
        b.put(l, 0, 0);
        b.put(in, l.w, 0);
        b.put(r, l.w + in.w, 0);
        b.w = l.w + in.w + r.w;
        b.a = std::max({in.a, l.a, r.a});
        b.d = std::max({in.d, l.d, r.d});
        return b;
    }

    void token(Atoms &out, St &st) {
        const QChar c = t[i];
        if (c == '{') { out.push_back(made(group(st))); return; }
        if (c == '^' || c == '_' || c == '\'') { out.push_back(made({})); return; } // the scripts of nothing
        if (c == '~') { ++i; out.push_back(space(st.size() * 0.28)); return; }
        if (c == '$') { ++i; return; }
        if (c != '\\') {
            // words written straight into the formula, in Arabic for example, keep their letters joined
            if (c.script() == QChar::Script_Arabic && c.isLetter()) {
                qsizetype k = i;
                while (k < t.size() && (t[k].script() == QChar::Script_Arabic || t[k].isMark() || t[k] == ' ')) ++k;
                out.push_back(words(t.mid(i, k - i).trimmed(), st));
                i = k;
                return;
            }
            char32_t u = c.unicode();
            int len = 1;
            if (c.isHighSurrogate() && i + 1 < t.size()) { u = QChar::surrogateToUcs4(c, t[i + 1]); len = 2; }
            i += len;
            const Cls cls = classOf(u);
            if (u == '-') u = 0x2212;
            else if (u == '*') u = 0x2217;
            if (cls == Op) { out.push_back(big(u, st)); return; }
            out.push_back(letter(u, st, cls));
            return;
        }
        qsizetype after;
        const QString n = name(&after);
        i = after;
        command(n, out, st);
    }

    static Atom big(char32_t u, const St &st) {
        const bool integral = (u >= 0x222B && u <= 0x2230);
        St s = st;
        s.face = "rm";
        Atom a;
        const double z = st.level == 0 ? (integral ? 1.75 : 1.45) : integral ? 1.2 : 1.05;
        a.box = glyphs(QString::fromUcs4(&u, 1), st.size() * z, 'm');
        const QRectF r = a.box.glyphs.boundingRect();
        const double shift = -axis(st.size()) - r.center().y();
        a.box.glyphs.translate(0, shift);
        a.box.a = std::max(0.0, -(r.top() + shift));
        a.box.d = std::max(0.0, r.bottom() + shift);
        a.lean = integral ? std::max(0.0, r.width() * 0.3) : 0;
        a.box.w = std::max(a.box.w, r.right());
        a.cls = Op;
        a.limits = !integral;
        return a;
    }

    void command(const QString &n, Atoms &out, St &st) {
        const double size = st.size();
        auto push = [&](const Box &b, Cls cls = Ord) { out.push_back(made(b, cls)); };
        auto faced = [&](const char *f) { St s = st; s.face = f; return s; };

        if (n == "frac" || n == "dfrac" || n == "tfrac" || n == "cfrac") {
            St s = st;
            if (n == "dfrac" || n == "cfrac") s.level = 0;
            if (n == "tfrac") s.level = std::max(1, s.level);
            const St p = n == "cfrac" ? s : s.part();
            const Box a = arg(p), b = arg(p);
            push(fraction(a, b, s), Inner);
        } else if (n == "over" || n == "choose" || n == "atop") { // everything before it, over everything after it
            const Box a = join(out, st), b = join(list(st), st);
            out.clear();
            const Box f = fraction(a, b, st, n == "over");
            push(n == "choose" ? inside(f, "(", ")", st) : f, Inner);
        } else if (n == "binom" || n == "dbinom" || n == "tbinom") {
            const Box a = arg(st.part()), b = arg(st.part());
            push(inside(fraction(a, b, st, false), "(", ")", st));
        } else if (n == "sqrt") {
            const QString index = option();
            St s = st;
            s.level = 3;
            const Box in = arg(st);
            push(root(in, index.isEmpty() ? Box() : sub(index, s, depth), st));
        } else if (n == "boxed" || n == "fbox") {
            St s = st;
            push(framed(arg(s), st));
        } else if (n == "left") {
            const QString l = bracketName();
            Box in = join(list(st), st);
            QStringList mids;
            std::vector<Box> parts{in};
            while (take("middle")) { mids << bracketName(); parts.push_back(join(list(st), st)); }
            const QString r = take("right") ? bracketName() : QString(".");
            if (!mids.isEmpty()) {
                double a = 0, d = 0;
                for (const Box &b : parts) { a = std::max(a, b.a); d = std::max(d, b.d); }
                const double ax = axis(size), h = std::max(a - ax, d + ax) * 2;
                Box all;
                for (size_t k = 0; k < parts.size(); ++k) {
                    if (k) { const Box m = bracket(mids[qsizetype(k) - 1], h, size); all.put(m, all.w + size * 0.12, 0); all.w += m.w + size * 0.24; }
                    all.put(parts[k], all.w, 0);
                    all.w += parts[k].w;
                }
                all.a = a;
                all.d = d;
                in = all;
            }
            push(inside(in, l, r, st), Inner);
        } else if (n == "right" || n == "middle") {
            bracketName();
        } else if (static const QRegularExpression bigs("^(big|Big|bigg|Bigg)([lrm]?)$"); bigs.match(n).hasMatch()) {
            const auto m = bigs.match(n);
            const QString z = m.captured(1), d = bracketName();
            const double h = size * (z == "big" ? 1.25 : z == "Big" ? 1.75 : z == "bigg" ? 2.35 : 2.95);
            const Cls own = d.isEmpty() ? Ord : classOf(d.toUcs4().value(0));
            push(bracket(d, h, size), m.captured(2) == "l" ? Open : m.captured(2) == "r" ? Close : m.captured(2) == "m" ? Rel : own);
        } else if (n == "begin") {
            const QString env = raw();
            push(table(env, st), Inner);
        } else if (n == "text" || n == "textrm" || n == "mbox" || n == "textnormal" || n == "textup" || n == "textsf" || n == "texttt" || n == "hbox") {
            out.push_back(words(raw().remove('$').replace("\\ ", " "), st));
        } else if (n == "textbf") {
            out.push_back(words(raw().remove('$'), st, 'b'));
        } else if (n == "textit" || n == "emph") {
            out.push_back(words(raw().remove('$'), st, 'i'));
        } else if (n == "operatorname" || n == "operatornamewithlimits") {
            const bool star = !end() && t[i] == '*';
            if (star) ++i;
            Atom a = words(raw().remove("\\,").remove('\\'), st, 'r', Op);
            a.limits = star || n != "operatorname";
            out.push_back(a);
        } else if (n == "mathrm" || n == "rm" || n == "mathbf" || n == "bf" || n == "mathit" || n == "mathbb" || n == "Bbb" || n == "mathcal"
                   || n == "mathscr" || n == "mathfrak" || n == "mathsf" || n == "boldsymbol" || n == "bm" || n == "mathtt" || n == "mathnormal") {
            const char *f = n == "mathbb" || n == "Bbb" ? "bb" : n == "mathcal" || n == "mathscr" ? "cal" : n == "mathfrak" ? "frak"
                          : n == "mathsf" ? "sf" : n == "mathbf" || n == "bf" || n == "boldsymbol" || n == "bm" ? "bf"
                          : n == "mathit" || n == "mathnormal" ? "" : "rm";
            if (n == "rm" || n == "bf") st.face = f; // from here on
            else push(arg(faced(f)));
        } else if (n == "displaystyle") st.level = 0;
        else if (n == "textstyle") st.level = 1;
        else if (n == "scriptstyle") st.level = 2;
        else if (n == "scriptscriptstyle") st.level = 3;
        else if (n == "hat" || n == "widehat" || n == "bar" || n == "overline" || n == "underline" || n == "vec" || n == "dot" || n == "ddot"
                 || n == "dddot" || n == "tilde" || n == "widetilde" || n == "check" || n == "overrightarrow" || n == "overleftarrow"
                 || n == "overleftrightarrow" || n == "overbrace" || n == "underbrace" || n == "underrightarrow") {
            double lean = 0;
            blanks();
            const qsizetype from = i;
            const Box in = arg(st);
            const QString what = t.mid(from, i - from).remove('{').remove('}').trimmed();
            if (what.size() == 1 && what[0].isLetter()) lean = letter(what[0].unicode(), st).lean + size * 0.1;
            Atom a = made(marked(in, lean, n, st));
            if (n.endsWith("brace")) { a.cls = Op; a.limits = true; }
            out.push_back(a);
        } else if (n == "overset" || n == "stackrel") {
            const Box o = arg(st.script()), b = arg(st);
            push(stacked(b, o, {}, st), Rel);
        } else if (n == "underset") {
            const Box u = arg(st.script()), b = arg(st);
            push(stacked(b, {}, u, st), Rel);
        } else if (n == "xrightarrow" || n == "xleftarrow" || n == "xRightarrow") {
            const QString under = option();
            const Box o = arg(st.script()), u = under.isEmpty() ? Box() : sub(under, st.script(), depth);
            const double w = std::max({o.w, u.w, size}) + size * 0.6, h = size * 0.2, y = -axis(size);
            Box line;
            QPainterPath p;
            p.moveTo(0, y);
            p.lineTo(w, y);
            const double e = n == "xleftarrow" ? 0 : w, s = n == "xleftarrow" ? 1 : -1;
            p.moveTo(e + s * h, y - h / 1.6);
            p.lineTo(e, y);
            p.lineTo(e + s * h, y + h / 1.6);
            line.rules = stroke(p, rule(size));
            line.w = w;
            line.a = -y + h / 2;
            line.d = std::max(0.0, y + h / 2);
            push(stacked(line, o, u, st), Rel);
        } else if (n == "cancel" || n == "bcancel" || n == "xcancel" || n == "not") {
            Box b = arg(st);
            QPainterPath p;
            if (n == "not") { p.moveTo(b.w * 0.25, b.d + size * 0.1); p.lineTo(b.w * 0.75, -b.a - size * 0.1); }
            if (n == "cancel" || n == "xcancel") { p.moveTo(0, b.d); p.lineTo(b.w, -b.a); }
            if (n == "bcancel" || n == "xcancel") { p.moveTo(0, -b.a); p.lineTo(b.w, b.d); }
            b.rules.addPath(stroke(p, rule(size)));
            push(b, n == "not" ? Rel : Ord);
        } else if (n == "phantom" || n == "hphantom" || n == "vphantom") {
            Box b = arg(st);
            b.glyphs = b.rules = {};
            if (n == "hphantom") b.a = b.d = 0;
            if (n == "vphantom") b.w = 0;
            push(b);
        } else if (n == "substack") {
            St s = st;
            Reader r("\\begin{gathered}" + raw() + "\\end{gathered}");
            r.depth = depth + 1;
            Atoms one;
            s.level = std::max(2, st.level);
            r.i = 6; // past \begin
            r.command("begin", one, s);
            push(join(one, s));
        } else if (n == "color") {
            raw();
        } else if (n == "textcolor" || n == "colorbox") {
            raw();
            push(arg(st));
        } else if (n == "tag") {
            const bool star = !end() && t[i] == '*';
            if (star) ++i;
            out.push_back(space(size * 2));
            out.push_back(words(star ? raw() : '(' + raw() + ')', st));
        } else if (n == "label" || n == "hspace" || n == "vspace" || n == "mspace") {
            if (!end() && t[i] == '*') ++i;
            raw();
        } else if (n == "pmod") {
            out.push_back(space(size * 0.4));
            const Box b = arg(st);
            out.push_back(words("(mod ", st, 'r', Open));
            push(b);
            out.push_back(words(")", st, 'r', Close));
        } else if (n == "bmod" || n == "mod") {
            out.push_back(words("mod", st, 'r', Bin));
        } else if (n == "nonumber" || n == "notag" || n == "limits" || n == "nolimits" || n == "hline" || n == "centering" || n == "normalsize"
                   || n == "large" || n == "Large" || n == "small" || n.isEmpty()) {
            // nothing to show
        } else if (n == "quad") out.push_back(space(size));
        else if (n == "qquad") out.push_back(space(size * 2));
        else if (n == ",") out.push_back(space(size * 3 / 18));
        else if (n == ":" || n == ">") out.push_back(space(size * 4 / 18));
        else if (n == ";") out.push_back(space(size * 5 / 18));
        else if (n == "!") out.push_back(space(-size * 3 / 18));
        else if (n == " " || n == "\n" || n == "\t") out.push_back(space(size * 0.28));
        else if (bool over = false; isFunction(n, &over)) {
            QString shown = n;
            if (n == "limsup" || n == "liminf") shown.insert(3, ' ');
            if (n == "argmax" || n == "argmin") shown.insert(3, ' ');
            Atom a = words(shown, st, 'r', Op);
            a.limits = over;
            out.push_back(a);
        } else if (const auto it = symbols().constFind(n); it != symbols().constEnd()) {
            if (it->cls == Op) { out.push_back(big(it->c, st)); return; }
            St s = st;
            if (it->cls != Ord) s.face = "rm";
            out.push_back(letter(it->c, s, it->cls));
        } else {
            out.push_back(words('\\' + n, st)); // not known: shown as it was written
        }
    }
};

} // namespace

QString tidy(const QString &tex) {
    static const QRegularExpression twice(R"RE((?<!\\)\\\\(?=(?:frac|dfrac|tfrac|sqrt|cos|sin|tan|ln|log|exp|begin|end|left|right|cdot|times|text|boxed|int|sum|prod|lim|infty|partial|pi|alpha|beta|theta|lambda|omega|quad|mathbf|mathrm|big|Big|hat|vec|bar)(?![a-z])))RE");
    QString s = tex.trimmed();
    s.replace(twice, "\\");
    return s;
}

const Formula &layout(const QString &tex, double size, bool display) {
    static QHash<QString, Formula> cache;
    const QString key = QString::number(size, 'f', 1) + (display ? 'd' : 't') + tex;
    auto it = cache.constFind(key);
    if (it != cache.constEnd()) return *it;
    St st;
    st.base = size;
    st.level = display ? 0 : 1;
    const Box b = Reader(tidy(tex.left(20000))).all(st);
    Formula f;
    f.glyphs = b.glyphs;
    f.rules = b.rules;
    f.glyphs.setFillRule(Qt::WindingFill);
    f.rules.setFillRule(Qt::WindingFill);
    f.width = std::max(b.w, size * 0.3);
    f.ascent = std::max(b.a, size * 0.4);
    f.descent = std::max(0.0, b.d);
    if (cache.size() > 400) cache.clear();
    return *cache.insert(key, f);
}

void paint(QPainter &g, const Formula &f, QPointF at, const QColor &color) {
    g.save();
    g.setRenderHint(QPainter::Antialiasing);
    g.translate(at);
    g.setPen(Qt::NoPen);
    g.fillPath(f.glyphs, color);
    g.fillPath(f.rules, color);
    g.restore();
}

} // namespace sn::tex
