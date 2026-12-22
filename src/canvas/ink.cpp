#include "ink.h"
#include "core/library.h"
#include <QJsonArray>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace sn {

Stroke Stroke::fromJson(const QJsonObject &o) {
    Stroke s;
    s.raw = o;
    const QJsonArray a = o.value("p").toArray();
    const int n = int(a.size() - a.size() % 3);
    s.p.reserve(n);
    for (int i = 0; i < n; ++i) s.p << a[i].toDouble();
    s.raw.remove("p");
    s.color = o.value("c").toString("auto");
    s.w = std::clamp(o.value("w").toDouble(2), 0.3, 60.0);
    s.hl = o.value("t").toString() == "hl";
    s.straight = o.value("s").toInt() != 0 || o.value("s").toBool();
    s.noPressure = o.value("np").toInt() != 0 || o.value("np").toBool();
    s.updateBox();
    return s;
}

Stroke Stroke::make(bool hl, const QString &color, double w) {
    Stroke s;
    s.hl = hl;
    s.color = color;
    s.w = w;
    s.raw = {{"id", newId()}, {"t", hl ? "hl" : "pen"}, {"c", color}, {"w", w}};
    return s;
}

QJsonObject Stroke::toJson() const {
    QJsonObject o = raw;
    QJsonArray a;
    for (double v : p) a.append(v);
    o.insert("p", a);
    if (straight) o.insert("s", 1);
    if (noPressure) o.insert("np", 1);
    return o;
}

void Stroke::add(double x, double y, double pressure) {
    p << std::round(x * 10) / 10 << std::round(y * 10) / 10 << std::round(pressure * 100) / 100;
}

void Stroke::updateBox() {
    if (p.size() < 3) { box = {}; return; }
    double x0 = p[0], x1 = p[0], y0 = p[1], y1 = p[1];
    for (qsizetype i = 3; i + 1 < p.size(); i += 3) {
        x0 = std::min(x0, p[i]); x1 = std::max(x1, p[i]);
        y0 = std::min(y0, p[i + 1]); y1 = std::max(y1, p[i + 1]);
    }
    const double m = w * 0.9 + 1;
    box = QRectF(x0 - m, y0 - m, x1 - x0 + 2 * m, y1 - y0 + 2 * m);
}

void Stroke::translate(double dx, double dy) {
    for (qsizetype i = 0; i + 1 < p.size(); i += 3) {
        p[i] = std::round((p[i] + dx) * 10) / 10;
        p[i + 1] = std::round((p[i + 1] + dy) * 10) / 10;
    }
    box.translate(dx, dy);
}

void Stroke::setColor(const QString &c) {
    color = c;
    raw.insert("c", c);
}

