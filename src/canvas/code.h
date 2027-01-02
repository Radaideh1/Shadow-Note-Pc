// Code in a text box: which language it is, its colours (those of Visual Studio Code) and the card it stands on.
// Colours are only laid over the text on screen and on paper: nothing of them is stored.
#pragma once
#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QTextBlock>

class QPainter;
class QTextDocument;

namespace sn::code {

enum class Kind { Keyword, Control, String, Comment, Number, Function, Type, Name, Mark };
struct Token { int from, length; Kind kind; };

/// The short name of a language ("python"), from any name it goes by ("py", "Python 3"); empty when unknown.
QString known(const QString &name);
/// The name people read.
QString label(const QString &language);
/// The languages one can choose, in the order of a menu.
QStringList languages();
/// A guess from the code itself; "text" when nothing gives it away.
QString detect(const QString &text);
QList<Token> tokens(const QString &text, const QString &language);
QColor color(Kind kind, bool light);

/// Above the code stands a bar with the language and the copy button. Together with the room under it, it takes up
/// two lines of the page, so what follows stays on the rules.
constexpr double kAbove = 32, kBelow = 24;

/// Colours the code of a document from now on, as it changes. `light`: the page is light.
void dress(QTextDocument *doc, bool light);
/// The language of a line of code: the chosen one, or the guess.
QString languageOf(const QTextBlock &block);
/// The words of it, as they go to the clipboard.
QString textOf(const QTextBlock &block);
/// The card of a line of code, in the document's coordinates.
QRectF card(const QTextBlock &block);
void paintCards(QPainter *g, const QTextDocument *doc, bool light, bool buttons, const QRectF &exposed = {});
enum class Part { None, Copy, Language };
/// What of a card is under the point.
Part partAt(const QTextDocument *doc, QPointF at, QTextBlock *block);
/// Show on the card that it was copied; an invalid line: no longer.
void setCopied(QTextDocument *doc, const QTextBlock &block);

} // namespace sn::code
