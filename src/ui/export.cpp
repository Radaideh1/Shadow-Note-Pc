// Print / PDF: only the A4 sheets that have something on them, numbered down each column first.
// Ink, rule lines and text stay vector. Saving as PDF keeps the PDF pages vector too: the writing is drawn on
// its own and qpdf puts the source pages under it. On paper they are drawn as sharp pictures (300 dpi).
#include "canvas/pageview.h"
#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QTextBlock>
#include <QPrinter>
#include <QRegion>
#include <QSet>
#include <QTemporaryDir>
#include <QTextTable>
#include <cmath>
#ifdef SN_QPDF
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFWriter.hh>
#include <map>
#include <memory>
#endif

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
    for (const QJsonObject &o : d.images)
        if (!standsInText(o)) add(imageRect(o));
    for (const PdfRect &r : pdfs) add(r.rect);
    QList<QPair<int, int>> list(used.begin(), used.end());
    // in the order of the numbers on the sheets
    int columns = 6;
    for (const auto &c : std::as_const(list)) columns = std::max(columns, c.first + 1);
    std::sort(list.begin(), list.end(), [columns](const QPair<int, int> &a, const QPair<int, int> &b) {
        return sheetNumber(a.first, a.second, columns) < sheetNumber(b.first, b.second, columns);
    });
    for (const auto &c : list) out << Cell{QRectF(c.first * cell.width(), c.second * cell.height(), cell.width(), cell.height()), false, -1};
    return out;
}

/// Where a source PDF page goes on an output sheet, in fractions of the sheet (origin top-left).
struct Under { int sheet; QString file; int index; QRectF at, clip; };

/// Shading picked for a dark page is made light, or black words would be lost on it.
static void printTables(QTextFrame *frame) {
    for (QTextFrame *f : frame->childFrames()) {
        if (auto *t = qobject_cast<QTextTable *>(f))
            for (int r = 0; r < t->rows(); ++r)
                for (int c = 0; c < t->columns(); ++c) {
                    QTextTableCell cell = t->cellAt(r, c);
                    if (cell.row() != r || cell.column() != c || cell.format().background().style() == Qt::NoBrush) continue;
                    QTextCharFormat cf = cell.format();
                    QColor q = cf.background().color();
                    const double k = q.alphaF();
                    auto mix = [&](int v) { return int(255 - (255 - v) * k); };
                    q = QColor(mix(q.red()), mix(q.green()), mix(q.blue()));
                    if (q.lightness() < 170) q.setHsl(q.hslHue(), q.hslSaturation(), 215);
                    cf.setBackground(q);
                    cell.setFormat(cf);
                }
        printTables(f);
    }
}

