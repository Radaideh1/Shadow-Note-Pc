// Drawing shared by the screen, thumbnails and print: paper, pictures, PDF pages and page geometry.
#pragma once
#include "ink.h"
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QPdfDocument>
#include <QPdfPageRenderer>
#include <QSet>
#include <QThreadPool>
#include <functional>
#include <memory>

namespace sn {

constexpr double kA4W = 794, kA4H = 1123;
constexpr double kPdfGap = 22, kPdfHeader = 36;

double ruleSpacing(const QString &rule);
/// The height of a line of text. It is the same on every paper: ruling is only a background.
constexpr double kTextLine = 28;
/// Which sheet number a column and row of the board carry: 1 under 2, then the next column (3 over 4).
int sheetNumber(int column, int row, int columns);
QString ruleKind(const QString &rule); // "", "lines", "grid", "dots"
QList<QPair<QString, QString>> ruleStyles();
QColor ruleColor(const QString &name);
QSizeF a4Cell(const QJsonObject &paper);

struct PdfRect { QString file; int index; QRectF rect; QSizeF points; };
QList<PdfRect> pdfRects(const QList<QJsonObject> &pdfs, bool pdfPage);
QRectF blockRect(const QJsonObject &b, double height = 60);
QRectF imageRect(const QJsonObject &o); // bounding box, rotation included
/// A picture that stands in the words of a text box ("in" names the box): the text draws it, and moves it.
inline bool standsInText(const QJsonObject &image) { return !image.value("in").toString().isEmpty(); }

/// Rule lines (and margin) inside `area`, on a page coloured `page`. `look`: the colour a look with pictures
/// gives to the lines of pages without a colour of their own. `head`: the place of the title, which has no lines;
/// they start under it, where they would have been anyway. The margin line goes through it, as in OneNote.
void paintRules(QPainter &g, const QRectF &area, const QJsonObject &paper, const QColor &page, bool printing, const QColor &look = {},
                const QRectF &head = {});
struct Picture; // a decoded picture or template
/// The decoded form of a picture record, shared and held to a budget. `light`: the page is light (templates turn dark).
/// Read in full, at once: for printing and for small copies.
std::shared_ptr<Picture> loadPicture(const QJsonObject &o, bool light, bool cache = true);
/// The same for the screen, where a photo is read only as large as it is shown: see sharpen().
std::shared_ptr<Picture> screenPicture(const QJsonObject &o, bool light);
/// Sees to it that `picture` is sharp enough to be shown `pixels` wide. A large one is read on another
/// thread; `ready` is then called, unless `context` is gone.
void sharpen(const std::shared_ptr<Picture> &picture, const QJsonObject &o, int pixels, QObject *context,
             const std::function<void()> &ready);
void dropPictures(); // forget what was decoded (it is decoded again when next shown)
/// A picture or template, rotated as stored.
void paintImage(QPainter &g, const QJsonObject &o, Picture *picture);
void paintImage(QPainter &g, const QJsonObject &o, bool light);
/// Pixel size of a data-URL picture.
QByteArray dataUrlBytes(const QString &src, QString *mime = nullptr);

// Renders PDF pages in the background and keeps them in memory.
class PdfStore : public QObject {
    Q_OBJECT
public:
    static PdfStore &get();
    /// Where the PDF files are, and where drawn pages are kept between runs.
    void setFolder(const QString &filesDir);
    QString cacheFolder() const { return m_disk; }
    /// The best picture we have now; a sharper one is requested if needed.
    QImage page(const QString &file, int index, int width);
    /// Rendered at once (export and print).
    QImage renderNow(const QString &file, int index, const QSize &size);
    QList<QSizeF> pageSizes(const QString &path);
    /// The words a page has in it (none in a scanned one) and where they stand, line by line, in points from the top left.
    struct Words { QString text; QList<QRectF> lines; };
    const Words &words(const QString &file, int index);
    /// The part of them between two points. `all`: from the first point to the end of the page, or from its start to the second.
    enum class Reach { Between, ToEnd, FromStart, All };
    Words wordsBetween(const QString &file, int index, QPointF from, QPointF to, Reach reach = Reach::Between);
    /// The word at a point.
    Words wordAt(const QString &file, int index, QPointF at);
    void forget(const QString &file);
    void trim(); // let go of the drawn pages held in memory

signals:
    void ready(const QString &file, int index);

private:
    struct Doc { QPdfDocument *doc = nullptr; QPdfPageRenderer *renderer = nullptr; };
    Doc *open(const QString &file);
    void render(const QString &file, int index, int width);
    void keep(const QString &file, int index, const QImage &img);
    QString diskPath(const QString &file, int index, int width) const;
    QString m_disk;
    QHash<QString, int> m_widths; // the width asked of the renderer, for the name on disk
    QThreadPool m_io;
    QString m_dir;
    QHash<QString, Doc> m_docs;   // a few open at a time
    QStringList m_docOrder;       // least recently used first
    QSet<QString> m_broken;       // files and "file/page" that can not be drawn: not tried again
    QHash<QString, QImage> m_cache; // "file/page"
    QHash<QString, Words> m_words;
    QStringList m_order;
    QSet<QString> m_waiting;
    qsizetype m_bytes = 0;
};

} // namespace sn
