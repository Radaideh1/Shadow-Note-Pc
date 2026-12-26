#include "tables.h"
#include <QAbstractTextDocumentLayout>
#include <QTextBlock>
#include <cmath>
#include <numeric>

namespace sn::tbl {

static constexpr double kPadding = 6;

bool rtl(const QTextTable *t) { return t->format().boolProperty(rich::TableRtlProp); }

QTextTable *create(QTextCursor &c, int rows, int columns, bool right, const rich::Style &st) {
    QTextTableFormat tf;
    tf.setBorder(1);
    tf.setBorderCollapse(true);
    tf.setCellPadding(kPadding);
    tf.setCellSpacing(0);
    tf.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
    tf.setWidth(QTextLength(QTextLength::PercentageLength, 100));
    if (right) tf.setProperty(rich::TableRtlProp, true);
    QTextTable *t = c.insertTable(std::clamp(rows, 1, 2000), std::clamp(columns, 1, 60), tf);
    // cells begin as plain lines, whatever the table was put into
    QTextBlockFormat bf;
    bf.setProperty(rich::TagProp, "div");
    bf.setProperty(rich::DirProp, "auto");
    bf.setLineHeight(st.lineHeight, QTextBlockFormat::MinimumHeight);
    QTextCharFormat cf;
    cf.setProperty(QTextFormat::FontPixelSize, st.size);
    for (QTextBlock b = t->firstCursorPosition().block(); b.isValid() && b.position() <= t->lastPosition(); b = b.next()) {
        QTextCursor one(b);
        one.setBlockFormat(bf);
        rich::setLineFormat(one, cf);
    }
    dress(t, st);
    return t;
}

template <class F> static void eachCell(const QTextTable *t, F f) {
    for (int r = 0; r < t->rows(); ++r)
        for (int c = 0; c < t->columns(); ++c) {
            QTextTableCell cell = t->cellAt(r, c);
            if (cell.isValid() && cell.row() == r && cell.column() == c) f(cell);
        }
}

void dress(QTextTable *t, const rich::Style &st) {
    const bool plain = t->format().boolProperty(rich::TablePlainProp), right = rtl(t);
    QColor line = st.mute;
    line.setAlpha(170);
    QColor head = st.accent;
    head.setAlpha(34);
    eachCell(t, [&](QTextTableCell &cell) {
        QTextTableCellFormat f = cell.format().toTableCellFormat();
        const QTextTableCellFormat was = f;
        f.setBorder(plain ? 0 : 1);
        f.setBorderStyle(plain ? QTextFrameFormat::BorderStyle_None : QTextFrameFormat::BorderStyle_Solid);
        f.setBorderBrush(line);
        if (f.hasProperty(rich::ShadeProp)) f.setBackground(f.colorProperty(rich::ShadeProp));
        else if (f.boolProperty(rich::HeadProp)) f.setBackground(head);
        else f.clearBackground();
        if (f != was) cell.setFormat(f);
        // in a right-to-left table numbers and Latin words stand at the right too
        for (auto it = cell.begin(); !it.atEnd(); ++it) {
            const QTextBlock b = it.currentBlock();
            if (!b.isValid() || b.blockFormat().hasProperty(rich::AlignProp) || b.blockFormat().alignment() == Qt::AlignHCenter) continue;
            if (b.blockFormat().stringProperty(rich::DirProp) == "ltr") continue;
            const Qt::Alignment want = right ? Qt::AlignRight | Qt::AlignAbsolute : Qt::Alignment(Qt::AlignLeft);
            if (b.blockFormat().alignment() == want) continue;
            QTextBlockFormat bf;
            bf.setAlignment(want);
            QTextCursor(b).mergeBlockFormat(bf);
        }
    });
}

Range selected(const QTextCursor &c, const QTextTable *t) {
    int r = -1, k = -1, rows = 0, cols = 0;
    if (c.hasComplexSelection() && c.currentTable() == t) c.selectedTableCells(&r, &rows, &k, &cols);
    if (r >= 0 && rows > 0) return {r, k, rows, cols};
    const QTextTableCell cell = t->cellAt(c);
    if (!cell.isValid()) return {0, 0, 1, 1};
    return {cell.row(), cell.column(), cell.rowSpan(), cell.columnSpan()};
}

static void choose(QTextCursor &c, const QTextTable *t, int r, int k, int rows, int cols) {
    const QTextTableCell a = t->cellAt(r, k), z = t->cellAt(r + rows - 1, k + cols - 1);
    if (!a.isValid() || !z.isValid()) return;
    c.setPosition(a.firstPosition());
    c.setPosition(z.lastPosition(), QTextCursor::KeepAnchor);
}

static QList<double> shares(const QTextTable *t) {
    QList<double> out;
    for (const QTextLength &l : t->format().columnWidthConstraints())
        if (l.type() == QTextLength::PercentageLength) out << l.rawValue();
    return out.size() == t->columns() ? out : QList<double>();
}

static void setShares(QTextTable *t, const QList<double> &w) {
    QTextTableFormat f = t->format();
    QList<QTextLength> l;
    const double sum = std::accumulate(w.begin(), w.end(), 0.0);
    if (sum > 0)
        for (double x : w) l << QTextLength(QTextLength::PercentageLength, x * 100 / sum);
    if (l.isEmpty()) f.clearColumnWidthConstraints();
    else f.setColumnWidthConstraints(l);
    t->setFormat(f);
}

/// New cells look like their neighbour's lines, but hold nothing of its own.
static void fresh(QTextTable *t, int r, int k, int fromRow, int fromColumn, bool head) {
    QTextTableCell cell = t->cellAt(r, k);
    const QTextTableCell from = t->cellAt(fromRow, fromColumn);
    if (cell == from || !cell.isValid() || !from.isValid()) return;
    QTextCharFormat look = cell.format();
    look.clearProperty(rich::ShadeProp);
    if (head) look.setProperty(rich::HeadProp, true);
    else look.clearProperty(rich::HeadProp);
    cell.setFormat(look);
    QTextBlockFormat bf = from.firstCursorPosition().blockFormat();
    bf.clearProperty(rich::IdProp);
    bf.setObjectIndex(-1); // not in its list
    if (const QString tag = bf.stringProperty(rich::TagProp); tag != "div" && tag != "p") {
        bf.setProperty(rich::TagProp, "div");
        bf.clearBackground();
        bf.setLeftMargin(0);
    }
    QTextCharFormat cf = rich::typing(from.firstCursorPosition().blockCharFormat());
    if (!head && cf.boolProperty(rich::AutoInkProp)) {
        cf.clearForeground();
        cf.clearProperty(QTextFormat::FontWeight);
        cf.clearProperty(rich::AutoInkProp);
    }
    QTextCursor c = cell.firstCursorPosition();
    c.setBlockFormat(bf);
    rich::setLineFormat(c, cf);
}

static void setHead(QTextTable *t, int row, bool on, const rich::Style &st) {
    eachCell(t, [&](QTextTableCell &cell) {
        if (cell.row() != row) return;
        QTextCharFormat look = cell.format();
        if (on) look.setProperty(rich::HeadProp, true);
        else look.clearProperty(rich::HeadProp);
        cell.setFormat(look);
        auto change = [&](QTextCharFormat &cf) {
            if (on && !cf.hasProperty(QTextFormat::ForegroundBrush)) {
                cf.setForeground(st.accent);
                cf.setProperty(rich::AutoInkProp, true);
                cf.setFontWeight(QFont::Bold);
            } else if (!on && cf.boolProperty(rich::AutoInkProp)) {
                cf.clearForeground();
                cf.clearProperty(rich::AutoInkProp);
                cf.clearProperty(QTextFormat::FontWeight);
            }
        };
        QTextCursor c = cell.firstCursorPosition();
        c.setPosition(cell.lastPosition(), QTextCursor::KeepAnchor);
        if (c.hasSelection()) rich::reformat(c, change);
        for (QTextBlock b = cell.firstCursorPosition().block(); b.isValid() && b.position() <= cell.lastPosition(); b = b.next()) {
            QTextCharFormat cf = b.charFormat();
            change(cf);
            rich::setLineFormat(QTextCursor(b), cf);
        }
    });
}

/// Written again from its HTML with the columns the other way round.
static QTextTable *turn(QTextCursor &c, QTextTable *t, const rich::Style &st) {
    const QTextTableCell cell = t->cellAt(c);
    const int row = cell.row(), column = t->columns() - cell.column() - cell.columnSpan();
    QString html = rich::tableHtml(t);
    if (rtl(t)) html.replace(0, html.indexOf('>'), html.left(html.indexOf('>')).remove(" dir=\"rtl\""));
    else html.insert(6, " dir=\"rtl\"");
    QTextCursor at(t->document());
    at.setPosition(t->firstPosition() - 1);
    t->removeRows(0, t->rows());
    // what was before the table stays, and only one empty line follows it
    QTextTable *made = rich::insertTable(at, html, st);
    const QTextTableCell back = made ? made->cellAt(row, std::max(0, column)) : QTextTableCell();
    c = back.isValid() ? back.firstCursorPosition() : at;
    return made;
}

static bool origin(const QTextTable *t, int r, int k) {
    const QTextTableCell c = t->cellAt(r, k);
    return c.row() == r && c.column() == k;
}

/// Joining cells leaves an empty line for each that had nothing: they go.
static void tighten(const QTextTableCell &cell) {
    for (bool again = true; again;) {
        again = false;
        const QTextBlock first = cell.firstCursorPosition().block(), last = cell.lastCursorPosition().block();
        if (first == last) return;
        for (QTextBlock b = first; b.isValid() && b.position() <= last.position(); b = b.next()) {
            if (!b.text().isEmpty()) continue;
            QTextCursor e(b);
            if (b == last) e.deletePreviousChar();
            else e.deleteChar();
            again = true;
            break;
        }
    }
}

bool edit(QTextCursor &c, const QString &what, const QString &value, const rich::Style &st) {
    QTextTable *t = c.currentTable();
    if (!t) return false;
    const Range s = selected(c, t);
    const bool head = t->cellAt(0, 0).format().boolProperty(rich::HeadProp);
    if (what == "select-table") { choose(c, t, 0, 0, t->rows(), t->columns()); return true; }
    if (what == "select-row") { choose(c, t, s.row, 0, s.rows, t->columns()); return true; }
    if (what == "select-column") { choose(c, t, 0, s.column, t->rows(), s.columns); return true; }
    if (what == "select-cell") { choose(c, t, s.row, s.column, s.rows, s.columns); return true; }

    QTextCursor whole(t->document());
    whole.beginEditBlock();
    bool done = true, alive = true;
    auto stay = [&](int r, int k) {
        const QTextTableCell cell = t->cellAt(std::clamp(r, 0, t->rows() - 1), std::clamp(k, 0, t->columns() - 1));
        if (cell.isValid()) c = cell.firstCursorPosition();
    };
    if (what == "row+" || what == "row-above") {
        const int at = what == "row+" ? s.row + s.rows : s.row;
        const int from = what == "row+" ? s.row + s.rows - 1 : s.row;
        t->insertRows(at, s.rows);
        for (int r = at; r < at + s.rows; ++r)
            for (int k = 0; k < t->columns(); ++k)
                if (origin(t, r, k)) fresh(t, r, k, what == "row+" ? from : from + s.rows, k, false);
        stay(at, s.column);
    } else if (what == "col+" || what == "col-left") {
        const int at = what == "col+" ? s.column + s.columns : s.column;
        const int from = what == "col+" ? s.column + s.columns - 1 : s.column;
        QList<double> w = shares(t);
        if (t->columns() + s.columns > 60) done = false;
        else {
            t->insertColumns(at, s.columns);
            for (int r = 0; r < t->rows(); ++r)
                for (int k = at; k < at + s.columns; ++k)
                    if (origin(t, r, k))
                        fresh(t, r, k, r, what == "col+" ? from : from + s.columns, t->cellAt(r, what == "col+" ? from : from + s.columns).format().boolProperty(rich::HeadProp));
            if (!w.isEmpty()) {
                const double each = std::accumulate(w.begin(), w.end(), 0.0) / double(w.size());
                for (int k = 0; k < s.columns; ++k) w.insert(at, each);
                setShares(t, w);
            }
            stay(s.row, at);
        }
    } else if (what == "row-") {
        alive = s.rows < t->rows();
        const int next = t->firstPosition() - 1;
        t->removeRows(s.row, s.rows);
        if (alive) stay(s.row, s.column);
        else c.setPosition(next);
    } else if (what == "col-") {
        alive = s.columns < t->columns();
        const int next = t->firstPosition() - 1;
        QList<double> w = shares(t);
        t->removeColumns(s.column, s.columns);
        if (alive) {
            if (!w.isEmpty()) { w.remove(s.column, s.columns); setShares(t, w); }
            stay(s.row, s.column);
        } else c.setPosition(next);
    } else if (what == "table-") {
        const int next = t->firstPosition() - 1;
        t->removeRows(0, t->rows());
        alive = false;
        c.setPosition(next);
    } else if (what == "merge") {
        if (s.rows * s.columns < 2 || (t->cellAt(s.row, s.column).rowSpan() == s.rows && t->cellAt(s.row, s.column).columnSpan() == s.columns)) done = false;
        else {
            t->mergeCells(s.row, s.column, s.rows, s.columns);
            tighten(t->cellAt(s.row, s.column));
            stay(s.row, s.column);
        }
    } else if (what == "split") {
        const QTextTableCell cell = t->cellAt(s.row, s.column);
        if (cell.rowSpan() > 1 || cell.columnSpan() > 1) {
            const int rows = cell.rowSpan(), cols = cell.columnSpan();
            const bool wasHead = cell.format().boolProperty(rich::HeadProp);
            t->splitCell(s.row, s.column, 1, 1);
            for (int r = s.row; r < s.row + rows; ++r)
                for (int k = s.column; k < s.column + cols; ++k)
                    if (r != s.row || k != s.column) fresh(t, r, k, s.row, s.column, wasHead && r == s.row);
        } else if (t->columns() < 60) { // one cell in two: a new column, joined to its neighbour in the other rows
            QList<double> w = shares(t);
            const int k = s.column;
            t->insertColumns(k + 1, 1);
            for (int r = 0; r < t->rows(); ++r) {
                if (!origin(t, r, k) && t->cellAt(r, k).row() != r) continue;
                if (r == s.row) { fresh(t, r, k + 1, r, k, cell.format().boolProperty(rich::HeadProp)); continue; }
                const QTextTableCell left = t->cellAt(r, k);
                if (left == t->cellAt(r, k + 1)) continue; // it spans both already
                t->mergeCells(left.row(), left.column(), left.rowSpan(), left.columnSpan() + 1);
                tighten(t->cellAt(r, k));
            }
            if (!w.isEmpty()) { w[k] /= 2; w.insert(k, w[k]); setShares(t, w); }
        } else done = false;
        if (done) stay(s.row, s.column);
    } else if (what == "borders") {
        QTextTableFormat f = t->format();
        if (f.boolProperty(rich::TablePlainProp)) f.clearProperty(rich::TablePlainProp);
        else f.setProperty(rich::TablePlainProp, true);
        t->setFormat(f);
    } else if (what == "shade") {
        const QColor q = QColor::fromString(value);
        for (int r = s.row; r < s.row + s.rows; ++r)
            for (int k = s.column; k < s.column + s.columns; ++k) {
                if (!origin(t, r, k)) continue;
                QTextTableCell cell = t->cellAt(r, k);
                QTextCharFormat f = cell.format();
                if (q.isValid()) f.setProperty(rich::ShadeProp, q);
                else f.clearProperty(rich::ShadeProp);
                cell.setFormat(f);
            }
    } else if (what == "head") {
        setHead(t, 0, !head, st);
    } else if (what == "even") {
        setShares(t, QList<double>(t->columns(), 100.0 / t->columns()));
    } else if (what == "fit") {
        setShares(t, {});
    } else if (what == "turn") {
        t = turn(c, t, st);
        alive = t != nullptr;
    } else {
        done = false;
    }
    if (done && alive && t) dress(t, st);
    whole.endEditBlock();
    return done;
}

bool step(QTextCursor &c, int by, const rich::Style &st) {
    QTextTable *t = c.currentTable();
    if (!t) return false;
    const QTextTableCell now = t->cellAt(c);
    const bool right = rtl(t);
    const int cols = t->columns(), rows = t->rows();
    auto logical = [&](int k) { return right ? cols - 1 - k : k; };
    int at = now.row() * cols + logical(right ? now.column() + now.columnSpan() - 1 : now.column());
    for (;;) {
        at += by;
        if (at < 0) return true;
        if (at >= rows * cols) {
            QTextCursor last = t->cellAt(rows - 1, 0).firstCursorPosition();
            if (!edit(last, "row+", {}, st)) return true;
            c = t->cellAt(t->rows() - 1, logical(0)).firstCursorPosition();
            return true;
        }
        const int r = at / cols, k = logical(at % cols);
        const QTextTableCell cell = t->cellAt(r, k);
        if (cell == now || cell.row() != r || (right ? cell.column() + cell.columnSpan() - 1 : cell.column()) != k) continue;
        c = cell.firstCursorPosition();
        c.setPosition(cell.lastPosition(), QTextCursor::KeepAnchor); // its words are selected, as in OneNote
        return true;
    }
}

bool arrow(QTextCursor &c, bool toRight) {
    QTextTable *t = c.currentTable();
    if (!t || c.hasSelection()) return false;
    const QTextTableCell cell = t->cellAt(c);
    const bool rightward = c.block().textDirection() == Qt::RightToLeft;
    const bool forward = toRight != rightward; // which way the text itself runs
    if (c.position() != (forward ? cell.lastPosition() : cell.firstPosition())) return false;
    const int k = toRight ? cell.column() + cell.columnSpan() : cell.column() - 1;
    if (k < 0 || k >= t->columns()) return false;
    const QTextTableCell to = t->cellAt(cell.row(), k);
    const bool enterAtStart = toRight != (to.firstCursorPosition().block().textDirection() == Qt::RightToLeft);
    c = enterAtStart ? to.firstCursorPosition() : to.lastCursorPosition();
    return true;
}

QList<double> edges(const QTextTable *t) {
    const auto *layout = t->document()->documentLayout();
    const int cols = t->columns();
    const double pad = t->format().cellPadding();
    QList<double> x(cols + 1, -1);
    for (int r = 0; r < t->rows() && x.contains(-1); ++r)
        for (int k = 0; k < cols; ++k) {
            const QTextTableCell cell = t->cellAt(r, k);
            if (cell.row() != r || cell.column() != k) continue;
            const QTextBlock b = cell.firstCursorPosition().block();
            const QRectF box = layout->blockBoundingRect(b);
            if (x[k] < 0) x[k] = box.left() - b.blockFormat().leftMargin() - pad;
            if (k + cell.columnSpan() == cols && x[cols] < 0) x[cols] = box.right() + pad;
        }
    return x.contains(-1) ? QList<double>() : x;
}

void setEdges(QTextTable *t, const QList<double> &x) {
    QList<double> w;
    for (int i = 0; i + 1 < x.size(); ++i) w << std::max(1.0, x[i + 1] - x[i]);
    if (w.size() == t->columns()) setShares(t, w);
}

int edgeAt(const QTextDocument *doc, QPointF at, double reach, QTextTable **table) {
    for (QTextFrame *f : doc->rootFrame()->childFrames()) {
        auto *t = qobject_cast<QTextTable *>(f);
        if (!t) continue;
        const auto *layout = doc->documentLayout();
        const double top = layout->blockBoundingRect(t->firstCursorPosition().block()).top() - t->format().cellPadding();
        const double bottom = layout->frameBoundingRect(t).height() + top;
        if (at.y() < top || at.y() > bottom) continue;
        const QList<double> x = edges(t);
        for (int i = 1; i + 1 < x.size(); ++i)
            if (std::abs(x[i] - at.x()) <= reach) { *table = t; return i; }
    }
    return -1;
}

int widest(const QTextDocument *doc) {
    int n = 0;
    for (QTextFrame *f : doc->rootFrame()->childFrames())
        if (auto *t = qobject_cast<QTextTable *>(f)) n = std::max(n, t->columns());
    return n;
}

} // namespace sn::tbl