/// Paints the sheets. With `under`, PDF pages are left out and noted there instead.
static bool paintSheets(const PageView &v, QPrinter &printer, QList<Under> *under) {
    const PageData &d = v.data();
    const QList<PdfRect> pdfs = pdfRects(d.pdfs, v.isPdfPage());

    // text laid out for white paper
    const rich::Style style{QColor("#1d1d1f"), QColor("#8a6a10"), QColor("#6e6e73"), 18, kTextLine};
    struct Text { std::unique_ptr<QTextDocument> doc; QPointF at; };
    std::vector<Text> texts;
    QHash<QString, double> heights;
    for (const QJsonObject &b : d.blocks) {
        auto doc = std::make_unique<QTextDocument>();
        rich::load(doc.get(), b.value("html").toString(), ownStyle(b, style));
        for (const QJsonObject &o : d.images)
            if (o.value("in") == b.value("id")) rich::givePicture(doc.get(), o);
        doc->setTextWidth(std::max(60.0, b.value("w").toDouble(300)));
        code::dress(doc.get(), true);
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
        printTables(doc->rootFrame());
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
    if (!g.begin(&printer)) return false;
    for (int i = from; i <= to; ++i) {
        const Cell &cell = cells[i];
        if (i > from) printer.newPage();
        g.save();
        const QRectF paper = printer.pageLayout().fullRectPixels(printer.resolution());
        const double k = std::min(paper.width() / cell.area.width(), paper.height() / cell.area.height());
        const QPointF origin((paper.width() - cell.area.width() * k) / 2, (paper.height() - cell.area.height() * k) / 2);
        g.translate(origin);
        g.scale(k, k);
        g.translate(-cell.area.topLeft());
        g.setClipRect(cell.area);
        g.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        if (!cell.pdf) {
            g.save();
            if (under) { // nothing of ours may cover the source page that goes underneath
                QRegion keep(cell.area.toAlignedRect());
                for (const PdfRect &r : pdfs) keep -= r.rect.toAlignedRect();
                g.setClipRegion(keep, Qt::IntersectClip);
            }
            paintRules(g, cell.area, v.paper(), Qt::white, true);
            g.restore();
        }
        for (const PdfRect &r : pdfs) {
            if (!r.rect.intersects(cell.area)) continue;
            if (under) {
                auto onSheet = [&](const QRectF &s) {
                    return QRectF((origin.x() + (s.x() - cell.area.x()) * k) / paper.width(),
                                  (origin.y() + (s.y() - cell.area.y()) * k) / paper.height(),
                                  s.width() * k / paper.width(), s.height() * k / paper.height());
                };
                under->append({i - from, r.file, r.index, onSheet(r.rect), onSheet(cell.area)});
                continue;
            }
            const QSize size((r.points * (300.0 / 72)).toSize());
            const QImage img = PdfStore::get().renderNow(r.file, r.index, size);
            g.fillRect(r.rect, Qt::white);
            if (!img.isNull()) g.drawImage(r.rect, img);
        }
        auto images = [&](bool back) {
            for (const QJsonObject &o : d.images)
                if (!standsInText(o) && bool(o.value("back").toInt()) == back && imageRect(o).intersects(cell.area)) paintImage(g, o, true);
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
            code::paintCards(&g, t.doc.get(), true, false);
            t.doc->documentLayout()->draw(&g, ctx);
            g.restore();
        }
        ink(false);
        g.restore();
    }
    return g.end();
}

#ifdef SN_QPDF
/// The sheets of `overlay` with the source PDF pages placed under their writing.
static void compose(Library *lib, const QString &overlay, const QList<Under> &under, const QString &out) {
    std::map<QString, std::unique_ptr<QPDF>> sources; // must live until the file is written
    // qpdf keeps the pointers it is given for file names, so the bytes must stay alive too
    const QByteArray overlayName = overlay.toUtf8(), outName = out.toUtf8();
    std::map<QString, QByteArray> sourceNames;
    QPDF pdf;
    pdf.processFile(overlayName.constData());
    auto sheets = QPDFPageDocumentHelper(pdf).getAllPages();
    for (int s = 0; s < int(sheets.size()); ++s) {
        QPDFPageObjectHelper sheet = sheets[size_t(s)];
        const auto box = sheet.getAttribute("/MediaBox", false).getArrayAsRectangle();
        const double w = box.urx - box.llx, h = box.ury - box.lly;
        auto rect = [&](const QRectF &f) { // PDF counts from the bottom
            return QPDFObjectHandle::Rectangle(box.llx + f.left() * w, box.ury - f.bottom() * h,
                                               box.llx + f.right() * w, box.ury - f.top() * h);
        };
        QPDFObjectHandle resources = sheet.getAttribute("/Resources", true);
        std::string content;
        for (const Under &u : under) {
            if (u.sheet != s) continue;
            auto &src = sources[u.file];
            if (!src) {
                src = std::make_unique<QPDF>();
                src->processFile((sourceNames[u.file] = lib->filePath(u.file).toUtf8()).constData());
                QPDFPageDocumentHelper(*src).flattenAnnotations();
            }
            const auto pages = QPDFPageDocumentHelper(*src).getAllPages();
            if (u.index < 0 || u.index >= int(pages.size())) continue;
            QPDFPageObjectHelper page = pages[size_t(u.index)];
            QPDFObjectHandle form = pdf.copyForeignObject(page.getFormXObjectForPage());
            int n = 1;
            const std::string name = resources.getUniqueResourceName("/SnPdf", n);
            const auto c = rect(u.clip);
            const QString clip = QString("q %1 %2 %3 %4 re W n\n").arg(c.llx).arg(c.lly).arg(c.urx - c.llx).arg(c.ury - c.lly);
            content += clip.toStdString() + sheet.placeFormXObject(form, name, rect(u.at), true, true, true) + "Q\n";
            QPDFObjectHandle one = QPDFObjectHandle::newDictionary();
            QPDFObjectHandle xobjects = QPDFObjectHandle::newDictionary();
            xobjects.replaceKey(name, form);
            one.replaceKey("/XObject", xobjects);
            resources.mergeResources(one);
        }
        if (!content.empty()) sheet.addPageContents(QPDFObjectHandle::newStream(&pdf, content), true); // also in qpdf 10
    }
    QPDFWriter writer(pdf, outName.constData());
    writer.write();
}
#endif

void printPage(Library *lib, const PageView &v, QPrinter &printer) {
#ifdef SN_QPDF
    const QString out = printer.outputFileName();
    if (printer.outputFormat() == QPrinter::PdfFormat && !out.isEmpty() && !v.data().pdfs.isEmpty()) {
        QTemporaryDir tmp;
        QList<Under> under;
        printer.setOutputFileName(tmp.filePath("writing.pdf"));
        const bool painted = paintSheets(v, printer, &under);
        printer.setOutputFileName(out);
        if (painted) {
            try {
                compose(lib, tmp.filePath("writing.pdf"), under, out);
                return;
            } catch (const std::exception &e) {
                qWarning("vector export failed, drawing the PDF pages as pictures: %s", e.what());
            }
        }
    }
#else
    Q_UNUSED(lib);
#endif
    paintSheets(v, printer, nullptr);
}

} // namespace sn
