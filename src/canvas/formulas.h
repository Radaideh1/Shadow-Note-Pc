// Formulas inside a text document.
#pragma once
#include "richtext.h"
#include "tex.h"
#include <QPainter>
#include <QTextObjectInterface>
#include <algorithm>

namespace sn::rich {

/// Draws formulas where the text has them, standing on its baseline.
class Formulas : public QObject, public QTextObjectInterface {
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)
public:
    static Formulas *get() { static auto *one = new Formulas; return one; }

    struct Place { const tex::Formula *f; double scale, ascent, height, width; };
    static Place place(const QTextDocument *doc, const QTextCharFormat &cf) {
        const bool own = cf.boolProperty(TexLineProp);
        const int px = cf.intProperty(QTextFormat::FontPixelSize);
        const double size = (px ? px : doc->defaultFont().pixelSize()) * 1.12;
        const tex::Formula &f = tex::layout(cf.stringProperty(TexProp), size, own);
        // one wider than the box is drawn smaller
        const double room = doc->textWidth() > 60 ? doc->textWidth() - 6 : 1e6;
        const double k = std::max(0.4, std::min(1.0, room / f.width)), pad = own ? size * 0.35 : 1;
        // Qt centres an object on half the height of an x: height enough on both sides brings our baseline to its own
        const double q = QFontMetrics(cf.font()).xHeight() / 2.0;
        const double up = f.ascent * k + pad, down = f.descent * k + pad;
        const double ascent = std::max(up, down + q);
        return {&f, k, ascent, 2 * ascent - q, f.width * k + 3};
    }
    QSizeF intrinsicSize(QTextDocument *doc, int, const QTextFormat &format) override {
        const Place p = place(doc, format.toCharFormat());
        return {p.width, p.height};
    }
    void drawObject(QPainter *g, const QRectF &rect, QTextDocument *doc, int, const QTextFormat &format) override {
        const QTextCharFormat cf = format.toCharFormat();
        const Place p = place(doc, cf);
        const QColor ink = cf.hasProperty(QTextFormat::ForegroundBrush) ? cf.foreground().color() : cf.colorProperty(TexInkProp);
        g->save();
        if (cf.hasProperty(QTextFormat::BackgroundBrush)) g->fillRect(rect, cf.background());
        g->translate(rect.left() + 1.5, rect.top() + p.ascent);
        g->scale(p.scale, p.scale);
        tex::paint(*g, *p.f, {0, 0}, ink);
        g->restore();
    }
};

} // namespace sn::rich
