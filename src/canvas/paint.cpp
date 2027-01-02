#include "paint.h"
#include <QBuffer>
#include <QCache>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImageReader>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QUrl>
#include <QtMath>
#include <algorithm>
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

void paintRules(QPainter &g, const QRectF &area, const QJsonObject &paper, const QColor &page, bool printing, const QColor &look,
                const QRectF &head) {
    const QString rule = paper.value("rule").toString("lines-college");
    const QString kind = ruleKind(rule);
    if (kind.isEmpty()) return;
    const double own = paper.value("gap").toDouble();
    const double sp = own >= 8 && own <= 400 ? own : ruleSpacing(rule);
    QColor c = ruleColor(paper.value("color").toString("blue"));
    // every new page is written "blue": that is nobody's choice
    if (look.isValid() && paper.value("line").toString().isEmpty() && paper.value("color").toString("blue") == "blue"
        && paper.value("bg").toString().isEmpty())
        c = look;
    // the colour that came with the page goes with the page it was chosen for: on a dark one instead of a white one it would glare
    auto light = [](const QColor &x) { return 0.299 * x.redF() + 0.587 * x.greenF() + 0.114 * x.blueF(); };
    if (const QColor line(paper.value("line").toString()); line.isValid() && std::abs(light(line) - light(page)) < 0.5) c = line;
    if (printing) c.setAlphaF(std::min(1.0f, c.alphaF() * 1.3f));
    g.save();
    QPen pen(c, 1);
    pen.setCosmetic(!printing);
    g.setPen(pen);
    const double x0 = std::floor(area.left() / sp) * sp, y0 = std::floor(area.top() / sp) * sp;
    // the first line under the title, and where the lines beside it begin
    const double first = head.isEmpty() ? 0 : std::ceil(head.bottom() / sp) * sp, beside = head.right();
    if (kind == "dots") {
        g.setRenderHint(QPainter::Antialiasing);
        g.setPen(Qt::NoPen);
        g.setBrush(c);
        for (double y = y0; y <= area.bottom(); y += sp)
            for (double x = x0; x <= area.right(); x += sp)
                if (y >= first || x > beside) g.drawEllipse(QPointF(x, y), 1.3, 1.3);
    } else {
        QList<QLineF> lines;
        for (double y = std::max(sp, y0); y <= area.bottom(); y += sp) {
            const double from = y < first ? std::max(area.left(), beside) : area.left();
            if (from < area.right()) lines << QLineF(from, y, area.right(), y);
        }
        if (kind == "grid")
            for (double x = std::max(sp, x0); x <= area.right(); x += sp) {
                const double from = x <= beside ? std::max(area.top(), first) : area.top();
                if (from < area.bottom()) lines << QLineF(x, from, x, area.bottom());
            }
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
    const QByteArray body = QStringView(src).mid(comma + 1).toLatin1(); // one copy of a large string, not two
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

// The first font of a list that this computer has. Asking for one it has not got makes Qt look
// through every installed font, which takes half a second the first time.
static QString installedFont(const QString &list) {
    for (QString name : list.split(',')) {
        name = name.trimmed();
        name.remove('"').remove('\'');
        if (name == "sans-serif") name = "Arial";
        else if (name == "serif") name = "Times New Roman";
        else if (name == "monospace") name = "JetBrains Mono";
        if (QFontDatabase::hasFamily(name)) return name;
    }
    return QFontDatabase::hasFamily("Arial") ? QString("Arial") : QGuiApplication::font().family();
}

// Templates ask for "Helvetica Neue, Helvetica, …": the drawing gets the one that is here.
static QByteArray knownFonts(const QByteArray &svg) {
    if (!svg.contains("font-family")) return svg;
    static const QRegularExpression re("font-family=\"([^\"]*)|font-family='([^']*)|font-family\\s*:\\s*([^;\"}]*)");
    const QString s = QString::fromUtf8(svg);
    QString out;
    qsizetype last = 0;
    auto it = re.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        const int value = m.capturedStart(1) >= 0 ? 1 : m.capturedStart(2) >= 0 ? 2 : 3;
        out += s.mid(last, m.capturedStart(value) - last) + installedFont(m.captured(value));
        last = m.capturedEnd(value);
    }
    return (out + s.mid(last)).toUtf8();
}

struct Picture {
    QImage img;
    std::unique_ptr<QSvgRenderer> svg;
    qsizetype text = 0; // bytes of the drawing
    int full = 0;       // width of the photo itself, known once it has been read
    bool loading = false, broken = false;
    QString key;        // where it is kept, if it is
    QList<QPair<QPointer<QObject>, std::function<void()>>> waiting;
    bool serves(int pixels) const { return svg || broken || (!img.isNull() && (img.width() >= full || img.width() >= pixels)); }
};

static QCache<QString, std::shared_ptr<Picture>> &pictures() {
    static QCache<QString, std::shared_ptr<Picture>> cache(96 * 1024); // KB
    return cache;
}

void dropPictures() { pictures().clear(); }

static void keepPicture(const std::shared_ptr<Picture> &p) {
    // a drawing takes several times its text once read
    const qsizetype cost = 1 + (p->svg ? 8 * p->text : p->img.sizeInBytes()) / 1024;
    pictures().insert(p->key, new std::shared_ptr<Picture>(p), std::min<qsizetype>(cost, pictures().maxCost()));
}

struct Decoded {
    QImage img;
    int full = 0;
};

// A photo `pixels` wide or a little more: halves and quarters come straight out of a JPEG, fast and small.
static Decoded decode(const QByteArray &bytes, int pixels) {
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const QSize size = reader.size();
    int part = 1;
    while (size.isValid() && part < 8 && size.width() / (part * 2) >= pixels) part *= 2;
    if (part > 1) reader.setScaledSize(size / part);
    Decoded d{reader.read(), 0};
    // the form the screen takes as it is, or every repaint would convert it
    if (d.img.format() == QImage::Format_ARGB32) d.img.convertTo(QImage::Format_ARGB32_Premultiplied);
    d.full = size.isValid() ? size.width() : d.img.width();
    return d;
}

static void arrived(const std::shared_ptr<Picture> &p, const Decoded &d) {
    p->loading = false;
    if (d.img.isNull()) {
        p->broken = true; // not asked for again; whatever was read before is still shown
    } else if (d.img.width() > p->img.width()) {
        p->img = d.img;
        p->full = d.full;
    }
    if (const auto *kept = pictures().object(p->key); kept && *kept == p) keepPicture(p); // with its true size
    const auto waiting = std::exchange(p->waiting, {});
    for (const auto &w : waiting)
        if (w.first) w.second();
}

static std::shared_ptr<Picture> newPicture(const QJsonObject &o, bool light, bool cache) {
    const bool dark = light && o.value("tpl").toInt() && !o.value("keep").toInt();
    const QString src = o.value("src").toString();
    const QString key = QString::number(qHash(src)) + ':' + QString::number(src.size()) + (dark ? "d" : "");
    if (auto *known = pictures().object(key)) return *known;
    auto p = std::make_shared<Picture>();
    p->key = key;
    if (QStringView(src).left(src.indexOf(',') + 1).contains(u"svg")) {
        const QByteArray bytes = dataUrlBytes(src, nullptr);
        p->text = bytes.size();
        p->svg = std::make_unique<QSvgRenderer>(knownFonts(dark ? darkened(bytes) : bytes));
    }
    if (cache) keepPicture(p);
    return p;
}

std::shared_ptr<Picture> loadPicture(const QJsonObject &o, bool light, bool cache) {
    auto p = newPicture(o, light, cache);
    constexpr int kAll = 1 << 30;
    if (!p->serves(kAll)) arrived(p, decode(dataUrlBytes(o.value("src").toString(), nullptr), kAll));
    return p;
}

std::shared_ptr<Picture> screenPicture(const QJsonObject &o, bool light) { return newPicture(o, light, true); }

void sharpen(const std::shared_ptr<Picture> &p, const QJsonObject &o, int pixels, QObject *context,
             const std::function<void()> &ready) {
    if (!p || p->serves(pixels)) return;
    const QString src = o.value("src").toString();
    // a small one is quicker read here than waited for
    if (src.size() < 300 * 1024) {
        arrived(p, decode(dataUrlBytes(src, nullptr), pixels));
        return;
    }
    if (std::none_of(p->waiting.cbegin(), p->waiting.cend(), [context](const auto &w) { return w.first == context; }))
        p->waiting << qMakePair(QPointer<QObject>(context), ready);
    if (p->loading) return; // and if that turns out not sharp enough, the repaint asks again
    p->loading = true;
    QThreadPool::globalInstance()->start([p, src, pixels]() mutable {
        const Decoded d = decode(dataUrlBytes(src, nullptr), pixels);
        QMetaObject::invokeMethod(qApp, [p = std::move(p), d] { arrived(p, d); }, Qt::QueuedConnection);
    });
}

void paintImage(QPainter &g, const QJsonObject &o, bool light) { paintImage(g, o, loadPicture(o, light).get()); }

void paintImage(QPainter &g, const QJsonObject &o, Picture *p) {
    const QRectF r(o.value("x").toDouble(), o.value("y").toDouble(), o.value("w").toDouble(), o.value("h").toDouble());
    g.save();
    g.translate(r.center());
    g.rotate(o.value("r").toDouble());
    const QRectF local(-r.width() / 2, -r.height() / 2, r.width(), r.height());
    g.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);
    if (p && p->svg && p->svg->isValid()) {
        p->svg->render(&g, local);
    } else if (p && !p->img.isNull()) {
        g.drawImage(local, p->img);
    } else if (p && p->loading) {
        g.fillRect(local, QColor(128, 128, 128, 30)); // on its way
    } else {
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
    // two pages are always kept: at full zoom one page is larger than the whole allowance's share
    while (m_bytes > 128ll * 1024 * 1024 && m_order.size() > 2) m_bytes -= m_cache.take(m_order.takeFirst()).sizeInBytes();
    emit ready(file, index);
}

void PdfStore::trim() {
    m_cache.clear();
    m_order.clear();
    m_bytes = 0;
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
        m_broken.insert(key);
    }
    m_waiting.remove(key);
}

