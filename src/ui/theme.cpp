#include "theme.h"
#include "skin.h"
#include "core/library.h"
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMap>
#include <QtEndian>
#include <QFontDatabase>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QSvgRenderer>

namespace sn {

const QList<Palette> &palettes() {
    //  id       name            bg        pane      pane2     rib       line      ink       mute      hov       selb      paper     desk
    static const QList<Palette> p{
        {"light", "Light", 0xffffff, 0xececef, 0xf5f5f7, 0xf6f6f8, 0xd6d6db, 0x1d1d1f, 0x6e6e73, 0xe4e4e8, 0xd9d9df, 0xffffff, 0xe2e2e6, false},
        {"dark", "Dark", 0x050506, 0x0e0e10, 0x121214, 0x0b0b0d, 0x232326, 0xe9e9eb, 0x8e8e94, 0x1c1c1f, 0x262629, 0x101012, 0x050506, true},
        {"black", "Black & grey", 0x000000, 0x1f1f21, 0x262628, 0x2c2c2e, 0x3a3a3c, 0xf2f2f2, 0x9d9da3, 0x38383b, 0x414145, 0x000000, 0x0c0c0d, true},
        {"sepia", "Sepia", 0xf3ebd9, 0xe8dec6, 0xeee5cf, 0xf0e7d3, 0xd6c8a8, 0x3b3227, 0x7c6f5f, 0xe2d6bb, 0xd9cbab, 0xf7f0df, 0xe3d7bb, false},
        {"mist", "Mist", 0xedf0f3, 0xe0e5ea, 0xe6eaee, 0xe9edf1, 0xcdd4dc, 0x27313b, 0x6a7581, 0xd8dee5, 0xcfd7df, 0xf2f4f6, 0xdbe1e7, false},
        {"forest", "Forest", 0x121815, 0x19211d, 0x1d2621, 0x161d19, 0x2b3631, 0xdde5df, 0x8a9991, 0x242e29, 0x2d3933, 0x17201b, 0x0f1411, true},
        {"night", "Night blue", 0x10151f, 0x161e2d, 0x1a2334, 0x141b28, 0x29344a, 0xdce3ee, 0x8590a6, 0x212b3f, 0x29354d, 0x141b28, 0x0c111a, true},
        // the looks with pictures: skin.cpp has their walls, frames and pictures
        {"sakura", "Sakura", 0xf0e6df, 0xe3dfde, 0xf6efea, 0xe9e0db, 0x8a99ad, 0x14202e, 0x46546a, 0xddd0d3, 0xe3bcc8, 0xe8e1db, 0xb9c3cf, false},
        {"washi", "Washi", 0xd9bf9e, 0xc9ab8a, 0xe2cbad, 0xd0b292, 0x7a5d45, 0x1f1510, 0x503828, 0xcfae89, 0xd9a088, 0xc3a686, 0x9c8067, false},
        {"moonlit", "Moonlit shore", 0x0a1a27, 0x081825, 0x10222f, 0x0b1b27, 0x3b4a57, 0xf3dfbe, 0xb0a48e, 0x132a3a, 0x3a2426, 0x071724, 0x04101a, true},
        {"ame", "Rainy street", 0x161819, 0x131517, 0x1e2021, 0x131518, 0x3a3833, 0xf1e2c4, 0xaaa08c, 0x24241f, 0x3a3122, 0x131517, 0x0b0c0d, true},
        {"space", "Space station", 0x0a0e0c, 0x0d120f, 0x141914, 0x0b100d, 0x4a3626, 0xf4e6cf, 0xa89a86, 0x1f2019, 0x33260f, 0x071512, 0x040d0b, true},
        {"cockpit", "Cockpit", 0x120d0a, 0x0d1512, 0x141c18, 0x0d1512, 0x5a4236, 0xf4e2c8, 0xab9a84, 0x1f2722, 0x3a240f, 0x061712, 0x040f0c, true},
        {"observatory", "Observatory", 0x0d0906, 0x120d0a, 0x1a130e, 0x100c0a, 0x4a3322, 0xf7ead2, 0xab9b86, 0x241a12, 0x3a2412, 0x0d0d0c, 0x070605, true},
        {"circuit", "Circuit jungle", 0x0b0e09, 0x0d120d, 0x161b13, 0x0d120d, 0x443f2c, 0xf2ead2, 0xa39d86, 0x20261a, 0x3a3410, 0x0b100f, 0x060908, true},
        {"reactor", "Control room", 0x10130f, 0x121512, 0x1c201b, 0x121512, 0x44483c, 0xeeece0, 0xa3a494, 0x262a22, 0x38330f, 0x0c110f, 0x070a09, true},
        {"autumn", "Autumn", 0x100b0a, 0x120d0c, 0x1d1410, 0x120d0c, 0x4d3020, 0xf9e9d6, 0xb09a86, 0x261a13, 0x40240f, 0x0d0b0d, 0x080607, true},
        {"wood", "Old wood", 0x120b06, 0x1a1109, 0x20150b, 0x130d08, 0x4a321a, 0xf8eed8, 0xb5a184, 0x2a1c0f, 0x40290c, 0x0b0a0a, 0x070504, true},
        {"blackhole", "Black hole", 0x050509, 0x08080f, 0x101019, 0x08080f, 0x2c2c3a, 0xf0f0f6, 0x9c9cae, 0x1b1b27, 0x20202e, 0x06070f, 0x040409, true},
        {"coder", "Night coder", 0x090c11, 0x0b0e14, 0x141822, 0x0b0e14, 0x2c313c, 0xf2efea, 0x9da0aa, 0x1c212c, 0x37200f, 0x0b0d13, 0x07080c, true},
        {"rain", "Rainy night", 0x080e0c, 0x0a110f, 0x131b17, 0x0a110f, 0x26352c, 0xecf1e6, 0x97a598, 0x1a2520, 0x24331a, 0x07100f, 0x040a09, true},
        {"shuttle", "Shuttle", 0x121315, 0x141517, 0x1f2023, 0x141517, 0x3a3b3f, 0xf6f6f7, 0x9c9da2, 0x26272b, 0x2b2c30, 0x0e0f11, 0x08090a, true},
        {"shuttleDark", "Shuttle dark", 0x060607, 0x050506, 0x111113, 0x050506, 0x2e2e31, 0xf6f6f7, 0x98989d, 0x1a1a1d, 0x232326, 0x060607, 0x030303, true},
        {"japan", "Japan", 0xecd5b1, 0xeed9b8, 0xf2e2c6, 0xf0dec0, 0xc9ab80, 0x2a1712, 0x75593f, 0xe4c9a0, 0xe5b49a, 0x10222e, 0xb99c74, false},
        {"japanNight", "Japan night", 0x0c151c, 0x101b24, 0x172530, 0x101b24, 0x33434e, 0xf2e2c8, 0x9fa3a0, 0x1c2c38, 0x3a1d20, 0x0d1a23, 0x081118, true},
    };
    return p;
}

bool isLight(const QColor &c) { return 0.299 * c.redF() + 0.587 * c.greenF() + 0.114 * c.blueF() > 0.55; }

// Arabic letters on both sides of a change of colour are kept joined with the invisible joiners
// (see rich::join). A font without them makes Qt fetch them from another font, which breaks the word
// again, so they are added to the font's character map in memory, pointing at the empty space glyph.
static QByteArray withJoiners(const QByteArray &font) {
    auto u16 = [&](qsizetype at) { return at + 2 <= font.size() ? qFromBigEndian<quint16>(font.constData() + at) : quint16(0); };
    auto u32 = [&](qsizetype at) { return at + 4 <= font.size() ? qFromBigEndian<quint32>(font.constData() + at) : quint32(0); };
    qsizetype record = -1, cmap = 0;
    for (int i = 0, n = u16(4); i < n; ++i)
        if (font.mid(12 + 16 * i, 4) == "cmap") { record = 12 + 16 * i; cmap = u32(record + 8); }
    if (record < 0) return font;
    qsizetype sub = 0;
    for (int i = 0, n = u16(cmap + 2); i < n; ++i) {
        const qsizetype at = cmap + u32(cmap + 8 + 8 * i);
        if (u16(at) == 4) sub = at;
    }
    if (!sub) return font;
    QMap<quint16, quint16> glyphs;
    const int segs = u16(sub + 6) / 2;
    const qsizetype ends = sub + 14, starts = ends + 2 * segs + 2, deltas = starts + 2 * segs, ranges = deltas + 2 * segs;
    for (int i = 0; i < segs; ++i)
        for (int c = u16(starts + 2 * i); c <= u16(ends + 2 * i) && c < 0xFFFF; ++c) {
            const quint16 ro = u16(ranges + 2 * i);
            quint16 g = ro ? u16(ranges + 2 * i + ro + 2 * (c - u16(starts + 2 * i))) : quint16(c);
            if (!ro || g) g = quint16(g + u16(deltas + 2 * i));
            if (g) glyphs.insert(quint16(c), g);
        }
    if (glyphs.contains(0x200D) || !glyphs.contains(0x20)) return font;
    glyphs.insert(0x200C, glyphs.value(0x20));
    glyphs.insert(0x200D, glyphs.value(0x20));

    struct Seg { quint16 start, end, delta; };
    QList<Seg> out;
    for (auto it = glyphs.constBegin(); it != glyphs.constEnd(); ++it) {
        const quint16 delta = quint16(it.value() - it.key());
        if (!out.isEmpty() && out.last().end + 1 == it.key() && out.last().delta == delta) out.last().end = it.key();
        else out << Seg{it.key(), it.key(), delta};
    }
    out << Seg{0xFFFF, 0xFFFF, 1};
    const int length = 16 + 8 * int(out.size());
    if (length > 0xFFFF) return font;
    QByteArray table;
    auto put16 = [&](quint32 v) { table.append(char(v >> 8)); table.append(char(v)); };
    auto put32 = [&](quint32 v) { put16(v >> 16); put16(v & 0xFFFF); };
    put16(0); put16(2);                      // version, two records sharing one map
    put16(0); put16(3); put32(20);
    put16(3); put16(1); put32(20);
    int pow = 1, log = 0;
    while (pow * 2 <= out.size()) { pow *= 2; ++log; }
    put16(4); put16(length); put16(0); put16(int(out.size()) * 2); put16(pow * 2); put16(log); put16(int(out.size() - pow) * 2);
    for (const Seg &s : std::as_const(out)) put16(s.end);
    put16(0);
    for (const Seg &s : std::as_const(out)) put16(s.start);
    for (const Seg &s : std::as_const(out)) put16(s.delta);
    for (int i = 0; i < out.size(); ++i) put16(0);

    QByteArray result = font;
    while (result.size() % 4) result.append('\0');
    const quint32 offset = quint32(result.size()), size = quint32(table.size());
    while (table.size() % 4) table.append('\0');
    quint32 sum = 0;
    for (qsizetype i = 0; i < table.size(); i += 4) sum += qFromBigEndian<quint32>(table.constData() + i);
    result += table;
    qToBigEndian(sum, result.data() + record + 4);
    qToBigEndian(offset, result.data() + record + 8);
    qToBigEndian(size, result.data() + record + 12);
    return result;
}

void loadFonts() {
    for (const QString &dir : {QStringLiteral(":/fonts"), QCoreApplication::applicationDirPath() + "/fonts"}) {
        const QDir d(dir);
        for (const QString &f : d.entryList({"*.ttf", "*.otf"})) {
            QFile file(d.filePath(f));
            if (file.open(QIODevice::ReadOnly)) QFontDatabase::addApplicationFontFromData(withJoiners(file.readAll()));
        }
    }
}

Theme::Theme() : m_prefs(QSettings::IniFormat, QSettings::UserScope, "ShadowNote", "ShadowNote") {}

Theme &Theme::get() {
    static Theme t;
    return t;
}

QString Theme::mode() const { return m_prefs.value("theme/mode", "dark").toString(); }

const Palette &Theme::p() const {
    const QString m = mode();
    for (const Palette &x : palettes())
        if (m == x.id) return x;
    return palettes()[1];
}

QList<QPair<QString, QString>> Theme::accents() {
    return {{"Gold", "#d4a72c"}, {"Lavender", "#a58cf0"}, {"Blue", "#4f8ff7"}, {"Teal", "#2fb5b5"},
            {"Green", "#3fbf7f"}, {"Orange", "#f08c3a"}, {"Red", "#e5534b"}, {"Pink", "#e46fb4"}};
}

const Skin *Theme::skin() const { return Skin::of(mode()); }

static QString accentKey(const QString &look) { return Skin::of(look) ? "theme/accent." + look : QString("theme/accent"); }

QColor Theme::accent(const QString &look) const {
    const Skin *k = Skin::of(look);
    return QColor(m_prefs.value(accentKey(look), k ? k->accent.name() : QString("#d4a72c")).toString());
}
QColor Theme::onAccent() const { return isLight(accent()) ? QColor(0x14, 0x14, 0x16) : QColor(Qt::white); }
QColor Theme::barInk() const {
    const Skin *k = skin();
    return c(k && k->paper ? k->bandInk : p().ink);
}

// a book's letters, with Arabic ones that go with them
static const QStringList &bookLetters() {
    static const QStringList l{"Cambria", "Source Serif 4", "Noto Serif", "Noto Naskh Arabic", "IBM Plex Sans Arabic"};
    return l;
}

QFont Theme::names(int pixels, int weight) const {
    QFont f = qApp->font();
    const Skin *k = skin();
    if (k && k->paper) {
        f.setFamilies(bookLetters());
        ++pixels; // they are smaller at the same size
    }
    f.setPixelSize(pixels);
    // light letters on dark paper look heavier by themselves
    f.setWeight(k && k->paper && p().dark ? QFont::Normal : QFont::Weight(weight));
    return f;
}
void Theme::setMode(const QString &id) { m_prefs.setValue("theme/mode", id); emit changed(); }
void Theme::setAccent(const QString &hex) { m_prefs.setValue(accentKey(mode()), hex); emit changed(); }

QPalette Theme::palette() const {
    const Palette &x = p();
    QPalette q;
    const std::pair<QPalette::ColorRole, QColor> roles[]{
        {QPalette::Window, c(x.bg)}, {QPalette::WindowText, c(x.ink)}, {QPalette::Base, c(x.pane2)},
        {QPalette::AlternateBase, c(x.pane)}, {QPalette::Text, c(x.ink)}, {QPalette::Button, c(x.rib)},
        {QPalette::ButtonText, c(x.ink)}, {QPalette::ToolTipBase, c(x.pane2)}, {QPalette::ToolTipText, c(x.ink)},
        {QPalette::PlaceholderText, c(x.mute)}, {QPalette::Highlight, accent()}, {QPalette::HighlightedText, onAccent()},
        {QPalette::Link, accent()}, {QPalette::Mid, c(x.line)}, {QPalette::Dark, c(x.line)},
        {QPalette::Light, c(x.hov)}, {QPalette::Midlight, c(x.selb)}, {QPalette::Shadow, c(x.line)}};
    for (const auto &r : roles) q.setColor(r.first, r.second);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) q.setColor(QPalette::Disabled, role, c(x.mute));
    return q;
}

