// Ink: the stroke record and how it is drawn (same formulas as the web and iPad versions).
#pragma once
#include <QColor>
#include <QJsonObject>
#include <QList>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

namespace sn {

struct Stroke {
    QJsonObject raw; // everything except "p", so unknown fields survive
    QList<double> p; // x, y, pressure
    QString color = "auto";
    double w = 3.5;
    bool hl = false, straight = false, noPressure = false;
    QRectF box; // including the line width

    static Stroke fromJson(const QJsonObject &o);
    static Stroke make(bool hl, const QString &color, double w);
    QJsonObject toJson() const;
    int count() const { return int(p.size() / 3); }
    QPointF pt(int i) const { return {p[i * 3], p[i * 3 + 1]}; }
    void add(double x, double y, double pressure);
    void updateBox();
    void translate(double dx, double dy);
    void setColor(const QString &c);
    bool near(const QPointF &at, double r) const;
    /// Cut away what lies within r of `at`; returns the remaining pieces (empty list: nothing left).
    bool split(const QPointF &at, double r, QList<Stroke> *parts) const;
};

/// Draws one stroke. `ink` is what "auto" means here.
void paintStroke(QPainter &g, const Stroke &s, const QColor &ink);
/// A colour for white paper: light greys and white turn near-black, very light colours get darker.
QColor printColor(const QColor &c);

namespace shapes {
/// A quick back-and-forth scribble (at least 4 turns along its long side).
bool isScribble(const QPolygonF &pts);
double length(const QPolygonF &pts);
/// The lines that make a shape dragged from a to b.
QList<QPolygonF> make(const QString &shape, const QPointF &a, const QPointF &b, double width);
} // namespace shapes

} // namespace sn
