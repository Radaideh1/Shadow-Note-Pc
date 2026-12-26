// Choosing by looking: colour swatches, paper previews and theme cards, for menus and dialogs.
#pragma once
#include <QColor>
#include <QJsonObject>
#include <QList>
#include <QMenu>
#include <QString>
#include <functional>

namespace sn::pick {

struct Choice {
    QString value, name;
    QColor color;
};

/// A heading inside a menu.
void heading(QMenu &m, const QString &text);
/// A grid of large colour swatches; the one in use is ringed. The menu closes on a choice.
void swatches(QMenu &m, const QList<Choice> &choices, const QString &current, int columns,
              std::function<void(const QString &)> chosen);
/// "Custom colour…", opening the full colour dialog.
void customColor(QMenu &m, QWidget *parent, const QColor &start, std::function<void(const QString &)> chosen);
/// Small drawings of each kind of ruled paper.
void paperStyles(QMenu &m, const QJsonObject &paper, std::function<void(const QString &)> chosen);
/// A card for a theme, showing what the window will look like.
QPixmap themeCard(const char *id, bool current, const QSize &size = {132, 92});
/// The plain themes, and a menu of those with pictures.
void themes(QMenu &m, std::function<void(const QString &)> chosen);

/// Squares to run the pointer over: how many columns and rows a new table gets.
void tableSize(QMenu &m, std::function<void(int rows, int columns)> chosen);

QList<Choice> named(const QStringList &hexAndNames); // "#rrggbb|Name"

} // namespace sn::pick
