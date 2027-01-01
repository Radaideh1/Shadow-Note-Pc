// The looks with pictures: the wall behind everything, the frames of its parts, and its pictures.
// The plain looks have no skin, and nothing here then changes how the window is drawn.
#pragma once
#include <QColor>
#include <QLabel>
#include <QPainterPath>
#include <QPixmap>
#include <QTabBar>
#include <QWidget>
#include <optional>

namespace sn {

class PageView;

struct Skin {
    QString id;
    QString art;                // the name its pictures share: Skin<Top|Banner|Foot><art>
    QColor accent;              // the accent colour this look starts with
    QList<QRgb> wall;           // from top to bottom
    QRgb grain = 0, fill = 0;
    QList<QRgb> edge;           // the frames' colours, from the top left to the bottom right
    double line = 1.6;
    double cut = 0, round = 0;  // corners: cut off, or round
    QRgb inner = 0;             // a thin line inside the page's frame (0: none)
    bool boxed = true;          // frames around every part (else thin lines between them)
    QColor rule;                // rule lines of pages without a line or page colour of their own
    bool top = true, banner = true, foot = true;
    Qt::Alignment footAnchor = Qt::AlignBottom; // what stays when the scene is higher than its room
    QString wallImage;          // a picture for the whole side
    std::optional<QRgb> bannerInk;       // the book's name on the banner
    std::optional<QRgb> head, headInk;   // headers that differ from the lists
    std::optional<QRgb> tab, tabInk;     // the open tab, when it is not the accent

    // The looks drawn on paper (Sakura, Washi, Moonlit shore, Rainy street): a dark strip on top, names in a book's
    // letters, a drawing under the bags, a scene under the pages and a drawing in the corner of the page.
    bool paper = false;
    QRgb band = 0, bandInk = 0, bandMute = 0, bandLine = 0; // the strip: top bar, ribbon, names of the columns; the line under it
    QRgb side = 0, sideInk = 0, sideMute = 0;               // the pages column
    QRgb chosen = 0, chosenEdge = 0, chosenInk = 0;         // the row that is open
    QRgb button = 0, plus = 0;                              // the buttons under the lists: frame, and their sign
    bool rainy = false;                                     // the drawing under the bags is as wide as the column
    QRgb wash = 0;                                          // the page's colour at its top, going over into its own (0: none)
    /// Colours of the open row: its own, or made from an accent someone chose.
    struct Row { QColor fill, edge, ink; };
    Row chosenRow() const;

    static const Skin *of(const QString &id);
    /// The room between the wall's edge and a part.
    int gap() const { return boxed ? 5 : 0; }
    /// The outline of a part. `lean`: the left side leans (only where corners are cut).
    QPainterPath shape(const QRectF &r, double scale = 1, double lean = 0, double inset = 0) const;
    QBrush edgeBrush(const QRectF &r) const;
    /// The frame of a part: a dark line with the coloured one on it.
    void frame(QPainter &g, const QRectF &r, double scale = 1, double lean = 0, double dark = 1.8, double darkness = 0.5) const;
    QString picture(const char *part) const { return "Skin" + QLatin1String(part) + art; }
    /// The picture on a theme's card.
    QString cardPicture() const { return art.isEmpty() ? "SpacePlanet" : wallImage.isEmpty() ? picture("Foot") : wallImage; }
};

namespace skin {
/// The size of one of the pictures built into the program.
QSize pictureSize(const QString &name);
/// A picture that fills `r`, keeping its proportions.
void cover(QPainter &g, const QRect &r, const QString &name, Qt::Alignment anchor = Qt::AlignCenter);
/// A drawing in its own proportions, `size` large.
QPixmap drawing(const QString &name, const QSize &size, double dpr);
/// The paper's own texture over `r`, which hangs together with what is drawn from `origin`.
void grain(QPainter &g, const QRect &r, const QPoint &origin);
/// The dark strip on top, as it is behind `w`.
void band(QPainter &g, const QWidget *w, const QRect &r);
/// How large the drawing in the page's corner is; nothing in a look without one.
QSize cornerSize();
/// The wall as it is behind `w`, inside `r`. One picture of it is kept for the whole window.
void wall(QPainter &g, const QWidget *w, const QRect &r);
/// Let go of the kept wall.
void trim();
} // namespace skin

/// A piece of the window that a look with pictures dresses. In a plain look it is an ordinary widget.
class Part : public QWidget {
public:
    enum Kind { Wall, Body, Side, Top, Tools, Head, List, Chip, Rail };
    explicit Part(Kind kind, QWidget *parent = nullptr);
    /// Room left around the panel, where the wall shows.
    void setOuter(const QMargins &m) { m_outer = m; update(); }
    void setLean(double lean) { m_lean = lean; }
    /// List: the one of the pages, which has the scene under it.
    void setDeep(bool on) { m_deep = on; }
    /// Body: how far from the left the side pictures go.  Side: it lies over the page and needs a back of its own.
    void setSide(int width) { if (width != m_side) { m_side = width; update(); } }

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    Kind m_kind;
    QMargins m_outer;
    double m_lean = 0;
    int m_side = 0;
    bool m_deep = false;
};

/// The strip under the book's name.
class SkinBanner : public QWidget {
public:
    explicit SkinBanner(QWidget *parent = nullptr);
    void setTitle(const QString &t) { m_title = t; update(); }
    void restyle(int width);

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    QString m_title;
};

/// The scene at the foot of the pages column, or the drawing under the bags.
class SkinFoot : public QWidget {
public:
    enum Kind { Pages, Bags };
    explicit SkinFoot(Kind kind, QWidget *parent = nullptr);
    /// `room`: how high the whole column is.  `free`: how much of it the rows leave.
    void restyle(int width, int room, int free);
    // it gives way: a picture never makes the window taller
    QSize sizeHint() const override { return {10, m_high}; }
    QSize minimumSizeHint() const override { return {0, 0}; }

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    Kind m_kind;
    int m_high = 0;
};

/// The name of the open book: in a look with pictures it gets shorter instead of pushing the tabs away.
class BookLabel : public QLabel {
public:
    using QLabel::QLabel;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *e) override;
};

class RibbonTabs : public QTabBar {
public:
    using QTabBar::QTabBar;

protected:
    void paintEvent(QPaintEvent *e) override;
};

/// Holds a page. In a look with pictures its frame lies around the page, never over it: writing and scrolling
/// stay as fast as without one.
class PageFrame : public QWidget {
public:
    explicit PageFrame(PageView *view, QWidget *parent = nullptr);
    void restyle();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void paintEvent(QPaintEvent *e) override;

private:
    void place();
    PageView *m_view;
    QColor m_paper;
    QWidget *m_edge;
};

} // namespace sn
