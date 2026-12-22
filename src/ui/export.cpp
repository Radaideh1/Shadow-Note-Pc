// Print / PDF: only the A4 sheets that have something on them, numbered down each column first.
// Ink, rule lines and text stay vector; PDF pages are drawn as sharp pictures (300 dpi).
#include "canvas/pageview.h"
#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QTextBlock>
#include <QPrinter>
#include <QSet>
#include <cmath>

namespace sn {

struct Cell { QRectF area; bool pdf; int pdfIndex; };

static QList<Cell> exportCells(const PageView &v, const QList<PdfRect> &pdfs, const QHash<QString, double> &heights) {
    const PageData &d = v.data();
    QList<Cell> out;
    if (v.isPdfPage()) {
        for (int i = 0; i < pdfs.size(); ++i) out << Cell{pdfs[i].rect, true, i};
        return out;
    }
    const QSizeF cell = a4Cell(v.paper());
    QSet<QPair<int, int>> used; // column, row
    auto add = [&](const QRectF &r) {
        if (r.width() <= 0 || r.height() <= 0) return;
        for (int c = std::max(0, int(r.left() / cell.width())); c <= int((r.right() - 0.01) / cell.width()); ++c)
            for (int row = std::max(0, int(r.top() / cell.height())); row <= int((r.bottom() - 0.01) / cell.height()); ++row)
                used.insert({c, row});
    };
    for (const Stroke &s : d.strokes) add(s.box);
    for (const QJsonObject &b : d.blocks)
        if (!rich::isEmpty(b.value("html").toString())) add(blockRect(b, heights.value(b.value("id").toString(), 60)));
    for (const QJsonObject &o : d.images) add(imageRect(o));
    for (const PdfRect &r : pdfs) add(r.rect);
    QList<QPair<int, int>> list(used.begin(), used.end());
    std::sort(list.begin(), list.end()); // column first: 1 4 7 …
    for (const auto &c : list) out << Cell{QRectF(c.first * cell.width(), c.second * cell.height(), cell.width(), cell.height()), false, -1};
    return out;
}

void printPage(Library *lib, const PageView &v, QPrinter &printer) {
    Q_UNUSED(lib);
    const PageData &d = v.data();
    const QList<PdfRect> pdfs = pdfRects(d.pdfs, v.isPdfPage());

    // text laid out for white paper
    const QString rule = v.paper().value("rule").toString();
    const rich::Style style{QColor("#1d1d1f"), QColor("#8a6a10"), QColor("#6e6e73"), 18, ruleSpacing(rule)};
    struct Text { std::unique_ptr<QTextDocument> doc; QPointF at; };
    std::vector<Text> texts;
    QHash<QString, double> heights;
    for (const QJsonObject &b : d.blocks) {
        auto doc = std::make_unique<QTextDocument>();
        rich::load(doc.get(), b.value("html").toString(), style);
        doc->setTextWidth(std::max(60.0, b.value("w").toDouble(300)));
        // text made for dark pages gets print colours
        for (auto block = doc->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextFragment fr = it.fragment();
                QTextCharFormat cf = fr.charFormat();
                if (!cf.hasProperty(QTextFormat::ForegroundBrush)) continue;
                cf.setForeground(printColor(cf.foreground().color()));
                QTextCursor c(doc.get());
                c.setPosition(fr.position());
                c.setPosition(fr.position() + fr.length(), QTextCursor::KeepAnchor);
                c.setCharFormat(cf);
            }
        heights.insert(b.value("id").toString(), doc->size().height());
        texts.push_back({std::move(doc), QPointF(b.value("x").toDouble(), b.value("y").toDouble())});
    }

    QList<Cell> cells = exportCells(v, pdfs, heights);
    if (cells.isEmpty()) {
        const QSizeF c = a4Cell(v.paper());
        cells << Cell{QRectF(0, 0, c.width(), c.height()), false, -1};
    }
    int from = 0, to = int(cells.size()) - 1;
    if (printer.printRange() == QPrinter::PageRange && printer.fromPage() > 0) {
        from = std::min(to, printer.fromPage() - 1);
        to = std::min(to, std::max(printer.toPage(), printer.fromPage()) - 1);
    }

    QPainter g;
    if (!g.begin(&printer)) return;
    for (int i = from; i <= to; ++i) {
        const Cell &cell = cells[i];
        if (i > from) printer.newPage();
        g.save();
        const QRectF paper = printer.pageLayout().fullRectPixels(printer.resolution());
        const double k = std::min(paper.width() / cell.area.width(), paper.height() / cell.area.height());
        g.translate((paper.width() - cell.area.width() * k) / 2, (paper.height() - cell.area.height() * k) / 2);
        g.scale(k, k);
        g.translate(-cell.area.topLeft());
        g.setClipRect(cell.area);
        g.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        if (!cell.pdf) paintRules(g, cell.area, v.paper(), true);
        for (const PdfRect &r : pdfs) {
            if (!r.rect.intersects(cell.area)) continue;
            const QSize size((r.points * (300.0 / 72)).toSize());
            const QImage img = PdfStore::get().renderNow(r.file, r.index, size);
            g.fillRect(r.rect, Qt::white);
            if (!img.isNull()) g.drawImage(r.rect, img);
        }
        auto images = [&](bool back) {
            for (const QJsonObject &o : d.images)
                if (bool(o.value("back").toInt()) == back && imageRect(o).intersects(cell.area)) paintImage(g, o, true);
        };
        auto ink = [&](bool hl) {
            g.save();
            if (hl) g.setOpacity(0.38);
            for (const Stroke &s : d.strokes) {
                if (s.hl != hl || !s.box.intersects(cell.area)) continue;
                Stroke p = s;
                const QColor c = p.color == "auto" ? QColor("#1d1d1f") : printColor(QColor(p.color));
                p.color = p.hl ? s.color : c.name(); // highlighters keep their colour
                paintStroke(g, p, QColor("#1d1d1f"));
            }
            g.restore();
        };
        images(true);
        ink(true);
        images(false);
        for (const Text &t : texts) {
            g.save();
            g.translate(t.at);
            QAbstractTextDocumentLayout::PaintContext ctx;
            ctx.palette.setColor(QPalette::Text, QColor("#1d1d1f"));
            t.doc->documentLayout()->draw(&g, ctx);
            g.restore();
        }
        ink(false);
        g.restore();
    }
    g.end();
}

} // namespace sn