QString Theme::styleSheet() const {
    const Palette &x = p();
    auto h = [](QRgb v) { return QColor::fromRgb(v).name(); };
    QString s = QStringLiteral(R"(
QWidget { color: @ink; font-size: 13px; }
QMainWindow, QDialog { background: @bg; }
#topBar, #ribbon { background: @rib; }
#topBar { border-bottom: 1px solid @line; }
#ribbon { border-bottom: 1px solid @line; }
#ribbon QScrollArea, #ribbon QScrollArea > QWidget > QWidget { background: @rib; border: 0; }
#bags { background: @pane; border: 0; border-right: 1px solid @line; }
#books { background: @pane2; border: 0; border-right: 1px solid @line; }
#sections { background: @pane; border: 0; border-right: 1px solid @line; }
#rail { background: @rib; border-right: 1px solid @line; }
#paneHead { font-size: 17px; font-weight: 700; }
#dots { padding: 3px; }
QToolButton#arrow { padding: 5px 3px; color: @mute; }
#adder { border: 1px solid @line; border-radius: 10px; padding: 6px 4px; min-height: 22px; font-size: 14px; font-weight: 600; }
#adder:hover { background: @hov; border-color: @acc; }
#grip { background: @pane; border-right: 1px solid @line; }
#grip:hover, QSplitter::handle:hover { background: @acc; }
QTreeWidget { outline: 0; show-decoration-selected: 0; selection-background-color: transparent; selection-color: @ink; }
QTreeWidget::item, QTreeWidget::item:hover, QTreeWidget::item:selected { background: transparent; border: 0; }
QTreeWidget::branch, QTreeWidget::branch:selected, QTreeWidget::branch:hover { background: transparent; }
QToolButton, QPushButton { background: transparent; border: 1px solid transparent; border-radius: 7px; padding: 5px 8px; }
QToolButton:hover, QPushButton:hover { background: @hov; }
QToolButton:checked, QPushButton:checked { background: @selb; border-color: @line; }
QToolButton:pressed, QPushButton:pressed { background: @selb; }
QToolButton:disabled, QPushButton:disabled { color: @mute; }
QToolButton::menu-indicator { image: none; }
QPushButton#primary { background: @acc; color: @onacc; font-weight: 600; padding: 7px 16px; }
QPushButton#flat { border-color: @line; padding: 6px 12px; }
QTabBar { background: transparent; }
QTabBar::tab { background: transparent; color: @mute; padding: 9px 16px; border: 0; border-bottom: 2px solid transparent; }
QTabBar::tab:selected { color: @ink; border-bottom: 2px solid @acc; font-weight: 600; }
QMenu { background: @pane2; border: 1px solid @line; padding: 5px; }
QMenu::item { padding: 6px 26px 6px 22px; border-radius: 5px; }
QMenu::item:selected { background: @hov; }
QMenu::item:disabled { color: @mute; }
QMenu::separator { height: 1px; background: @line; margin: 4px 8px; }
QLineEdit, QSpinBox, QComboBox { background: @bg; border: 1px solid @line; border-radius: 6px; padding: 5px 8px; selection-background-color: @acc; selection-color: @onacc; }
QComboBox::drop-down { border: 0; width: 18px; }
QComboBox::down-arrow { image: url(:/icons/arrow-@tone.svg); width: 10px; height: 10px; }
QAbstractScrollArea::corner { background: transparent; border: 0; }
QComboBox QAbstractItemView { background: @pane2; border: 1px solid @line; selection-background-color: @selb; selection-color: @ink; }
QListWidget { background: @pane; border: 1px solid @line; border-radius: 8px; outline: 0; }
QListWidget::item { border-radius: 6px; padding: 5px; }
QListWidget::item:hover { background: @hov; }
QListWidget::item:selected { background: @selb; color: @ink; }
QToolTip { background: @pane2; color: @ink; border: 1px solid @line; padding: 4px 7px; }
QScrollBar:vertical { background: transparent; width: 11px; margin: 0; }
QScrollBar:horizontal { background: transparent; height: 11px; margin: 0; }
QScrollBar::handle { background: @line; border-radius: 4px; margin: 2px; min-height: 30px; min-width: 30px; }
QScrollBar::handle:hover { background: @mute; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QSplitter::handle { background: @line; }
#floatBar, #card, #toast, #wheel { background: @pane2; border: 1px solid @line; border-radius: 10px; }
#toast { padding: 9px 16px; }
#mute { color: @mute; }
#menuHead { color: @mute; font-weight: 700; font-size: 12px; padding: 7px 10px 2px 10px; }
QToolButton#tile { padding: 3px; border: 2px solid transparent; border-radius: 10px; font-size: 11px; }
QToolButton#tile:hover { background: @hov; }
QToolButton#tile:checked { background: @selb; border-color: @acc; }
QDialog QTabWidget::pane { border: 1px solid @line; border-radius: 10px; background: @bg; top: -1px; }
QDialog QPushButton#flat:hover { border-color: @acc; }
QCheckBox { spacing: 9px; padding: 3px 0; }
QCheckBox::indicator { width: 17px; height: 17px; border-radius: 5px; border: 1px solid @mute; background: @pane2; }
QCheckBox::indicator:checked { background: @acc; border-color: @acc; image: url(:/icons/check.svg); }
)");
    if (const Skin *k = skin()) {
        s += QStringLiteral(R"(
#topBar, #ribbon, #rail, #bags, #books, #sections, #grip, #ribbon QScrollArea, #ribbon QScrollArea > QWidget > QWidget { background: transparent; border: 0; }
QSplitter::handle { background: transparent; border: 0; }
#ribbon QComboBox { background: @bg; }
#paneHead { color: @head; }
#bookName { color: @head; }
#ribbonTabs::tab { padding: 11px 20px; border: 0; }
#ribbonTabs::tab:selected { border: 0; }
QToolButton:checked, QPushButton:checked { background: @selb; border-color: @acc; }
#adder { background: @veil; color: @acc; border: 1px solid @thin; }
#adder:hover { background: @selb; border-color: @acc; }
)");
        if (!k->boxed && !k->paper) s += "#rail { border-right: 1px solid @line; }\n";
        if (k->paper) s += QStringLiteral(R"(
#adder { background: transparent; color: @ink; border: 1.4px solid @frame; border-radius: 11px; font-family: @book; font-size: 15px; font-weight: @heavy; }
#adder:hover { background: @over; border-color: @frame; }
#paneHead { font-family: @book; font-size: 21px; font-weight: 400; }
#bookName { font-family: @book; }
#topBar QToolButton, #ribbon QToolButton, #rail QToolButton, #dots { color: @bar; }
#topBar QToolButton:hover, #ribbon QToolButton:hover, #rail QToolButton:hover, #dots:hover { background: @lit; }
#topBar QToolButton:checked, #ribbon QToolButton:checked, #rail QToolButton:checked { background: @lit; border-color: @barline; }
#topBar QToolButton:disabled, #ribbon QToolButton:disabled { color: @dim; }
#ribbon QLabel { color: @bar; }
#ribbon QComboBox { background: @lit; color: @bar; border: 1px solid @barline; }
#ribbon QComboBox::down-arrow { image: url(:/icons/arrow-light.svg); }
QComboBox QAbstractItemView { color: @ink; }
)");
        auto see = [](QColor c, int alpha) { return QString("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(alpha); };
        s.replace("@head", h(k->headInk.value_or(x.ink)));
        s.replace("@veil", see(c(x.bg), 115));
        s.replace("@thin", see(accent(), 153));
        if (k->paper) {
            s.replace("@frame", h(k->button)).replace("@barline", see(c(k->bandLine), 120)).replace("@bar", h(k->bandInk));
            s.replace("@lit", see(c(k->bandInk), 34)).replace("@dim", h(k->bandMute)).replace("@over", see(c(k->button), 46));
            s.replace("@heavy", x.dark ? "400" : "600");
            s.replace("@book", '"' + bookLetters().join("\", \"") + '"');
        }
    }
    s.replace("@tone", x.dark ? "light" : "dark");
    const QList<QPair<QString, QString>> map{
        {"@onacc", onAccent().name()}, {"@acc", accent().name()}, {"@bg", h(x.bg)}, {"@pane2", h(x.pane2)},
        {"@pane", h(x.pane)}, {"@rib", h(x.rib)}, {"@line", h(x.line)}, {"@ink", h(x.ink)},
        {"@mute", h(x.mute)}, {"@hov", h(x.hov)}, {"@selb", h(x.selb)}};
    for (const auto &kv : map) s.replace(kv.first, kv.second);
    return s;
}

static QString iconBody(const QString &name) {
    static const QHash<QString, QString> m{
        {"menu", "<path d='M4 6h16M4 12h16M4 18h16' stroke-width='2'/>"},
        {"undo", "<path d='M8 6 4 10l4 4'/><path d='M4 10h10a6 6 0 0 1 0 12h-3'/>"},
        {"redo", "<path d='m16 6 4 4-4 4'/><path d='M20 10H10a6 6 0 0 0 0 12h3'/>"},
        {"bold", "<path d='M7 5h6a3.5 3.5 0 0 1 0 7H7zM7 12h7a3.5 3.5 0 0 1 0 7H7z' stroke-width='2.4'/>"},
        {"italic", "<path d='M11 5h7M6 19h7M14.5 5l-5 14'/>"},
        {"underline", "<path d='M7 4v7a5 5 0 0 0 10 0V4M5 20h14'/>"},
        {"strike", "<path d='M5 12h14M16 7c-1-2-7-3-8 0s2 4 4 5M8 17c1 2 8 3 8.5-1'/>"},
        {"color", "<path d='m6 16 6-12 6 12M8.5 11h7'/><path d='M4 21h16' stroke-width='3'/>"},
        {"marker", "<path d='m9 14 8-9 3 3-9 8zM9 14l-3 4h5l1-2M4 21h16'/>"},
        {"bullets", "<path d='M9 6h11M9 12h11M9 18h11'/><path d='M4.5 6h.1M4.5 12h.1M4.5 18h.1' stroke-width='2.8'/>"},
        {"numbers", "<path d='M10 6h10M10 12h10M10 18h10M4 4.5 5.5 4v4M4 11h2.5L4 14h2.5M4 16.5h2.5L5 18l1.5 1.5H4'/>"},
        {"indent", "<path d='M4 5h16M11 10h9M11 14h9M4 19h16M4 9l3 3-3 3'/>"},
        {"outdent", "<path d='M4 5h16M11 10h9M11 14h9M4 19h16M7 9l-3 3 3 3'/>"},
        {"todo", "<rect x='4' y='4' width='16' height='16' rx='4'/><path d='m8 12 3 3 5-6'/>"},
        {"rtl", "<path d='M17 4v11M13 4v11M19 4h-9a3.5 3.5 0 0 0 0 7h3M8 17l-3 3 3 3M5 20h14'/>"},
        {"ltr", "<path d='M14 4v11M10 4v11M16 4H9a3.5 3.5 0 0 0 0 7h1M16 17l3 3-3 3M19 20H5'/>"},
        {"auto", "<path d='m4 16 5-11 5 11M6 12h6M17 8v10M14.5 15.5 17 18l2.5-2.5'/>"},
        {"table", "<rect x='3' y='4' width='18' height='16' rx='2'/><path d='M3 9.500h18M3 14.700h18M9 4v16M15 4v16'/>"},
        {"tselect", "<path d='M3 8V4h4M21 8V4h-4M3 16v4h4M21 16v4h-4'/><rect x='8' y='9' width='8' height='6' rx='1'/>"},
        {"tdelete", "<path d='M20 11V6a2 2 0 0 0-2-2H5a2 2 0 0 0-2 2v12a2 2 0 0 0 2 2h7M3 10h17M9 4v16M15.500 15.500l5 5M20.500 15.500l-5 5'/>"},
        {"tabove", "<rect x='3' y='11' width='18' height='9' rx='1.500'/><path d='M12 11v9M12 2.500v6M9 5.500h6'/>"},
        {"tbelow", "<rect x='3' y='4' width='18' height='9' rx='1.500'/><path d='M12 4v9M12 15.500v6M9 18.500h6'/>"},
        {"tleft", "<rect x='11' y='3' width='9' height='18' rx='1.500'/><path d='M11 12h9M2.500 12h6M5.500 9v6'/>"},
        {"tright", "<rect x='4' y='3' width='9' height='18' rx='1.500'/><path d='M4 12h9M15.500 12h6M18.500 9v6'/>"},
        {"tmerge", "<rect x='3' y='5' width='18' height='14' rx='2'/><path d='M6 12h4M8.500 10l2 2-2 2M18 12h-4M15.500 10l-2 2 2 2'/>"},
        {"tsplit", "<rect x='3' y='5' width='18' height='14' rx='2'/><path d='M12 5v14M9.500 12H5.500M7 10.300 5.300 12 7 13.700M14.500 12h4M17 10.300l1.700 1.700-1.700 1.700'/>"},
        {"tborders", "<path d='M4 4h16v16H4zM12 4v16M4 12h16' stroke-dasharray='1.500 2.700'/>"},
        {"thead", "<rect x='3' y='4' width='18' height='16' rx='2'/><path d='M3 6.500h18M3 9.500h18M12 9.500V20M3 15h18'/>"},
        {"tturn", "<rect x='3' y='10' width='18' height='11' rx='2'/><path d='M9 10v11M15 10v11M5 5h14l-3-3M8 8 5 5'/>"},
        {"teven", "<rect x='3' y='4' width='18' height='16' rx='2'/><path d='M9 4v16M15 4v16M5 12h2M11 12h2M17 12h2'/>"},
        {"shade", "<path d='m11 3 8 8-7 7a2 2 0 0 1-2.800 0L4.500 13.300a2 2 0 0 1 0-2.800zM4 12h14M8 3l3 3'/><path d='M20.500 15.500c1 1.500 1.500 2.300 1.500 3a1.500 1.500 0 0 1-3 0c0-.7.500-1.500 1.500-3z'/>"},
        {"aleft", "<path d='M4 6h16M4 11h10M4 16h16M4 21h8'/>"},
        {"acenter", "<path d='M4 6h16M7 11h10M4 16h16M8 21h8'/>"},
        {"aright", "<path d='M4 6h16M10 11h10M4 16h16M12 21h8'/>"},
        {"painter", "<path d='M4 4h13v5H4zM17 6.500h3V12h-8.500v3'/><rect x='9.700' y='15' width='3.600' height='6' rx='1'/>"},
        {"formula", "<path d='M18 6V4H6l6.500 8L6 20h12v-2'/>"},
        {"clear", "<path d='m7 20-4-4L13 6l6 6-8 8zM9 10l6 6M11 20h10'/>"},
        {"link", "<path d='M10 14a4 4 0 0 0 6 .5l3-3a4 4 0 0 0-6-6l-1.5 1.5M14 10a4 4 0 0 0-6-.5l-3 3a4 4 0 0 0 6 6L12.500 17'/>"},
        {"paste", "<rect x='6' y='5' width='12' height='16' rx='2'/><path d='M9 5V3h6v2M9 11h6M9 15h6'/>"},
        {"textbox", "<rect x='3' y='5' width='18' height='14' rx='2'/><path d='M8 9h8M12 9v7'/>"},
        {"picture", "<rect x='3' y='4' width='18' height='16' rx='2'/><circle cx='8.500' cy='9' r='1.500'/><path d='m4 18 5-5 4 4 3-3 4 4'/>"},
        {"onenote", "<rect x='8' y='3' width='12' height='18' rx='2'/><path d='M20 8h2M20 12h2M20 16h2M3 8h9v8H3zM5.500 14v-4l4 4v-4'/>"},
        {"pdf", "<path d='M6 3h9l4 4v14H6zM15 3v4h4M9 13h6M9 17h6'/>"},
        {"templates", "<rect x='3' y='3' width='8' height='8' rx='1.500'/><circle cx='17' cy='7' r='4'/><path d='m7 13 4 8H3zM14 14h7v7h-7z'/>"},
        {"date", "<rect x='3' y='5' width='18' height='16' rx='2'/><path d='M3 10h18M8 3v4M16 3v4'/>"},
        {"page", "<path d='M6 3h9l4 4v14H6zM12.500 11v6M9.500 14h6'/>"},
        {"layers", "<path d='M12 3.200 21 7.600 12 12 3 7.600zM5.300 11 3 12.100l9 4.400 9-4.400-2.300-1.100M5.300 15.500 3 16.600 12 21l9-4.400-2.300-1.100'/>"},
        {"sheet", "<path d='M6 3h8.500L19 7.500V21H6zM14 3v5h5M9 12.500h7M9 16.500h7'/>"},
        {"section", "<path d='M4 4h11l5 5v11H4zM12 10v6M9 13h6'/>"},
        {"type", "<path d='M5 7V4h14v3M12 4v16M9 20h6'/>"},
        {"lasso", "<path d='M12 4c5 0 9 2.500 9 6s-4 6-9 6-9-2.500-9-6 4-6 9-6z' stroke-dasharray='3 2.500'/><path d='M7 15c-2 1-2 4 1 5'/>"},
        {"eraser", "<path d='m8 20-5-5L13.500 4.500a2 2 0 0 1 3 0l4 4a2 2 0 0 1 0 3L12 20zM8 10l7 7M8 20h13'/>"},
        {"shape", "<rect x='3' y='11' width='10' height='10' rx='1'/><circle cx='15.500' cy='8.500' r='5.500'/>"},
        {"line", "<path d='M5 19 19 5'/>"},
        {"arrow", "<path d='M5 19 19 5M10 5h9v9'/>"},
        {"rectangle", "<rect x='4' y='6' width='16' height='12' rx='1'/>"},
        {"ellipse", "<ellipse cx='12' cy='12' rx='9' ry='7'/>"},
        {"ruler", "<path d='M3 16 16 3l5 5L8 21zM7 12l2 2M10 9l2 2M13 6l2 2'/>"},
        {"finger", "<path d='M9 12V5a2 2 0 0 1 4 0v6l5 1a2 2 0 0 1 2 2.500L19 21h-8l-6-7a1.800 1.800 0 0 1 2.700-2.300z'/>"},
        {"plus", "<path d='M12 5v14M5 12h14'/>"},
        {"minus", "<path d='M5 12h14'/>"},
        {"full", "<path d='M14 4h6v6M20 4l-7 7M10 20H4v-6M4 20l7-7'/>"},
        {"fit", "<path d='M4 9V4h5M15 4h5v5M20 15v5h-5M9 20H4v-5'/>"},
        {"print", "<path d='M7 9V3h10v6M7 18H4v-8h16v8h-3M7 14h10v7H7z'/>"},
        {"split", "<rect x='3' y='4' width='18' height='16' rx='2'/><path d='M12 4v16'/>"},
        {"read", "<path d='M3 5c3-1.500 6-1.500 9 1 3-2.500 6-2.500 9-1v14c-3-1.500-6-1.500-9 1-3-2.500-6-2.500-9-1zM12 6v14'/>"},
        {"rules", "<path d='M3 6h18M3 11h18M3 16h18M3 21h18'/>"},
        {"palette", "<path d='M12 3a9 9 0 1 0 0 18c2 0 2-1.500 1.500-2.500S13 16 15 16h3a3 3 0 0 0 3-3c0-6-4-10-9-10z'/><path d='M7.500 11h.1M10 7h.1M15 7h.1' stroke-width='3'/>"},
        {"theme", "<circle cx='12' cy='12' r='8'/><path d='M12 4v16a8 8 0 0 0 0-16z' fill='currentColor'/>"},
        {"a4", "<rect x='5' y='3' width='14' height='18' rx='1' stroke-dasharray='3 2'/>"},
        {"portrait", "<rect x='6' y='3' width='12' height='18' rx='2'/>"},
        {"settings", "<circle cx='12' cy='12' r='3'/><path d='M12 3v3M12 18v3M3 12h3M18 12h3M5.600 5.600l2.100 2.100M16.300 16.300l2.100 2.100M18.400 5.600l-2.100 2.100M7.700 16.300l-2.100 2.100'/>"},
        {"cloud", "<path d='M7 18a4.500 4.500 0 0 1-.5-9 6 6 0 0 1 11.500 1.500A3.800 3.800 0 0 1 17 18z'/>"},
        {"panes", "<rect x='3' y='4' width='18' height='16' rx='2'/><path d='M9 4v16'/>"},
        {"search", "<circle cx='11' cy='11' r='6.500'/><path d='m16 16 4.500 4.500'/>"},
        {"trash", "<path d='M4 7h16M9 7V4h6v3M6 7l1 14h10l1-14M10 11v6M14 11v6'/>"},
        {"more", "<path d='M5 12h.1M12 12h.1M19 12h.1' stroke-width='3'/>"},
        {"lock", "<rect x='5' y='11' width='14' height='9' rx='2'/><path d='M8 11V8a4 4 0 0 1 8 0v3'/>"},
        {"rotl", "<path d='M4 5v6h6M5 11a8 8 0 1 1 1 6'/>"},
        {"rotr", "<path d='M20 5v6h-6M19 11a8 8 0 1 0-1 6'/>"},
        {"back", "<rect x='9' y='9' width='11' height='11' rx='2'/><path d='M15 9V4H4v11h5'/>"},
        {"copy", "<rect x='9' y='9' width='11' height='11' rx='2'/><path d='M15 9V4H4v11h5'/>"},
        {"check", "<path d='m5 12.500 4.500 4.500L19 7.500' stroke-width='2'/>"},
        {"code", "<path d='m8 7-5 5 5 5M16 7l5 5-5 5M14 4.500l-4 15'/>"},
        {"small", "<rect x='3' y='4' width='18' height='16' rx='2'/><rect x='12' y='11.500' width='6.500' height='5.500' rx='1' fill='currentColor'/>"},
        {"target", "<circle cx='12' cy='12' r='6.500'/><path d='M12 2.500v5M12 16.500v5M2.500 12h5M16.500 12h5'/><path d='M12 12h.1' stroke-width='2.800'/>"},
        {"close", "<path d='M6 6l12 12M18 6 6 18'/>"},
        {"swap", "<path d='M4 8h15l-4-4M20 16H5l4 4'/>"},
        {"down", "<path d='M6 9.500l6 6 6-6'/>"},
        {"right", "<path d='M9.500 6l6 6-6 6'/>"},
        {"pages", "<rect x='4' y='3' width='7' height='8'/><rect x='13' y='3' width='7' height='8'/><rect x='4' y='13' width='7' height='8'/><rect x='13' y='13' width='7' height='8'/>"},
    };
    return m.value(name);
}

QIcon Theme::icon(const QString &name, const QColor &color) const {
    const QColor c = color.isValid() ? color : QColor::fromRgb(p().ink);
    QString svg = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='@c' "
                  "stroke-width='1.7' stroke-linecap='round' stroke-linejoin='round'>" + iconBody(name) + "</svg>";
    svg.replace("@c", c.name()).replace("currentColor", c.name());
    QSvgRenderer r(svg.toUtf8());
    QPixmap px(48, 48);
    px.fill(Qt::transparent);
    QPainter painter(&px);
    r.render(&painter);
    return QIcon(px);
}

QPixmap Theme::tinted(const QString &name, const QColor &color, int size) const {
    static QHash<QString, QPixmap> cache;
    const QString key = name + color.name() + QString::number(size);
    auto it = cache.constFind(key);
    if (it != cache.constEnd()) return *it;
    QImage src(":/icons/" + name + ".png");
    src = src.scaled(size * 2, size * 2, Qt::KeepAspectRatio, Qt::SmoothTransformation)
              .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QImage out = src;
    QPainter painter(&out);
    painter.setCompositionMode(QPainter::CompositionMode_Multiply);
    painter.fillRect(out.rect(), color);
    painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    painter.drawImage(0, 0, src);
    painter.end();
    QPixmap px = QPixmap::fromImage(out);
    px.setDevicePixelRatio(2);
    cache.insert(key, px);
    return px;
}

QIcon Theme::dot(const QColor &color, int size) {
    QPixmap px(size * 2, size * 2);
    px.fill(Qt::transparent);
    QPainter painter(&px);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(128, 128, 128, 160), 2));
    painter.setBrush(color.isValid() ? QBrush(color) : QBrush(Qt::NoBrush));
    painter.drawEllipse(2, 2, size * 2 - 4, size * 2 - 4);
    if (!color.isValid()) painter.drawLine(8, size * 2 - 8, size * 2 - 8, 8);
    return QIcon(px);
}

QList<Pen> Theme::startingPens() {
    return {{false, "auto", 3.5}, {false, "#e5534b", 3.5}, {false, "#4f8ff7", 3.5}, {false, "#3fbf7f", 5},
            {true, "#ffe14d", 18}, {true, "#7dff9a", 18}};
}

QList<Pen> Theme::pens() const {
    const QJsonArray a = QJsonDocument::fromJson(m_prefs.value("pens").toByteArray()).array();
    QList<Pen> out;
    for (const QJsonValue &v : a) {
        const QJsonObject o = v.toObject();
        out << Pen{o.value("hl").toBool(), o.value("c").toString("auto"), o.value("w").toDouble(3.5)};
    }
    return out.isEmpty() ? startingPens() : out;
}

void Theme::setPens(const QList<Pen> &pens) {
    QJsonArray a;
    for (const Pen &p : pens) a << QJsonObject{{"hl", p.highlighter}, {"c", p.color}, {"w", p.width}};
    m_prefs.setValue("pens", QJsonDocument(a).toJson(QJsonDocument::Compact));
    emit pensChanged();
}

QJsonObject Theme::newPagePaper() const {
    const QJsonObject o = QJsonDocument::fromJson(m_prefs.value("paper").toByteArray()).object();
    return o.isEmpty() ? defaultPaper() : o;
}

void Theme::setNewPagePaper(const QJsonObject &paper) {
    m_prefs.setValue("paper", QJsonDocument(paper).toJson(QJsonDocument::Compact));
}

} // namespace sn
