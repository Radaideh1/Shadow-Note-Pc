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

/// Rule lines (and margin) inside `area`.
void paintRules(QPainter &g, const QRectF &area, const QJsonObject &paper, bool printing);
/// A picture or template, rotated as stored. `light`: the page is light (templates turn dark).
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
    void forget(const QString &file);

signals:
    void ready(const QString &file, int index);

private:
    struct Doc { QPdfDocument *doc = nullptr; QPdfPageRenderer *renderer = nullptr; QHash<quint64, QPair<int, int>> pending; };
    Doc *open(const QString &file);
    void render(const QString &file, int index, int width);
    void keep(const QString &file, int index, const QImage &img);
    QString diskPath(const QString &file, int index, int width) const;
    QString m_disk;
    QHash<QString, int> m_widths; // the width asked of the renderer, for the name on disk
    QThreadPool m_io;
    QString m_dir;
    QHash<QString, Doc> m_docs;
    QHash<QString, QImage> m_cache; // "file/page"
    QStringList m_order;
    QSet<QString> m_waiting;
    qsizetype m_bytes = 0;
};

} // namespace sn
