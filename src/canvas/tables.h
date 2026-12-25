// Tables in text boxes: building them, their look, and everything the Table tab does.
// Qt lays columns out from the left only, so a right-to-left table is kept in the document in the order it is
// seen; its real order comes back when it is saved, and Tab walks it from the right.
#pragma once
#include "richtext.h"
#include <QTextTable>

namespace sn::tbl {

QTextTable *create(QTextCursor &cursor, int rows, int columns, bool rtl, const rich::Style &style);
/// Borders, shading and header look, after anything changed.
void dress(QTextTable *table, const rich::Style &style);
bool rtl(const QTextTable *table);

struct Range { int row, column, rows, columns; };
Range selected(const QTextCursor &cursor, const QTextTable *table);

/// One command of the Table tab. False: the cursor is not in a table, or it makes no sense here.
bool edit(QTextCursor &cursor, const QString &what, const QString &value, const rich::Style &style);
/// Tab (+1) and Shift+Tab (-1). Tab in the last cell adds a row.
bool step(QTextCursor &cursor, int by, const rich::Style &style);
/// Left and right arrows at the edge of a cell go to the cell that is seen there.
bool arrow(QTextCursor &cursor, bool right);

/// Where the column borders are, in the document: one more than there are columns.
QList<double> edges(const QTextTable *table);
void setEdges(QTextTable *table, const QList<double> &x);
/// The border under a point: its table, and which of the inner borders; -1 for none.
int edgeAt(const QTextDocument *doc, QPointF at, double reach, QTextTable **table);
int widest(const QTextDocument *doc); // columns of the widest table

} // namespace sn::tbl