static double segmentDistance(const QPointF &p, const QPointF &a, const QPointF &b) {
    const QPointF d = b - a;
    const double l = d.x() * d.x() + d.y() * d.y();
    double t = l > 0 ? ((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / l : 0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(p.x() - a.x() - t * d.x(), p.y() - a.y() - t * d.y());
}

bool Stroke::near(const QPointF &at, double r) const {
    const double reach = r + w / 2;
    if (!box.adjusted(-r, -r, r, r).contains(at)) return false;
    if (count() == 1) return std::hypot(at.x() - p[0], at.y() - p[1]) <= reach;
    for (int i = 1; i < count(); ++i)
        if (segmentDistance(at, pt(i - 1), pt(i)) <= reach) return true;
    return false;
}

bool Stroke::split(const QPointF &at, double r, QList<Stroke> *parts) const {
    if (!near(at, r)) return false;
    // straight lines are filled with points first, so a part of them can be rubbed out
    QList<double> src = p;
    if (straight) {
        src.clear();
        for (int i = 0; i < count(); ++i) {
            if (i) {
                const QPointF a = pt(i - 1), b = pt(i);
                const int n = int(std::hypot(b.x() - a.x(), b.y() - a.y()) / 3);
                for (int k = 1; k < n; ++k) {
                    const QPointF q = a + (b - a) * (double(k) / n);
                    src << q.x() << q.y() << p[i * 3 + 2];
                }
            }
            src << p[i * 3] << p[i * 3 + 1] << p[i * 3 + 2];
        }
    }
    QList<double> run;
    auto close = [&] {
        if (run.size() >= 6) {
            Stroke part = *this;
            part.raw.insert("id", newId());
            part.p = run;
            part.updateBox();
            parts->append(part);
        }
        run.clear();
    };
    for (qsizetype i = 0; i + 2 < src.size(); i += 3) {
        if (std::hypot(src[i] - at.x(), src[i + 1] - at.y()) <= r + w / 2) close();
        else run << src[i] << src[i + 1] << src[i + 2];
    }
    close();
    return true;
}

static double widthFor(double w, double pressure) { return w * std::clamp(0.35 + 1.3 * pressure, 0.35, 1.65); }

static QPainterPath runPath(const Stroke &s, int a, int b, bool sharp) {
    const int n = s.count();
    auto at = [&](int i) { return s.pt(std::clamp(i, 0, n - 1)); };
    QPainterPath path(at(a));
    if (b <= a) {
        path.lineTo(at(a) + QPointF(0.01, 0));
    } else if (sharp) {
        for (int i = a + 1; i <= b; ++i) path.lineTo(at(i));
    } else {
        for (int i = a + 1; i <= b; ++i)
            path.cubicTo(at(i - 1) + (at(i) - at(i - 2)) / 6, at(i) - (at(i + 1) - at(i - 1)) / 6, at(i));
    }
    return path;
}

void paintStroke(QPainter &g, const Stroke &s, const QColor &ink) {
    const int n = s.count();
    if (!n) return;
    QColor c = s.color == "auto" ? ink : QColor(s.color);
    if (!c.isValid()) c = ink;
    QPen pen(c, s.w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    auto draw = [&](int a, int b, double width, bool sharp) {
        pen.setWidthF(width);
        g.strokePath(runPath(s, a, b, sharp), pen);
    };
    if (s.straight) { draw(0, n - 1, s.w, true); return; }
    if (s.hl || s.noPressure || n < 2) {
        draw(0, n - 1, n < 2 && !s.hl && !s.noPressure ? widthFor(s.w, s.p[2]) : s.w, false);
        return;
    }
    // runs of nearly equal width, each one path
    const double step = std::max(0.22, s.w * 0.12);
    int start = 0;
    double level = -1;
    for (int i = 1; i < n; ++i) {
        const double raw = widthFor(s.w, (s.p[i * 3 - 1] + s.p[i * 3 + 2]) / 2);
        const double w = std::max(0.35, std::round(raw / step) * step);
        if (level < 0) {
            level = w;
            start = i - 1;
        } else if (std::abs(raw - level) > step * 0.85 && w != level) {
            draw(start, i - 1, level, false);
            start = i - 1;
            level = w;
        }
    }
    draw(start, n - 1, level, false);
}

QColor printColor(const QColor &c) {
    const double r = c.redF(), g = c.greenF(), b = c.blueF();
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b}), l = (mx + mn) / 2;
    const double sat = mx == mn ? 0 : (mx - mn) / (1 - std::abs(2 * l - 1));
    if (l > 0.7 && sat < 0.35) return QColor(29, 29, 31, c.alpha());
    if (l > 0.78) return QColor::fromRgbF(float(r * 0.55), float(g * 0.55), float(b * 0.55), c.alphaF());
    return c;
}

namespace shapes {

double length(const QPolygonF &pts) {
    double l = 0;
    for (qsizetype i = 1; i < pts.size(); ++i) l += std::hypot(pts[i].x() - pts[i - 1].x(), pts[i].y() - pts[i - 1].y());
    return l;
}

bool isScribble(const QPolygonF &pts) {
    if (pts.size() < 8) return false;
    const QRectF b = pts.boundingRect();
    const double span = std::max(b.width(), b.height());
    if (span < 18 || length(pts) < 2.6 * span) return false;
    const bool alongX = b.width() >= b.height();
    int turns = 0, dir = 0;
    double travelled = 0;
    for (qsizetype i = 1; i < pts.size(); ++i) {
        const double d = alongX ? pts[i].x() - pts[i - 1].x() : pts[i].y() - pts[i - 1].y();
        if (std::abs(d) < 0.3) continue;
        const int s = d > 0 ? 1 : -1;
        if (!dir) { dir = s; travelled = std::abs(d); }
        else if (s == dir) travelled += std::abs(d);
        else if (travelled >= 5) { ++turns; dir = s; travelled = std::abs(d); }
        else travelled += std::abs(d);
    }
    return turns >= 4;
}

QList<QPolygonF> make(const QString &shape, const QPointF &a, const QPointF &b, double width) {
    if (shape == "arrow") {
        const double len = std::hypot(b.x() - a.x(), b.y() - a.y());
        if (len <= 0.5) return {QPolygonF{a, b}};
        const double head = std::min(std::max(len * 0.22, 10 + width * 2), 34.0);
        const double ang = std::atan2(b.y() - a.y(), b.x() - a.x());
        const QPointF l = b - QPointF(std::cos(ang - 0.5), std::sin(ang - 0.5)) * head;
        const QPointF r = b - QPointF(std::cos(ang + 0.5), std::sin(ang + 0.5)) * head;
        return {QPolygonF{a, b}, QPolygonF{l, b}, QPolygonF{r, b}};
    }
    if (shape == "rectangle") {
        const QRectF q = QRectF(a, b).normalized();
        return {QPolygonF{q.topLeft(), q.topRight()}, QPolygonF{q.topRight(), q.bottomRight()},
                QPolygonF{q.bottomRight(), q.bottomLeft()}, QPolygonF{q.bottomLeft(), q.topLeft()}};
    }
    if (shape == "ellipse") {
        const QPointF c = (a + b) / 2;
        const double rx = std::abs(b.x() - a.x()) / 2, ry = std::abs(b.y() - a.y()) / 2;
        QPolygonF ring;
        for (int i = 0; i <= 72; ++i) {
            const double t = i / 72.0 * 2 * M_PI;
            ring << c + QPointF(rx * std::cos(t), ry * std::sin(t));
        }
        return {ring};
    }
    return {QPolygonF{a, b}};
}

} // namespace shapes
} // namespace sn
