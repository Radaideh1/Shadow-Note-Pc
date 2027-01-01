// Looks (the same as the iPad: seven plain ones, and those with pictures, see skin.h), accent colour, icons and user preferences.
#pragma once
#include <QColor>
#include <QFont>
#include <QIcon>
#include <QJsonObject>
#include <QObject>
#include <QPalette>
#include <QPixmap>
#include <QSettings>

namespace sn {

struct Palette {
    const char *id, *name;
    QRgb bg, pane, pane2, rib, line, ink, mute, hov, selb, paper, desk;
    bool dark;
};

struct Pen {
    bool highlighter = false;
    QString color = "auto";
    double width = 3.5;
};

/// The plain looks first, then the ones with pictures.
const QList<Palette> &palettes();

struct Skin;

class Theme : public QObject {
    Q_OBJECT
public:
    static Theme &get();
    const Palette &p() const;
    QColor c(QRgb v) const { return QColor::fromRgb(v); }
    /// How a look with pictures dresses the window; nothing for the plain ones.
    const Skin *skin() const;
    QColor accent() const { return accent(mode()); }
    /// Each look with pictures keeps an accent of its own; the plain ones share one.
    QColor accent(const QString &look) const;
    QColor onAccent() const;
    /// The colour of the icons on the bars: the strip on top can be dark over light columns.
    QColor barInk() const;
    /// The letters of the names in the columns.
    QFont names(int pixels, int weight) const;
    QString mode() const;
    void setMode(const QString &id);
    void setAccent(const QString &hex);
    static QList<QPair<QString, QString>> accents();
    QString styleSheet() const;
    /// The same colours for everything a style sheet does not reach (dialogs, check boxes, tabs).
    QPalette palette() const;

    /// A thin-line icon by name, drawn in the theme's ink (or the given colour).
    QIcon icon(const QString &name, const QColor &color = {}) const;
    /// One of the owner's white icon pictures, coloured by multiplying.
    QPixmap tinted(const QString &name, const QColor &color, int size) const;
    /// A colour swatch.
    static QIcon dot(const QColor &color, int size = 16);

    // preferences kept on this PC (never synced)
    QSettings &prefs() { return m_prefs; }
    QList<Pen> pens() const;
    void setPens(const QList<Pen> &pens);
    static QList<Pen> startingPens();
    QJsonObject newPagePaper() const;
    void setNewPagePaper(const QJsonObject &paper);

signals:
    void changed();
    void pensChanged();

private:
    Theme();
    mutable QSettings m_prefs;
};

/// The design fonts built into the program, plus any TTF/OTF in a "fonts" folder next to it.
void loadFonts();

/// Whether a colour is light enough to need dark writing on it.
bool isLight(const QColor &c);

} // namespace sn
