#include "paint.h"
#include <QBuffer>
#include <QCache>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QUrl>
#include <QtMath>
#include <cmath>

namespace sn {

double ruleSpacing(const QString &r) {
    static const QHash<QString, double> m{{"lines-narrow", 24}, {"lines-college", 28}, {"lines-standard", 32},
                                          {"lines-wide", 40}, {"grid-small", 16}, {"grid-medium", 24},
                                          {"grid-large", 32}, {"dots", 24}};
    return m.value(r, 28);
}

int sheetNumber(int column, int row, int columns) { return (row / 2) * columns * 2 + column * 2 + row % 2 + 1; }

QString ruleKind(const QString &r) {
    if (r.startsWith("lines")) return "lines";
    if (r.startsWith("grid")) return "grid";
    return r == "dots" ? "dots" : QString();
}

QList<QPair<QString, QString>> ruleStyles() {
    return {{"none", "No lines"}, {"lines-narrow", "Narrow lines"}, {"lines-college", "College lines"},
            {"lines-standard", "Standard lines"}, {"lines-wide", "Wide lines"}, {"grid-small", "Small grid"},
            {"grid-medium", "Medium grid"}, {"grid-large", "Large grid"}, {"dots", "Dots"}};
}

QColor ruleColor(const QString &n) {
    auto c = [](int r, int g, int b, double a) { QColor x(r, g, b); x.setAlphaF(float(a)); return x; };
    if (n == "gray") return c(150, 150, 165, .36);
    if (n == "green") return c(70, 190, 120, .40);
    if (n == "red") return c(235, 90, 90, .38);
    if (n == "purple") return c(160, 110, 240, .42);
    return c(86, 146, 240, .42);
}

QSizeF a4Cell(const QJsonObject &paper) {
    return paper.value("orient").toString() == "l" ? QSizeF(kA4H, kA4W) : QSizeF(kA4W, kA4H);
}

QList<PdfRect> pdfRects(const QList<QJsonObject> &pdfs, bool pdfPage) {
    QList<PdfRect> out;
    for (const QJsonObject &o : pdfs) {
        const QString file = o.value("file").toString();
        if (file.isEmpty()) continue;
        const double x = o.value("x").toDouble(), w = std::max(100.0, o.value("w").toDouble(794));
        double y = o.value("y").toDouble() + (pdfPage ? 0 : kPdfHeader);
        const QJsonArray pages = o.value("pages").toArray();
        for (int i = 0; i < pages.size(); ++i) {
            const QJsonArray s = pages[i].toArray();
            const double pw = std::max(1.0, s.at(0).toDouble(595)), ph = std::max(1.0, s.at(1).toDouble(842));
            const double h = ph * w / pw;
            out << PdfRect{file, i, QRectF(x, y, w, h), QSizeF(pw, ph)};
            y += h + kPdfGap;
        }
    }
    return out;
}

QRectF blockRect(const QJsonObject &b, double height) {
    return {b.value("x").toDouble(), b.value("y").toDouble(), b.value("w").toDouble(300), height};
}

QRectF imageRect(const QJsonObject &o) {
    const QRectF r(o.value("x").toDouble(), o.value("y").toDouble(), o.value("w").toDouble(), o.value("h").toDouble());
    const double a = qDegreesToRadians(o.value("r").toDouble());
    const double c = std::abs(std::cos(a)), s = std::abs(std::sin(a));
    const double hw = (r.width() * c + r.height() * s) / 2, hh = (r.width() * s + r.height() * c) / 2;
    return {r.center().x() - hw, r.center().y() - hh, hw * 2, hh * 2};
}

void paintRules(QPainter &g, const QRectF &area, const QJsonObject &paper, bool printing) {
    const QString rule = paper.value("rule").toString("lines-college");
    const QString kind = ruleKind(rule);
    if (kind.isEmpty()) return;
    const double sp = ruleSpacing(rule);
    QColor c = ruleColor(paper.value("color").toString("blue"));
    if (printing) c.setAlphaF(std::min(1.0f, c.alphaF() * 1.3f));
    g.save();
    QPen pen(c, 1);
    pen.setCosmetic(!printing);
    g.setPen(pen);
    const double x0 = std::floor(area.left() / sp) * sp, y0 = std::floor(area.top() / sp) * sp;
    if (kind == "dots") {
        g.setRenderHint(QPainter::Antialiasing);
        g.setPen(Qt::NoPen);
        g.setBrush(c);
        for (double y = y0; y <= area.bottom(); y += sp)
            for (double x = x0; x <= area.right(); x += sp) g.drawEllipse(QPointF(x, y), 1.3, 1.3);
    } else {
        QList<QLineF> lines;
        for (double y = std::max(sp, y0); y <= area.bottom(); y += sp) lines << QLineF(area.left(), y, area.right(), y);
        if (kind == "grid")
            for (double x = std::max(sp, x0); x <= area.right(); x += sp) lines << QLineF(x, area.top(), x, area.bottom());
        g.drawLines(lines);
    }
    if (kind == "lines" && paper.value("margin").toBool(true) && area.left() <= 52 && area.right() >= 50) {
        QPen m(QColor(235, 90, 90, 115), 1.4);
        m.setCosmetic(!printing);
        g.setPen(m);
        g.drawLine(QLineF(51, area.top(), 51, area.bottom()));
    }
    g.restore();
}

QByteArray dataUrlBytes(const QString &src, QString *mime) {
    if (!src.startsWith("data:")) return {};
    const qsizetype comma = src.indexOf(',');
    if (comma < 0) return {};
    const QString head = src.mid(5, comma - 5);
    if (mime) *mime = head.section(';', 0, 0);
    const QByteArray body = src.mid(comma + 1).toUtf8();
    return head.contains("base64") ? QByteArray::fromBase64(body) : QByteArray::fromPercentEncoding(body);
}

// On light pages templates are shown dark: lightness is flipped and the hue kept.
static QByteArray darkened(QByteArray svg) {
    static const QRegularExpression re("#([0-9a-fA-F]{6})\\b");
    QString s = QString::fromUtf8(svg), out;
    qsizetype last = 0;
    auto it = re.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        const QColor c("#" + m.captured(1));
        float h, sat, l;
        c.getHslF(&h, &sat, &l);
        out += s.mid(last, m.capturedStart() - last) + QColor::fromHslF(h < 0 ? 0 : h, sat, 1 - l).name();
        last = m.capturedEnd();
    }
    return (out + s.mid(last)).toUtf8();
}