PdfStore::Doc *PdfStore::open(const QString &file) {
    auto it = m_docs.find(file);
    if (it != m_docs.end()) {
        if (m_docOrder.isEmpty() || m_docOrder.last() != file) {
            m_docOrder.removeAll(file);
            m_docOrder << file;
        }
        return &it.value();
    }
    if (m_broken.contains(file)) return nullptr;
    const QString path = m_dir + '/' + file + ".bin";
    if (!QFile::exists(path)) return nullptr; // not here yet: it may still arrive
    Doc d;
    d.doc = new QPdfDocument(this);
    if (d.doc->load(path) != QPdfDocument::Error::None) {
        delete d.doc;
        m_broken.insert(file);
        return nullptr;
    }
    // only a few stay open (each has its own thread); one that is drawing is left alone
    for (int i = 0; m_docs.size() >= 3 && i < m_docOrder.size();) {
        const QString other = m_docOrder.at(i);
        bool busy = false;
        for (const QString &k : std::as_const(m_waiting)) busy = busy || k.startsWith(other + '/');
        if (busy) { ++i; continue; }
        const Doc old = m_docs.take(other);
        if (old.renderer) old.renderer->deleteLater(); // we may be inside its own signal
        if (old.doc) old.doc->deleteLater();
        m_docOrder.removeAt(i);
    }
    m_docOrder << file;
    d.renderer = new QPdfPageRenderer(this);
    d.renderer->setDocument(d.doc);
    d.renderer->setRenderMode(QPdfPageRenderer::RenderMode::MultiThreaded);
    connect(d.renderer, &QPdfPageRenderer::pageRendered, this,
            [this, file](int page, QSize, const QImage &img, QPdfDocumentRenderOptions, quint64) {
                const QString key = file + '/' + QString::number(page);
                m_waiting.remove(key);
                if (img.isNull()) { m_broken.insert(key); return; }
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
    if (!m_waiting.contains(key) && !m_broken.contains(key) && !m_broken.contains(file)) {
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

static QList<QRectF> linesOf(const QPdfSelection &s) {
    QList<QRectF> out;
    for (const QPolygonF &p : s.bounds())
        if (const QRectF r = p.boundingRect().normalized(); r.width() > 0.1 && r.height() > 0.1) {
            // they come letter by letter: what stands beside each other is one line
            if (!out.isEmpty()) {
                QRectF &last = out.last();
                const double both = std::min(last.bottom(), r.bottom()) - std::max(last.top(), r.top());
                const double gap = std::max(r.left() - last.right(), last.left() - r.right());
                if (both > 0.4 * std::min(last.height(), r.height()) && gap < std::max(last.height(), r.height())) { last |= r; continue; }
            }
            out << r;
        }
    return out;
}

const PdfStore::Words &PdfStore::words(const QString &file, int index) {
    const QString key = file + '/' + QString::number(index);
    if (const auto it = m_words.constFind(key); it != m_words.constEnd()) return it.value();
    static const Words none;
    Doc *d = open(file);
    if (!d) return none; // not here yet: it may still arrive
    if (m_words.size() >= 60) m_words.clear();
    const QPdfSelection all = d->doc->getAllText(index);
    return m_words.insert(key, {all.text(), linesOf(all)}).value();
}

/// The nearest point that is on a line: between two lines or beside one the selection still goes on.
static QPointF onLine(const QList<QRectF> &lines, QPointF p) {
    double least = 1e18;
    QPointF best = p;
    for (const QRectF &r : lines) {
        const QPointF q(std::clamp(p.x(), r.left() + 0.2, r.right() - 0.1), std::clamp(p.y(), r.top() + r.height() * 0.3, r.bottom() - r.height() * 0.3));
        // up and down counts for more, so the line beside the pointer is taken
        if (const double d = std::hypot((q.x() - p.x()) * 0.3, q.y() - p.y()); d < least) { least = d; best = q; }
    }
    return best;
}

PdfStore::Words PdfStore::wordsBetween(const QString &file, int index, QPointF from, QPointF to, Reach reach) {
    const Words page = words(file, index);
    if (page.lines.isEmpty() || reach == Reach::All) return page;
    Doc *d = open(file);
    if (!d) return {};
    const int length = int(page.text.size());
    if (reach == Reach::Between) {
        const QPdfSelection s = d->doc->getSelection(index, onLine(page.lines, from), onLine(page.lines, to));
        if (!s.isValid()) return {};
        // asked for again by number: the first answer leaves the last letter out of the lines
        const QPdfSelection all = d->doc->getSelectionAtIndex(index, s.startIndex(), int(s.text().size()));
        return all.isValid() ? Words{all.text(), linesOf(all)} : Words{s.text(), linesOf(s)};
    }
    // from the point to the other end: what lies between it and the far corner says where it is in the words
    const bool end = reach == Reach::ToEnd;
    const QRectF far = end ? page.lines.last() : page.lines.first();
    const QPdfSelection s = d->doc->getSelection(index, end ? onLine(page.lines, from) : far.topLeft() + QPointF(0.2, far.height() / 2),
                                                 end ? far.bottomRight() - QPointF(0.1, far.height() / 2) : onLine(page.lines, to));
    if (!s.isValid()) return {};
    const QPdfSelection whole = end ? d->doc->getSelectionAtIndex(index, s.startIndex(), length - s.startIndex()) : d->doc->getSelectionAtIndex(index, 0, s.endIndex());
    return whole.isValid() ? Words{whole.text(), linesOf(whole)} : Words{s.text(), linesOf(s)};
}

PdfStore::Words PdfStore::wordAt(const QString &file, int index, QPointF at) {
    const Words page = words(file, index);
    Doc *d = open(file);
    if (!d || page.lines.isEmpty()) return {};
    for (const QRectF &r : page.lines) {
        if (!r.adjusted(-1, -2, 1, 2).contains(at)) continue;
        // the letter is found by what lies between the point and an end of its line
        const QPointF on(at.x(), r.center().y());
        QPdfSelection s = d->doc->getSelection(index, on, QPointF(r.right() - 0.1, r.center().y()));
        int i = s.isValid() ? s.startIndex() : -1;
        if (i < 0) {
            s = d->doc->getSelection(index, QPointF(r.left() + 0.2, r.center().y()), on);
            if (!s.isValid()) return {};
            i = s.endIndex() - 1;
        }
        auto part = [&](int k) { return k >= 0 && k < page.text.size() && (page.text[k].isLetterOrNumber() || page.text[k].isMark() || page.text[k] == '_'); };
        if (!part(i) && part(i - 1)) --i;
        if (!part(i)) return {};
        int a = i, z = i + 1;
        while (part(a - 1)) --a;
        while (part(z)) ++z;
        const QPdfSelection word = d->doc->getSelectionAtIndex(index, a, z - a);
        return word.isValid() ? Words{word.text(), linesOf(word)} : Words{};
    }
    return {};
}

void PdfStore::forget(const QString &file) {
    m_words.removeIf([&](const QHash<QString, Words>::iterator it) { return it.key().startsWith(file + '/'); });
    m_broken.removeIf([&](const QString &k) { return k == file || k.startsWith(file + '/'); });
    for (const QString &k : std::as_const(m_order))
        if (k.startsWith(file + '/')) m_bytes -= m_cache.take(k).sizeInBytes();
    m_order.removeIf([&](const QString &k) { return k.startsWith(file + '/'); });
}

} // namespace sn
