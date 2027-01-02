// Text boxes: the allowed HTML subset <-> QTextDocument, without losing line ids, directions,
// to-dos, page links, tables or formulas.
//
// The web and iPad versions keep only the tags and attributes they know, so what they would drop is written in a
// form that survives them: a formula is stored as the LaTeX it came from, \( … \) or \[ … \], and the parts of a
// table they have no word for (joined rows, widths, hidden borders) are repeated in its data-id.
#pragma once
#include <QColor>
#include <QHash>
#include <QJsonObject>
#include <QRectF>
#include <QTextCursor>
#include <QTextDocument>
#include <functional>

class QTextTable;

namespace sn::rich {

enum Prop {
    IdProp = QTextFormat::UserProperty + 1, // line id (block)
    DirProp,     // "auto" | "rtl" | "ltr" (block)
    TagProp,     // div | p | h1 | h2 | h3 | pre | blockquote | hr (block)
    CodeProp,    // <code>
    MarkProp,    // <mark>
    TodoProp,    // 0 | 1 (the box character)
    LinkPProp,   // nlink page
    LinkBProp,   // nlink line
    AlignProp,   // "left" | "center" | "right" when chosen (block)
    AutoInkProp, // colour and weight come from the place (heading, table header), not from the person
    TexProp,     // the LaTeX of a formula
    TexLineProp, // a formula on a line of its own
    TexInkProp,  // its colour when none is chosen
    TableRtlProp,   // first column on the right (table)
    TablePlainProp, // borders hidden (table)
    HeadProp,    // <th> (cell)
    ShadeProp,   // the chosen shading (cell)
    PictureProp, // the id of a picture in the text
    PictureWidthProp,
    PictureHeightProp,
    LangProp     // the language of a piece of code, when it is known (block)
};

constexpr int MathObject = QTextFormat::UserObject + 1;
constexpr int PictureObject = QTextFormat::UserObject + 2;

struct Style {
    QColor ink;
    QColor accent;
    QColor mute;
    int size = 18;
    double lineHeight = 28;
};

/// The least height of a line; 0: as high as its letters.
void setLineHeight(QTextBlockFormat &format, double least);
void load(QTextDocument *doc, const QString &html, const Style &style);
/// Lines without an id get one.
QString save(QTextDocument *doc);
/// The selected part, in the stored form.
QString selected(const QTextCursor &cursor);
/// The same, for other programs: tables with visible borders, pictures with their data (`pictures`: id and "data:" address).
QString forClipboard(QString html, const QHash<QString, QString> &pictures = {});

/// A picture in the text, and where it stands in the document (empty before there is a layout).
struct TextPicture { QString id; QRectF rect; int position = -1; };
QList<TextPicture> pictures(const QTextDocument *doc);
/// Hand a document the data of a picture its text names: a record as on the page, with "id" and "src".
void givePicture(QTextDocument *doc, const QJsonObject &picture);
/// The record given for it, empty when there is none.
QJsonObject pictureOf(const QTextDocument *doc, const QString &id);
/// Pictures are read as sharp as the screen needs; `ready` is called when a sharper one has arrived.
void showPictures(QTextDocument *doc, const std::function<void()> &ready);
void dropPictures(const QTextDocument *doc);
/// Put one at the cursor, on a line of its own that is written from the same side; the cursor goes to the line after it.
void insertPicture(QTextCursor &cursor, const QString &id, double width, double height, const Style &style);
/// The same before or after the line the cursor is in, leaving that line as it is.
void setPicture(QTextCursor line, bool after, const QString &id, double width, double height, const QString &align, const Style &style);
/// Take the selected picture out, and its line when nothing else is on it.
void takePicture(QTextCursor picture);
/// The HTML that puts one in the text.
QString pictureHtml(const QString &id, double width, double height);
/// Whether stored HTML names this picture.
bool namesPicture(const QString &html, const QString &id);
/// The words of the selection; cells are parted by tabs, formulas are given as LaTeX.
QString selectedText(const QTextCursor &cursor);
/// Put stored HTML at the cursor, as new lines of its own document.
void insert(QTextCursor &cursor, const QString &html, const Style &style);

/// The stretches of text a selection covers: one for each cell when cells are selected.
QList<QPair<int, int>> ranges(const QTextCursor &cursor);
QList<QTextBlock> blocks(const QTextCursor &cursor);
/// Change the format of everything selected, or of what is typed next.
void reformat(QTextCursor &cursor, const std::function<void(QTextCharFormat &)> &change);
/// A format without what belongs to one character only (a to-do box, a link, a formula).
QTextCharFormat typing(QTextCharFormat format);
/// The format an empty line begins with. Use this, not setBlockCharFormat: it leaves table cells as they are.
void setLineFormat(QTextCursor line, QTextCharFormat format);

/// Apply the look of a block tag (heading sizes, code, quote) to the lines the cursor covers.
void setBlockTag(QTextCursor cursor, const QString &tag, const Style &style);
/// The lines the cursor covers become one piece of code; or, when they are code, ordinary words again.
/// Returns the cursor to go on with.
QTextCursor toggleCode(QTextCursor cursor, const Style &style);
/// The language of the code the cursor is in; empty: guessed from the code.
void setLanguage(QTextCursor cursor, const QString &language);
/// The id of a line as it is stored: that of code ends in its language, "ID-lg-python", which other versions keep.
QString storedId(const QTextBlockFormat &format);
QString bareId(const QString &stored, QString *language = nullptr);
void setDirection(QTextCursor cursor, const QString &dir);
void setAlign(QTextCursor cursor, const QString &align);
void insertFormula(QTextCursor &cursor, const QString &tex, bool ownLine, const Style &style);
/// Formulas alone on their line stand in the middle.
void centreFormulas(QTextDocument *doc);
/// Code at the very top or bottom of a box: room for its card there, which a line's own margins do not give.
void roomForCode(QTextDocument *doc);
/// Keep only what the format allows (for pasted HTML).
QString cleanPaste(const QString &html, const QStringList &pictures = {}); // `pictures`: the ids of the <img> to keep
/// Keep Arabic words joined where their format changes, by placing invisible joiners at the change.
/// They exist only on screen: save() and plain() leave them out. Returns true when it changed something.
bool join(QTextDocument *doc);
/// Text taken from a document, without the joiners.
QString plain(const QString &text);
/// The visible text of stored HTML (for search and titles).
QString plainText(const QString &html);
/// True when the box holds nothing worth keeping.
bool isEmpty(const QString &html);
/// More Arabic than Latin letters.
bool mostlyArabic(const QString &text);

QString tableHtml(QTextTable *table);
/// A table from its HTML, after the line the cursor is in. The cursor ends inside it.
QTextTable *insertTable(QTextCursor &cursor, const QString &html, const Style &style);

} // namespace sn::rich
