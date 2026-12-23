// Text boxes: the allowed HTML subset <-> QTextDocument, without losing line ids, directions,
// to-dos or page links.
#pragma once
#include <QColor>
#include <QTextCursor>
#include <QTextDocument>

namespace sn::rich {

enum Prop {
    IdProp = QTextFormat::UserProperty + 1, // line id (block)
    DirProp,     // "auto" | "rtl" | "ltr" (block)
    TagProp,     // div | p | h1 | h2 | h3 | pre | blockquote | hr (block)
    CodeProp,    // <code>
    MarkProp,    // <mark>
    TodoProp,    // 0 | 1 (the box character)
    LinkPProp,   // nlink page
    LinkBProp    // nlink line
};

struct Style {
    QColor ink;
    QColor accent;
    QColor mute;
    int size = 18;
    double lineHeight = 28;
};

void load(QTextDocument *doc, const QString &html, const Style &style);
/// Lines without an id get one.
QString save(QTextDocument *doc);
/// Apply the look of a block tag (heading sizes, code, quote) to the block under the cursor.
void setBlockTag(QTextCursor cursor, const QString &tag, const Style &style);
void setDirection(QTextCursor cursor, const QString &dir);
/// Keep only what the format allows (for pasted HTML).
QString cleanPaste(const QString &html);
/// Keep Arabic words joined where their format changes, by placing invisible joiners at the change.
/// They exist only on screen: save() and plain() leave them out. Returns true when it changed something.
bool join(QTextDocument *doc);
/// Text taken from a document, without the joiners.
QString plain(const QString &text);
/// The visible text of stored HTML (for search and titles).
QString plainText(const QString &html);
/// True when the box holds nothing worth keeping.
bool isEmpty(const QString &html);

} // namespace sn::rich
