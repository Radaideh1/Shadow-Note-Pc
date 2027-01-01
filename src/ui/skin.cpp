#include "skin.h"
#include "canvas/pageview.h"
#include "theme.h"
#include <QFile>
#include <QHash>
#include <QImageReader>
#include <QPainter>
#include <QPixmapCache>
#include <QScrollBar>
#include <QVBoxLayout>
#include <functional>
#include <memory>

namespace sn {

static QColor with(QRgb c, double alpha) {
    QColor q = QColor::fromRgb(c);
    q.setAlphaF(float(alpha));
    return q;
}

const Skin *Skin::of(const QString &id) {
    static const QHash<QString, Skin> all = [] {
        auto make = [](const char *id, const char *art, const char *accent, QList<QRgb> wall, QRgb grain, QRgb fill, QList<QRgb> edge,
                       double line, double cut, double round, QRgb inner, bool boxed, QRgb rule, double ruleAlpha) {
            Skin k;
            k.id = id;
            k.art = art;
            k.accent = QColor(accent);
            k.wall = std::move(wall);
            k.grain = grain;
            k.fill = fill;
            k.edge = std::move(edge);
            k.line = line;
            k.cut = cut;
            k.round = round;
            k.inner = inner;
            k.boxed = boxed;
            k.rule = with(rule, ruleAlpha);
            return k;
        };
        QList<Skin> s;
        s << make("space", "", "#f29a35", {0x3d2d22, 0x2a1f19, 0x33261d}, 0xc98a5c, 0x0b100d, {0xe0a070, 0xb87446, 0x5a3822, 0xb87446}, 1.6, 12, 0, 0x3f9a78, true, 0x409978, 0.38);
        s << make("cockpit", "Cockpit", "#ffa63d", {0x5a4034, 0x402c24, 0x4b342a}, 0xc08a68, 0x0d1512, {0xc08a68, 0x7d5642, 0x40291f, 0x9a6b52}, 2.6, 14, 0, 0x63c795, true, 0x409978, 0.36);
        s << make("observatory", "Observatory", "#f5c56b", {0x1c120b, 0x120c08, 0x1d120a}, 0x9a6a3a, 0x100c0a, {0xa86f3c, 0x5f3d22, 0x3a2516, 0x8a5a30}, 1.6, 0, 12, 0, true, 0x8a8a80, 0.20);
        s << make("circuit", "Circuit", "#f2c531", {0x1a1f12, 0x12160d, 0x1b1d10}, 0x8a7a35, 0x0d120d, {0x857a5c, 0x4c4635, 0x2f2c22, 0x6d6246}, 2.2, 8, 0, 0, true, 0x7a8f78, 0.22);
        s << make("reactor", "Reactor", "#e0b93a", {0x32362f, 0x22261f, 0x2b2c24}, 0x8a5a35, 0x121512, {0x8b8d7a, 0x55584b, 0x33352c, 0x6f6a52}, 2.4, 0, 10, 0, true, 0x7a8f78, 0.22);
        s << make("autumn", "Autumn", "#f7a94f", {0x1d120e, 0x140d0b, 0x24150c}, 0xb06a2c, 0x120d0c, {0xe08a35, 0x7a451c, 0x4a2a14, 0xc9772c}, 1.3, 0, 12, 0, true, 0x9a8a7a, 0.20);
        s << make("wood", "Wood", "#f0b437", {0x2a1a0c, 0x1a1008, 0x21140a}, 0x8a5a24, 0x130d08, {0x8a5c28, 0x4a3016, 0x6d4820}, 2, 0, 14, 0, false, 0x9a8f80, 0.20);
        s << make("blackhole", "BlackHole", "#dcdce8", {0x08080f, 0x07070d, 0x050509}, 0xb8b8d8, 0x08080f, {0x9a9aae, 0x55556a, 0x9a9aae}, 1, 0, 18, 0, false, 0x5a6a9a, 0.26);
        s << make("coder", "Coder", "#ff8a2a", {0x0f141c, 0x0a0d13, 0x150e0a}, 0x3a4a60, 0x0b0e14, {0x5a4030, 0x2a2c36, 0x23252e, 0x7a4a28}, 1.1, 10, 0, 0x8a6a50, true, 0x7a86a0, 0.20);
        s << make("rain", "Rain", "#a3c25c", {0x0c1412, 0x090f0d, 0x0d1310}, 0x4a6a5a, 0x0a110f, {0x4c6a48, 0x26352a, 0x1c2820, 0x3f5a3c}, 1.1, 0, 10, 0x4f7a4a, true, 0x5a8a70, 0.24);
        s << make("shuttle", "Shuttle", "#ffffff", {0x2a2b2e, 0x1b1c1e, 0x232427}, 0xb0b0b4, 0x141517, {0xffffff, 0xd8d8da, 0xf4f4f4}, 3.4, 12, 0, 0, true, 0x9a9aa0, 0.24);
        s << make("shuttleDark", "ShuttleDark", "#ffffff", {0x141415, 0x0c0c0d, 0x101011}, 0x707074, 0x050506, {0xc8c8cc, 0x6a6a6e, 0x3a3a3d, 0x9a9a9e}, 1.3, 12, 0, 0xd8d8dc, true, 0x9a9aa0, 0.22);
        s << make("japan", "Japan", "#8c2323", {0xeed9b8, 0xecd5b1, 0xead2ac}, 0xc9a878, 0xf0dec0, {0xb58e62, 0x8c2323, 0xb58e62}, 1.2, 0, 0, 0, false, 0x6f93a8, 0.30);
        s << make("japanNight", "JapanNight", "#e8604f", {0x101b24, 0x0e1820, 0x0d161d}, 0x3c5666, 0x101b24, {0x5a4a42, 0xa8493f, 0x5a4a42}, 1.1, 0, 0, 0, false, 0x5a7f98, 0.30);
        auto paper = [](const char *id, const char *art, const char *accent, QList<QRgb> wall, QList<QRgb> edge, double line, QRgb rule, double ruleAlpha) {
            Skin k;
            k.id = id;
            k.art = art;
            k.accent = QColor(accent);
            k.wall = std::move(wall);
            k.edge = std::move(edge);
            k.line = line;
            k.round = 9;
            k.boxed = false;
            k.paper = true;
            k.rule = with(rule, ruleAlpha);
            return k;
        };
        // the names on the strip
        auto strip = [](Skin &k) { k.fill = k.band; k.headInk = k.bandInk; };
        {
            Skin k = paper("sakura", "Sakura", "#a84f74", {0x9fb0c3, 0xc9ccd0, 0xe2d9d3, 0xecddd1}, {0x35527a, 0x4a6488, 0x35527a}, 1.4, 0x35527a, 0.62);
            k.band = 0x1b3558, k.bandInk = 0xf6ead8, k.bandMute = 0xb9c4d4, k.bandLine = 0xe9dccb;
            strip(k);
            k.side = 0x243f66, k.sideInk = 0xf6ead8, k.sideMute = 0xc3cbd8;
            k.chosen = 0x9c5a74, k.chosenEdge = 0xf3c9cf, k.chosenInk = 0xfff1e6;
            k.button = 0x4a6078, k.plus = 0x14202e;
            k.wash = 0xb4c0cd;
            s << k;
        }
        {
            Skin k = paper("washi", "Washi", "#8c3a28", {0xb89a7e, 0xccad8e, 0xc0a385, 0xb79a7d}, {0x5a3a26, 0x6e4a32, 0x5a3a26}, 1.6, 0x4b3825, 0.55);
            k.band = 0x7a624f, k.bandInk = 0xf8e6c6, k.bandMute = 0xdcc6a8, k.bandLine = 0xf0dcb8;
            strip(k);
            k.side = 0xa98d73, k.sideInk = 0x1f1510, k.sideMute = 0x453022;
            k.chosen = 0x8c4531, k.chosenEdge = 0xf4c4a0, k.chosenInk = 0xfbeacb;
            k.button = 0x6b3a24, k.plus = 0x8c2a1c;
            s << k;
        }
        {
            Skin k = paper("moonlit", "Moonlit", "#e8694f", {0x091825, 0x0b1c29, 0x081825, 0x081824}, {0xd9a57a, 0x9a7558, 0xd9a57a}, 1.1, 0xc9bda6, 0.34);
            k.band = 0x081825, k.bandInk = 0xf3dfbe, k.bandMute = 0xb0a48e, k.bandLine = 0x8d7863;
            strip(k);
            k.side = 0x081824, k.sideInk = 0xf3dfbe, k.sideMute = 0xb9a98e;
            k.chosen = 0x552d29, k.chosenEdge = 0xe8694f, k.chosenInk = 0xf9e6c6;
            k.button = 0xd9a57a, k.plus = 0xf3dfbe;
            s << k;
        }
        {
            Skin k = paper("ame", "Ame", "#dcae68", {0x131517, 0x161819, 0x141618, 0x161819}, {0xc79d5e, 0x8a6e45, 0xc79d5e}, 1.1, 0xcdbfa4, 0.30);
            k.band = 0x131517, k.bandInk = 0xf1e2c4, k.bandMute = 0xaaa08c, k.bandLine = 0x877a66;
            strip(k);
            k.side = 0x131518, k.sideInk = 0xf1e2c4, k.sideMute = 0xb5a88f;
            k.chosen = 0x50412e, k.chosenEdge = 0xe0b673, k.chosenInk = 0xf9eacb;
            k.button = 0xc79d5e, k.plus = 0xf1e2c4;
            k.rainy = true;
            s << k;
        }
        QHash<QString, Skin> h;
        for (const Skin &k : std::as_const(s)) h.insert(k.id, k);
        for (const char *plain : {"space", "cockpit", "shuttle", "shuttleDark"}) h[plain].top = false;
        h["autumn"].footAnchor = Qt::AlignTop;
        h["blackhole"].footAnchor = Qt::AlignVCenter;
        h["wood"].banner = h["wood"].foot = false;
        h["wood"].wallImage = "SkinWallWood";
        h["shuttle"].bannerInk = 0x141416;
        h["shuttle"].head = 0xeeeeef;
        h["shuttle"].headInk = 0x141416;
        h["shuttle"].tab = 0x141416;
        h["shuttle"].tabInk = 0xffffff;
        h["shuttleDark"].bannerInk = 0xffffff;
        return h;
    }();
    const auto it = all.constFind(id);
    return it == all.constEnd() ? nullptr : &*it;
}

Skin::Row Skin::chosenRow() const {
    const QColor now = Theme::get().accent(id);
    if (now == accent) return {QColor::fromRgb(chosen), QColor::fromRgb(chosenEdge), QColor::fromRgb(chosenInk)};
    return {now.lightnessF() > 0.6f ? now.darker(135) : now, now.lighter(150), isLight(now) ? QColor(0x14, 0x14, 0x16) : QColor(Qt::white)};
}

QPainterPath Skin::shape(const QRectF &rect, double scale, double lean, double inset) const {
    const QRectF r = rect.adjusted(inset, inset, -inset, -inset);
    QPainterPath p;
    if (r.width() <= 0 || r.height() <= 0) return p;
    const double most = std::min(r.width(), r.height()) / 2;
    if (cut <= 0) {
        const double q = std::clamp(round * scale - inset, 0.0, most);
        if (q > 0) p.addRoundedRect(r, q, q);
        else p.addRect(r);
        return p;
    }
    const double c = std::clamp(cut * scale - inset * 0.4, 0.0, most), l = std::min(lean, r.width() / 2);
    p.moveTo(r.left() + (l > 0 ? l : c), r.top());
    p.lineTo(r.right() - c, r.top());
    p.lineTo(r.right(), r.top() + c);
    p.lineTo(r.right(), r.bottom() - c);
    p.lineTo(r.right() - c, r.bottom());
    if (l > 0) {
        p.lineTo(r.left(), r.bottom());
    } else {
        p.lineTo(r.left() + c, r.bottom());
        p.lineTo(r.left(), r.bottom() - c);
        p.lineTo(r.left(), r.top() + c);
    }
    p.closeSubpath();
    return p;
}

QBrush Skin::edgeBrush(const QRectF &r) const {
    QLinearGradient e(r.topLeft(), r.bottomRight());
    for (int i = 0; i < edge.size(); ++i) e.setColorAt(double(i) / (edge.size() - 1), QColor::fromRgb(edge[i]));
    return e;
}

void Skin::frame(QPainter &g, const QRectF &r, double scale, double lean, double dark, double darkness) const {
    g.setRenderHint(QPainter::Antialiasing);
    g.setBrush(Qt::NoBrush);
    const Qt::PenJoinStyle join = Qt::MiterJoin;
    g.setPen(QPen(QColor::fromRgbF(0, 0, 0, float(darkness)), line + dark, Qt::SolidLine, Qt::FlatCap, join));
    g.drawPath(shape(r, scale, lean, (line + dark) / 2));
    g.setPen(QPen(edgeBrush(r), line, Qt::SolidLine, Qt::FlatCap, join));
    g.drawPath(shape(r, scale, lean, line / 2));
}

// ---------------------------------------------------------------- pictures and the wall

namespace skin {

static QString pathOf(const QString &name) {
    const QString png = ":/skins/" + name + ".png";
    return QFile::exists(png) ? png : ":/skins/" + name + ".jpg";
}

QSize pictureSize(const QString &name) {
    static QHash<QString, QSize> known;
    auto it = known.constFind(name);
    if (it == known.constEnd()) it = known.insert(name, QImageReader(pathOf(name)).size());
    return *it;
}

void cover(QPainter &g, const QRect &r, const QString &name, Qt::Alignment anchor) {
    const QSize from = pictureSize(name);
    if (r.isEmpty() || from.isEmpty()) return;
    const double dpr = g.device()->devicePixelRatioF();
    const QSize want = (QSizeF(r.size()) * dpr).toSize();
    const QString key = QString("skin/%1/%2x%3/%4").arg(name).arg(want.width()).arg(want.height()).arg(int(anchor));
    // the pictures of a large, sharp screen are larger than what Qt keeps by itself
    if (QPixmapCache::cacheLimit() < 48 * 1024) QPixmapCache::setCacheLimit(48 * 1024);
    QPixmap px;
    if (!QPixmapCache::find(key, &px)) {
        // only what will be seen is kept
        const double k = std::max(double(want.width()) / from.width(), double(want.height()) / from.height());
        const QSizeF seen(want.width() / k, want.height() / k);
        const double y = anchor & Qt::AlignTop ? 0 : anchor & Qt::AlignBottom ? from.height() - seen.height() : (from.height() - seen.height()) / 2;
        const QRect part(int((from.width() - seen.width()) / 2), int(y), int(std::round(seen.width())), int(std::round(seen.height())));
        px = QPixmap::fromImage(QImage(pathOf(name)).copy(part).scaled(want, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        QPixmapCache::insert(key, px);
    }
    px.setDevicePixelRatio(dpr);
    g.drawPixmap(r.topLeft(), px);
}

QPixmap drawing(const QString &name, const QSize &size, double dpr) {
    const QSize want = (QSizeF(size) * dpr).toSize();
    const QString key = QString("drawing/%1/%2x%3").arg(name).arg(want.width()).arg(want.height());
    QPixmap px;
    if (!want.isEmpty() && !QPixmapCache::find(key, &px)) {
        px = QPixmap::fromImage(QImage(pathOf(name)).convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(want, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        QPixmapCache::insert(key, px);
    }
    px.setDevicePixelRatio(dpr);
    return px;
}

void grain(QPainter &g, const QRect &r, const QPoint &origin) {
    const Skin *k = Theme::get().skin();
    if (!k || !k->paper || r.isEmpty()) return;
    const double dpr = g.device()->devicePixelRatioF();
    const QString key = QString("grain/%1/%2").arg(k->art).arg(dpr);
    QPixmap px;
    if (!QPixmapCache::find(key, &px)) {
        // kept as grey: 128 leaves the paper as it is, three steps are one of light or dark
        const QImage from = QImage(pathOf(k->picture("Grain"))).convertToFormat(QImage::Format_Grayscale8);
        QImage to(from.size(), QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < from.height(); ++y)
            for (int x = 0; x < from.width(); ++x) {
                const double v = (from.constScanLine(y)[x] - 128) / 3.0;
                const int a = std::min(255, int(std::round(std::abs(v) * (v < 0 ? 1.5 : 1.9))));
                to.setPixel(x, y, v < 0 ? qRgba(0, 0, 0, a) : qRgba(a, a, a, a));
            }
        px = QPixmap::fromImage(to);
        px.setDevicePixelRatio(dpr);
        QPixmapCache::insert(key, px);
    }
    g.drawTiledPixmap(QRectF(r), px, QPointF(r.topLeft() - origin));
}

void band(QPainter &g, const QWidget *w, const QRect &r) {
    const Skin *k = Theme::get().skin();
    if (!k) return;
    g.fillRect(r, QColor::fromRgb(k->band));
    grain(g, r, w->mapFrom(w->window(), QPoint(0, 0)));
}

QSize cornerSize() {
    const Skin *k = Theme::get().skin();
    if (!k || !k->paper) return {};
    return pictureSize(k->picture("Corner")) * 0.8;
}

// made when first needed: a pixmap can not exist before the program has started
static std::unique_ptr<QPixmap> s_wall;
static QString s_wallKey;

static const QPixmap &wallPixmap(const Skin &k, const QSize &size, double dpr) {
    const QString key = QString("%1/%2x%3/%4").arg(k.id).arg(size.width()).arg(size.height()).arg(dpr);
    if (s_wall && key == s_wallKey) return *s_wall;
    s_wallKey = key;
    s_wall = std::make_unique<QPixmap>((QSizeF(size) * dpr).toSize());
    s_wall->setDevicePixelRatio(dpr);
    QPainter g(s_wall.get());
    QLinearGradient down(0, k.paper ? std::min(150, size.height() / 3) : 0, 0, size.height());
    for (int i = 0; i < k.wall.size(); ++i) down.setColorAt(double(i) / (k.wall.size() - 1), QColor::fromRgb(k.wall[i]));
    g.fillRect(QRect(QPoint(0, 0), size), down);
    if (k.paper) {
        grain(g, QRect(QPoint(0, 0), size), {});
        return *s_wall;
    }
    // small scratches and grains, always in the same places
    quint64 seed = 7;
    auto next = [&] {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        return double(seed >> 40) / double(1 << 24);
    };
    const QColor light = with(k.grain, 0.35), dark(0, 0, 0, 56);
    g.setRenderHint(QPainter::Antialiasing);
    const int n = std::min(900, size.width() * size.height() / 260);
    for (int i = 0; i < n; ++i) {
        const double x = next() * size.width(), y = next() * size.height(), w = 0.5 + next() * 1.6, h = 0.5 + next() * 0.9;
        g.fillRect(QRectF(x, y, w, h), i % 3 == 0 ? light : dark);
    }
    return *s_wall;
}

void wall(QPainter &g, const QWidget *w, const QRect &r) {
    const Skin *k = Theme::get().skin();
    if (!k) return;
    const QWidget *top = w->window();
    const QPixmap &px = wallPixmap(*k, top->size(), w->devicePixelRatioF());
    const double dpr = px.devicePixelRatio();
    const QRect there(w->mapTo(top, r.topLeft()), r.size());
    g.drawPixmap(QRectF(r), px, QRectF(there.x() * dpr, there.y() * dpr, there.width() * dpr, there.height() * dpr));
}

void trim() {
    s_wall.reset();
    s_wallKey.clear();
}

} // namespace skin

// ---------------------------------------------------------------- parts

Part::Part(Kind kind, QWidget *parent) : QWidget(parent), m_kind(kind) {}

void Part::paintEvent(QPaintEvent *e) {
    const Skin *k = Theme::get().skin();
    if (!k) return;
    QPainter g(this);
    const QRect r = rect().marginsRemoved(m_outer);
    const QColor line = Theme::get().c(Theme::get().p().line);
    auto side = [&](const QRect &where) {
        skin::cover(g, where, k->wallImage);
        g.fillRect(where, QColor(0, 0, 0, 105));
    };
    switch (m_kind) {
    case Wall: skin::wall(g, this, e->rect()); return;
    case Body:
        if (!k->wallImage.isEmpty() && m_side > 0) side(QRect(0, 0, m_side, height()));
        return;
    case Side:
        // lying over the page
        if (m_side <= 0) return;
        if (k->wallImage.isEmpty()) skin::wall(g, this, e->rect());
        else side(rect());
        return;
    case Top:
        if (k->paper) {
            // its drawing stands before the buttons on the right
            skin::band(g, this, rect());
            const QSize from = skin::pictureSize(k->picture("Top"));
            const QSize size(int(std::round(double(height()) * from.width() / from.height())), height());
            g.drawPixmap(QPoint(width() - 262 - size.width(), 0), skin::drawing(k->picture("Top"), size, devicePixelRatioF()));
            return;
        }
        if (k->top) {
            skin::cover(g, rect(), k->picture("Top"), Qt::AlignTop);
            QLinearGradient down(0, height() / 2.0, 0, height());
            down.setColorAt(0, with(k->wall[0], 0));
            down.setColorAt(1, with(k->wall[0], 0.75));
            g.fillRect(rect(), down);
        }
        if (!k->boxed) g.fillRect(0, height() - 1, width(), 1, line);
        return;
    case Rail:
        if (!k->paper) return;
        skin::band(g, this, rect());
        g.fillRect(width() - 1, 0, 1, height(), with(k->bandLine, 0.55));
        return;
    default: break;
    }
    if (k->paper) {
        if (m_kind == Head || m_kind == Tools) skin::band(g, this, rect());
        if (m_kind == Head) g.fillRect(QRectF(0, height() - 1.5, width(), 1.5), with(k->bandLine, 1));
        if (m_kind == List && m_deep) {
            g.fillRect(rect(), with(k->side, 1));
            skin::grain(g, rect(), mapFrom(window(), QPoint(0, 0)));
        }
        return;
    }
    const bool head = m_kind == Head || (m_kind == Chip && m_lean == 0);
    const QRgb fill = head ? k->head.value_or(k->fill) : k->fill;
    const double scale = m_kind == Chip ? 0.8 : 1;
    g.setRenderHint(QPainter::Antialiasing);
    if (k->boxed) {
        g.fillPath(k->shape(r, scale, m_lean, 0.5), with(fill, 1));
        k->frame(g, r, scale, m_lean);
    } else if (m_kind == Tools) {
        g.fillRect(r, with(fill, 0.85));
        g.fillRect(0, height() - 1, width(), 1, line);
    } else if (m_kind == Chip) {
        QPainterPath p;
        p.addRoundedRect(r, 12, 12);
        g.fillPath(p, with(fill, 0.55));
    }
}

// ---------------------------------------------------------------- the pictures of the pages column

static int heightFor(const QString &name, int width) {
    const QSize s = skin::pictureSize(name);
    return s.isEmpty() ? 60 : int(std::round(double(width) * s.height() / s.width()));
}

static void clipped(QPainter &g, const Skin &k, const QRect &r, const std::function<void()> &draw) {
    g.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    g.save();
    if (k.boxed) g.setClipPath(k.shape(r, 1, 0, 0.5));
    draw();
    g.restore();
    if (k.boxed) k.frame(g, r);
}

SkinBanner::SkinBanner(QWidget *parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
}

void SkinBanner::restyle(int width) {
    const Skin *k = Theme::get().skin();
    const bool on = k && k->banner;
    if (on) setFixedHeight(k->paper ? heightFor(k->picture("Banner"), width) + 6 : k->art.isEmpty() ? 54 : std::min(92, heightFor(k->picture("Banner"), width)));
    setVisible(on);
    update();
}

void SkinBanner::paintEvent(QPaintEvent *) {
    const Skin *k = Theme::get().skin();
    if (!k || !k->banner) return;
    QPainter g(this);
    if (k->paper) {
        g.fillRect(rect(), with(k->side, 1));
        skin::grain(g, rect(), mapFrom(window(), QPoint(0, 0)));
        const QString name = k->picture("Banner");
        g.drawPixmap(QPoint(0, 2), skin::drawing(name, {width(), heightFor(name, width())}, devicePixelRatioF()));
        return;
    }
    if (!k->art.isEmpty()) {
        clipped(g, *k, rect(), [&] { skin::cover(g, rect(), k->picture("Banner")); });
        if (k->bannerInk) {
            QFont f = font();
            f.setPixelSize(15);
            f.setWeight(QFont::ExtraBold);
            f.setItalic(true);
            g.setFont(f);
            g.setPen(QColor::fromRgb(*k->bannerInk));
            const QRect room(width() - 142, 0, 128, height() - 8);
            g.drawText(room, Qt::AlignLeft | Qt::AlignVCenter | Qt::AlignAbsolute, QFontMetrics(f).elidedText(m_title, Qt::ElideRight, room.width()));
        }
        return;
    }
    // Space station: a planet and two rows of leaning bars
    clipped(g, *k, rect(), [&] {
        g.fillRect(rect(), QColor::fromRgb(k->fill));
        const double dpr = devicePixelRatioF();
        QPixmap planet = QPixmap::fromImage(QImage(":/skins/SpacePlanet.png").scaled((QSizeF(72, 46) * dpr).toSize(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        planet.setDevicePixelRatio(dpr);
        g.drawPixmap(QPointF(10 + (72 - planet.width() / dpr) / 2, 4 + (46 - planet.height() / dpr) / 2), planet);
        auto bar = [&](const QRectF &r, const QBrush &b) {
            QPainterPath p;
            p.addPolygon(QPolygonF{{r.left() + 6, r.top()}, r.topRight(), {r.right() - 6, r.bottom()}, r.bottomLeft()});
            p.closeSubpath();
            g.fillPath(p, b);
        };
        for (int row = 0; row < 2; ++row) {
            const double x = 84 + (row == 0 ? 7 : 0), y = 17 + row * 12;
            bar(QRectF(x, y, 46, 8), QColor(0x8a, 0x4f, 0x1c));
            const QRectF rest(x + 51, y, width() - 12 - x - 51, 8);
            QLinearGradient across(rest.topLeft(), rest.topRight());
            across.setColorAt(0, QColor(0xf0, 0x9a, 0x35));
            across.setColorAt(1, QColor(0xa3, 0x5a, 0x1c));
            if (rest.width() > 14) bar(rest, across);
        }
    });
}

SkinFoot::SkinFoot(Kind kind, QWidget *parent) : QWidget(parent), m_kind(kind) {
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Maximum);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
}

static QString footPicture(const Skin &k) { return k.art.isEmpty() ? "SpaceDish" : k.picture("Foot"); }

void SkinFoot::restyle(int width, int room, int free) {
    const Skin *k = Theme::get().skin();
    int high = 0;
    if (k && k->paper) {
        // it fills what the rows leave; with many pages a strip of the scene stays, and the list scrolls over it
        const int whole = heightFor(k->picture(m_kind == Bags ? "Scene" : "Foot"), width);
        if (m_kind == Bags) high = free >= whole / 2 ? std::min(whole, free) : 0;
        else if (room > 560) high = std::min(whole, std::max(free, int(room * 0.28)));
    } else if (k && k->foot && m_kind == Pages && room > 640) { // in a low window the list needs the room
        high = std::min(heightFor(footPicture(*k), width), int(room * 0.32));
    }
    if (high != m_high) {
        m_high = high;
        setMaximumHeight(high);
        updateGeometry();
    }
    setVisible(high > 0);
    update();
}

void SkinFoot::paintEvent(QPaintEvent *) {
    const Skin *k = Theme::get().skin();
    if (!k) return;
    QPainter g(this);
    const double dpr = devicePixelRatioF();
    if (k->paper) {
        const QString name = k->picture(m_kind == Bags ? "Scene" : "Foot");
        const QSize whole(width(), heightFor(name, width()));
        if (m_kind == Bags && !k->rainy) {
            // smaller where there is less room
            const double part = std::min(1.0, double(height()) / whole.height());
            const QSize size = (QSizeF(whole) * part).toSize();
            g.drawPixmap(QPoint(0, height() - size.height()), skin::drawing(name, size, dpr));
            return;
        }
        // the sky goes over into the column
        QPixmap sky((QSizeF(size()) * dpr).toSize());
        sky.setDevicePixelRatio(dpr);
        sky.fill(Qt::transparent);
        QPainter p(&sky);
        p.drawPixmap(QPoint(0, height() - whole.height()), skin::drawing(name, whole, dpr));
        p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        QLinearGradient in(0, 0, 0, std::min(90, height() / 3));
        in.setColorAt(0, QColor(0, 0, 0, 0));
        in.setColorAt(1, QColor(0, 0, 0, 255));
        p.fillRect(rect(), in);
        p.end();
        if (m_kind == Pages) {
            g.fillRect(rect(), with(k->side, 1));
            skin::grain(g, rect(), mapFrom(window(), QPoint(0, 0)));
        }
        g.drawPixmap(QPoint(0, 0), sky);
        return;
    }
    if (!k->foot) return;
    clipped(g, *k, rect(), [&] {
        if (k->boxed) g.fillRect(rect(), QColor::fromRgb(k->fill));
        skin::cover(g, rect(), footPicture(*k), k->footAnchor);
        if (!k->boxed) {
            // no hard edge where the scene meets the list
            QLinearGradient down(0, 0, 0, 36);
            down.setColorAt(0, with(k->wall[1], 1));
            down.setColorAt(1, with(k->wall[1], 0));
            g.fillRect(0, 0, width(), 36, down);
        }
    });
}

// ---------------------------------------------------------------- the top bar

QSize BookLabel::sizeHint() const {
    QSize s = QLabel::sizeHint();
    if (Theme::get().skin()) s.setWidth(std::min(s.width() + 2, 420));
    return s;
}

QSize BookLabel::minimumSizeHint() const {
    return Theme::get().skin() ? QSize(40, QLabel::minimumSizeHint().height()) : QLabel::minimumSizeHint();
}

void BookLabel::paintEvent(QPaintEvent *e) {
    if (!Theme::get().skin()) { QLabel::paintEvent(e); return; }
    QPainter g(this);
    g.setPen(palette().color(QPalette::WindowText));
    g.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter | Qt::AlignAbsolute, fontMetrics().elidedText(text(), Qt::ElideRight, width()));
}

void RibbonTabs::paintEvent(QPaintEvent *e) {
    const Theme &th = Theme::get();
    const Skin *k = th.skin();
    if (!k) { QTabBar::paintEvent(e); return; }
    QRect all;
    for (int i = 0; i < count(); ++i)
        if (isTabVisible(i)) all |= tabRect(i);
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing);
    // the capsule behind them
    const double line = std::min(k->line, 1.8);
    const QRectF back = QRectF(all).adjusted(1, 1, -1, -1);
    g.setPen(QPen(k->paper ? QBrush(with(k->bandLine, 0.6)) : k->edgeBrush(back), line));
    g.setBrush(with(k->head.value_or(k->fill), k->boxed ? 1 : 0.88));
    const QRectF ring = back.adjusted(line / 2, line / 2, -line / 2, -line / 2);
    g.drawRoundedRect(ring, ring.height() / 2, ring.height() / 2);
    const QColor accent = k->tab ? QColor::fromRgb(*k->tab) : th.accent();
    for (int i = 0; i < count(); ++i) {
        if (!isTabVisible(i)) continue;
        const bool open = i == currentIndex();
        const QRectF r = QRectF(tabRect(i)).adjusted(6, 6, -6, -6);
        if (open) {
            const double q = k->cut > 0 ? 10 : r.height() / 2;
            g.setBrush(Qt::NoBrush);
            for (int glow = 5; glow > 0; --glow) {
                QColor c = accent;
                c.setAlphaF(0.55f * float(6 - glow) / 14);
                g.setPen(QPen(c, 2));
                g.drawRoundedRect(r.adjusted(-glow, -glow, glow, glow), q + glow, q + glow);
            }
            g.setPen(Qt::NoPen);
            g.setBrush(accent);
            g.drawRoundedRect(r, q, q);
            QLinearGradient sheen(r.topLeft(), r.bottomLeft());
            sheen.setColorAt(0, QColor(255, 255, 255, 31));
            sheen.setColorAt(1, QColor(0, 0, 0, 41));
            g.setBrush(sheen);
            g.drawRoundedRect(r, q, q);
        }
        QFont f = font();
        f.setWeight(open ? QFont::DemiBold : QFont::Normal);
        g.setFont(f);
        g.setPen(open ? (k->tabInk ? QColor::fromRgb(*k->tabInk) : th.onAccent()) : with(k->headInk.value_or(th.p().ink), 0.88));
        g.drawText(r, Qt::AlignCenter, tabText(i));
    }
}

// ---------------------------------------------------------------- the page

namespace {
/// The frame over the edges of the page. Its mask leaves the page itself free.
class Edge : public QWidget {
public:
    Edge(QWidget *parent) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        const Skin *k = Theme::get().skin();
        if (!k) return;
        QPainter g(this);
        const QRectF r = rect();
        // the wall in the four corners
        QPainterPath corners;
        corners.setFillRule(Qt::OddEvenFill);
        corners.addRect(r);
        corners.addPath(k->shape(r, 1.5));
        g.save();
        g.setClipPath(corners);
        skin::wall(g, this, rect());
        g.restore();
        k->frame(g, r, 1.5, 0, 2.2, 0.55);
        if (k->inner) {
            g.setPen(QPen(with(k->inner, 0.75), 1));
            g.drawPath(k->shape(r, 1.5, 0, k->line + 3.5));
        }
    }
};
} // namespace

PageFrame::PageFrame(PageView *view, QWidget *parent) : QWidget(parent), m_view(view) {
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->addWidget(view);
    m_edge = new Edge(this);
    m_edge->hide();
    // the lines beside the page go with it
    auto beside = [this] { if (Theme::get().skin()) update(0, 0, m_view->x(), height()); };
    auto above = [this] { if (Theme::get().skin()) update(0, 0, width(), m_view->y()); };
    connect(view, &PageView::stateChanged, this, [this, beside, above] {
        beside();
        above();
        // another page can have another colour
        if (const QColor now = m_view->paperColor(); now != m_paper) { m_paper = now; if (Theme::get().skin()) update(); }
    });
    connect(view->horizontalScrollBar(), &QScrollBar::valueChanged, this, above);
    connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, beside);
    view->viewport()->installEventFilter(this);
}

// The room around the frame.
static constexpr QMargins kAround{0, 5, 5, 5};

// How far in the page starts. Its own corners stay clear of the frame's: Qt moves the picture of a page that
// nothing lies over when it is scrolled, and draws all of it again when something does.
static QMargins inside(const Skin &k) {
    const double thin = k.line + (k.inner ? 4.2 : 0.6), deep = k.line + 2.2, c = k.cut * 1.5, r = k.round * 1.5;
    const double clear = c > 0 ? c / 2 + deep * 0.71 : r > 0 ? r - (r - deep) * 0.70 : 0;
    const int near = int(std::ceil(std::max(thin, clear))) + 1;
    const int bars = int(std::ceil(std::max(thin, clear - 11))) + 1; // the scroll bars are there
    return {near, near, bars, bars};
}

void PageFrame::restyle() {
    const Skin *k = Theme::get().skin();
    layout()->setContentsMargins(k ? kAround + inside(*k) : QMargins());
    layout()->activate();
    m_edge->setVisible(k != nullptr);
    place();
    update();
}

void PageFrame::place() {
    const Skin *k = Theme::get().skin();
    if (!k) return;
    const QRect r = rect().marginsRemoved(kAround);
    m_edge->setGeometry(r);
    const QWidget *vp = m_view->viewport();
    const QRect page(vp->mapTo(this, QPoint(0, 0)) - r.topLeft(), vp->size());
    QRegion mask = QRegion(QRect(QPoint(0, 0), r.size())) - page;
    // without scroll bars a corner can lie over the page
    const QPainterPath clear = k->shape(QRectF(QPointF(0, 0), r.size()), 1.5, 0, k->line + 2.2);
    const int c = int(std::ceil(std::max(k->cut, k->round) * 1.5)) + 1;
    for (const QPoint &p : {page.topLeft(), page.topRight(), page.bottomLeft(), page.bottomRight()})
        if (!clear.contains(QPointF(p))) mask += QRect(p.x() < r.width() / 2 ? 0 : r.width() - c, p.y() < r.height() / 2 ? 0 : r.height() - c, c, c);
    m_edge->setMask(mask);
    const int in = int(std::ceil(k->line));
    m_view->setBeyond(k->paper ? r.bottomRight() - QPoint(in, in) - (r.topLeft() + page.bottomRight()) : QPoint());
    m_edge->raise();
}

bool PageFrame::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::Resize || e->type() == QEvent::Move) place();
    return QWidget::eventFilter(o, e);
}

void PageFrame::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    place();
}

void PageFrame::paintEvent(QPaintEvent *) {
    const Skin *k = Theme::get().skin();
    if (!k) return;
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing);
    const QRectF r = rect().marginsRemoved(kAround);
    const QPainterPath shape = k->shape(r, 1.5, 0, 0.5);
    g.fillPath(shape, m_view->paperColor());
    const QWidget *vp = m_view->viewport();
    const QPoint at = vp->mapTo(this, QPoint(0, 0));
    g.setClipPath(shape);
    g.translate(at);
    if (k->paper) m_view->paintPaper(&g, r.translated(-at));
    m_view->paintBeyond(&g, QRectF(r.left() - at.x(), 0, at.x() - r.left(), vp->height()));
    m_view->paintBeyond(&g, QRectF(r.left() - at.x(), r.top() - at.y(), at.x() - r.left() + vp->width(), at.y() - r.top()));
    if (k->paper) m_view->paintCorner(&g);
}

} // namespace sn