struct Picture {
    QImage img;
    std::unique_ptr<QSvgRenderer> svg;
};

static Picture *picture(const QString &src, bool dark) {
    static QCache<QString, Picture> cache(300 * 1024); // KB
    const QString key = QString::number(qHash(src)) + ':' + QString::number(src.size()) + (dark ? "d" : "");
    if (Picture *p = cache.object(key)) return p;
    QString mime;
    QByteArray bytes = dataUrlBytes(src, &mime);
    auto p = new Picture;
    if (mime.contains("svg")) {
        p->svg = std::make_unique<QSvgRenderer>(dark ? darkened(bytes) : bytes);
    } else {
        p->img.loadFromData(bytes);
    }
    const qsizetype cost = 1 + (p->img.isNull() ? bytes.size() : p->img.sizeInBytes()) / 1024;
    if (!cache.insert(key, p, std::min<qsizetype>(cost, cache.maxCost()))) return nullptr;
    return p;
}

void paintImage(QPainter &g, const QJsonObject &o, bool light) {
    const QRectF r(o.value("x").toDouble(), o.value("y").toDouble(), o.value("w").toDouble(), o.value("h").toDouble());
    const bool dark = light && o.value("tpl").toInt() && !o.value("keep").toInt();
    Picture *p = picture(o.value("src").toString(), dark);
    g.save();
    g.translate(r.center());
    g.rotate(o.value("r").toDouble());
    const QRectF local(-r.width() / 2, -r.height() / 2, r.width(), r.height());
    g.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);
    if (p && p->svg && p->svg->isValid()) p->svg->render(&g, local);
    else if (p && !p->img.isNull()) g.drawImage(local, p->img);
    else {
        g.setPen(QPen(Qt::gray, 1, Qt::DashLine));
        g.drawRect(local);
    }
    g.restore();
}

// ---------------------------------------------------------------- PDF

PdfStore &PdfStore::get() {
    static PdfStore *s = [] {
        auto *store = new PdfStore; // lives as long as the program
        store->m_io.setMaxThreadCount(1);
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, store, [store] { store->m_io.waitForDone(3000); });
        return store;
    }();
    return *s;
}

void PdfStore::setFolder(const QString &filesDir) {
    m_dir = filesDir;
    m_disk = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/pdf";
    QDir().mkpath(m_disk);
    // the newest 500 MB stay
    m_io.start([dir = m_disk] {
        qint64 total = 0;
        for (const QFileInfo &f : QDir(dir).entryInfoList({"*.png"}, QDir::Files, QDir::Time))
            if ((total += f.size()) > 500ll * 1024 * 1024) QFile::remove(f.filePath());
    });
}

