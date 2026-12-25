// Formulas: LaTeX maths (what ChatGPT and other assistants write) laid out as shapes that stay sharp at any size.
#pragma once
#include <QPainterPath>
#include <QString>

class QPainter;

namespace sn::tex {

struct Formula {
    QPainterPath glyphs, rules; // the letters, and the lines drawn with them; the baseline is y = 0
    double width = 0, ascent = 0, descent = 0;
};

/// The formula at a letter size in pixels. `display`: on a line of its own, with full-size fractions and limits.
const Formula &layout(const QString &tex, double size, bool display);
/// Draws it with its baseline starting at `at`.
void paint(QPainter &g, const Formula &f, QPointF at, const QColor &color);
/// Undo the extra backslashes that copying through Markdown leaves behind.
QString tidy(const QString &tex);

} // namespace sn::tex