QString PdfStore::diskPath(const QString &file, int index, int width) const {
    return QString("%1/%2_%3_%4.png").arg(m_disk, file).arg(index).arg(width);
}

void PdfStore::keep(const QString &file, int index, const QImage &img) {
    const QString key = file + '/' + QString::number(index);
    m_bytes -= m_cache.value(key).sizeInBytes();
    m_cache.insert(key, img);
    m_bytes += img.sizeInBytes();
    m_order.removeAll(key);
    m_order << key;
    while (m_bytes > 384ll * 1024 * 1024 && m_order.size() > 1) m_bytes -= m_cache.take(m_order.takeFirst()).sizeInBytes();
    emit ready(file, index);
}

void PdfStore::render(const QString &file, int index, int width) {
    const QString key = file + '/' + QString::number(index);
    if (Doc *d = open(file)) {
        const QSizeF s = d->doc->pagePointSize(index);
        if (s.width() > 0) {
            m_widths.insert(key, width);
            d->renderer->requestPage(index, QSize(width, int(width * s.height() / s.width())));
            return;
        }
    }
    m_waiting.remove(key);
}

PdfStore::Doc *PdfStore::open(const QString &file) {
    auto it = m_docs.find(file);
    if (it != m_docs.end()) return &it.value();
    const QString path = m_dir + '/' + file + ".bin";
    if (!QFile::exists(path)) return nullptr;
    Doc d;
    d.doc = new QPdfDocument(this);
    if (d.doc->load(path) != QPdfDocument::Error::None) {
        delete d.doc;
        return nullptr;
    }
    d.renderer = new QPdfPageRenderer(this);
    d.renderer->setDocument(d.doc);
    d.renderer->setRenderMode(QPdfPageRenderer::RenderMode::MultiThreaded);
    connect(d.renderer, &QPdfPageRenderer::pageRendered, this,
            [this, file](int page, QSize, const QImage &img, QPdfDocumentRenderOptions, quint64) {
                const QString key = file + '/' + QString::number(page);
                m_waiting.remove(key);
                if (img.isNull()) return;
                if (const int w = m_widths.take(key); w && !m_disk.isEmpty())
                    m_io.start([path = diskPath(file, page, w), img] {
                        QSaveFile f(path);
                        if (f.open(QIODevice::WriteOnly) && img.save(&f, "PNG", 80)) f.commit();
                    });
                keep(file, page, img);
            });
    return &m_docs.insert(file, d).value();
}

QImage PdfStore::page(const QString &file, int index, int width) {
    const QString key = file + '/' + QString::number(index);
    const int want = std::min(4096, (std::max(1, width) + 255) / 256 * 256); // steps of 256 px
    const QImage have = m_cache.value(key);
    if (!have.isNull()) {
        m_order.removeAll(key);
        m_order << key;
        if (have.width() >= want) return have;
    }
    if (!m_waiting.contains(key)) {
        m_waiting.insert(key);
        const QString path = diskPath(file, index, want);
        if (!m_disk.isEmpty() && QFile::exists(path)) {
            m_io.start([this, path, file, index, key, want] {
                const QImage img(path);
                QMetaObject::invokeMethod(this, [this, img, path, file, index, key, want] {
                    if (img.isNull()) { // a broken copy: draw it again
                        QFile::remove(path);
                        render(file, index, want);
                        return;
                    }
                    m_waiting.remove(key);
                    keep(file, index, img);
                }, Qt::QueuedConnection);
            });
        } else {
            render(file, index, want);
        }
    }
    return have;
}

QImage PdfStore::renderNow(const QString &file, int index, const QSize &size) {
    Doc *d = open(file);
    return d ? d->doc->render(index, size) : QImage();
}

QList<QSizeF> PdfStore::pageSizes(const QString &path) {
    QPdfDocument doc;
    if (doc.load(path) != QPdfDocument::Error::None) return {};
    QList<QSizeF> out;
    for (int i = 0; i < doc.pageCount(); ++i) out << doc.pagePointSize(i);
    return out;
}

void PdfStore::forget(const QString &file) {
    for (const QString &k : std::as_const(m_order))
        if (k.startsWith(file + '/')) m_bytes -= m_cache.take(k).sizeInBytes();
    m_order.removeIf([&](const QString &k) { return k.startsWith(file + '/'); });
}

} // namespace sn
