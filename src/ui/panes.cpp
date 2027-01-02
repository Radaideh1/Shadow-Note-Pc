#include "panes.h"
#include "canvas/clip.h"
#include "pickers.h"
#include "skin.h"
#include "theme.h"
#include <cmath>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QShortcut>
#include <QStyleOptionToolButton>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QMouseEvent>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace sn {

/// The right edge of a column: drag it to make that column wider or narrower. The page takes up the
/// difference, the other columns stay as they are.
class Grip : public QWidget {
public:
    Grip(QWidget *column, const QString &key, int least) : QWidget(column->parentWidget()), m_column(column), m_key(key), m_least(least) {
        setObjectName("grip");
        setAttribute(Qt::WA_StyledBackground);
        setAttribute(Qt::WA_Hover);
        setFixedWidth(7);
        setCursor(Qt::SplitHCursor);
    }

protected:
    void paintEvent(QPaintEvent *e) override {
        const Skin *k = Theme::get().skin();
        if (!k || !k->paper) { QWidget::paintEvent(e); return; }
        // the names' strip goes on over it
        QPainter g(this);
        const QWidget *head = m_column->findChild<QWidget *>("head");
        const int strip = head ? head->height() : 0;
        skin::band(g, this, QRect(0, 0, width(), strip));
        QColor line = QColor::fromRgb(k->bandLine);
        g.fillRect(QRectF(0, strip - 1.5, width(), 1.5), line);
        // the line between two columns; beside the page it touches the scene
        const int x = m_column->objectName() == "sections" ? 0 : width() - 1;
        line.setAlpha(140);
        g.fillRect(x, 0, 1, strip, line);
        g.fillRect(x, strip, 1, height() - strip, Theme::get().c(Theme::get().p().line));
        if (underMouse()) g.fillRect(rect(), QColor(128, 128, 128, 70));
    }
    void mousePressEvent(QMouseEvent *e) override {
        m_from = e->globalPosition().x();
        m_width = m_column->width();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!(e->buttons() & Qt::LeftButton)) return;
        const int w = std::clamp(m_width + int(e->globalPosition().x() - m_from), m_least, 460);
        m_column->setFixedWidth(w);
        Theme::get().prefs().setValue(m_key, w);
        if (auto *panes = qobject_cast<Panes *>(m_column->parentWidget())) emit panes->widthChanged();
    }

private:
    QWidget *m_column;
    QString m_key;
    int m_least, m_width = 0;
    double m_from = 0;
};

// ---------------------------------------------------------------- the rows
// All of them are drawn here, in every look: bags with their name on up to two lines, groups as cards around their
// books, sections, and pages with their date.

namespace {
constexpr int kEdge = 12;       // from the column's edge to a card
constexpr int kCard = 36;       // how high a group's own row is
constexpr int kStep = 12;       // how much further in a group's books start
constexpr int kUnder = 9;       // from the last book to the end of its card

struct Colours { QColor ink, mute; };

/// A name on at most `most` lines; what does not fit ends in an ellipsis.
QStringList lines(const QString &text, const QFont &font, int width, int most) {
    const QFontMetrics fm(font);
    if (most < 2 || fm.horizontalAdvance(text) <= width) return {fm.elidedText(text, Qt::ElideRight, width)};
    QTextLayout layout(text, font);
    QTextOption wrap;
    wrap.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(wrap);
    layout.beginLayout();
    QStringList out;
    while (out.size() < most) {
        QTextLine line = layout.createLine();
        if (!line.isValid()) break;
        line.setLineWidth(width);
        const bool last = out.size() == most - 1;
        out << (last ? fm.elidedText(text.mid(line.textStart()).trimmed(), Qt::ElideRight, width) : text.mid(line.textStart(), line.textLength()).trimmed());
    }
    layout.endLayout();
    return out;
}

class Rows : public QStyledItemDelegate {
public:
    explicit Rows(Tree *tree) : QStyledItemDelegate(tree), m_tree(tree) {}

    static QFont font(const QString &kind) {
        const Theme &th = Theme::get();
        return th.names(kind == "bag" ? 15 : 14, kind == "section" ? QFont::Bold : kind == "group" || kind == "bag" ? QFont::DemiBold : QFont::Medium);
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &i) const override {
        const QString kind = i.data(Tree::kKind).toString();
        const int width = m_tree->viewport()->width();
        int h = 38;
        if (kind == "bag") h = 58 + (lines(i.data().toString(), font(kind), width - 76 - 18, 2).size() > 1 ? 4 : 0);
        if (kind == "group") h = kCard + 8;
        if (kind == "book") h = i.data(Tree::kDepth).toInt() ? 35 : 40;
        if (kind == "section") h = 42;
        if (kind == "page") h = 52;
        return {60, h + kUnder * i.data(Tree::kCloses).toInt() + (i.data(Tree::kCloses).toInt() ? 4 : 0)};
    }

    void paint(QPainter *g, const QStyleOptionViewItem &o, const QModelIndex &i) const override {
        const Theme &th = Theme::get();
        const Skin *k = th.skin();
        const QString kind = i.data(Tree::kKind).toString(), text = i.data().toString();
        const QRect row(0, o.rect.top(), m_tree->viewport()->width(), o.rect.height());
        const bool chosen = (o.state & QStyle::State_Selected) && kind != "group", over = o.state & QStyle::State_MouseOver;
        QColor tint = i.data(Tree::kTint).value<QColor>();
        if (chosen && tint.isValid() && k && k->paper) tint = apart(tint, k->chosenRow());
        const int depth = i.data(Tree::kDepth).toInt(), closes = i.data(Tree::kCloses).toInt();
        const bool deep = k && k->paper && (kind == "section" || kind == "page");
        Colours c{th.c(deep ? k->sideInk : th.p().ink), th.c(deep ? k->sideMute : th.p().mute)};
        g->save();
        g->setRenderHint(QPainter::Antialiasing);
        g->setRenderHint(QPainter::SmoothPixmapTransform);
        const int content = row.height() - (closes ? kUnder * closes + 4 : 0); // without the ends of the cards
        for (int d = 0; d < depth; ++d) side(*g, row, d, depth - d <= closes ? row.top() + content + kUnder * (depth - d) - 1 : -1);

        if (kind == "group") {
            card(*g, row, content, depth, i, c, over);
        } else {
            QRect r(row.left() + 10, row.top() + 3, row.width() - 20, content - 6);
            if (kind == "book") r = QRect(row.left() + kEdge + kStep * depth, row.top() + 2, 0, content - 4);
            if (kind == "book") r.setRight(row.right() - kEdge - (depth ? 5 + 4 * (depth - 1) : 0));
            if (kind == "page") r.adjust(0, 0, 0, 1);
            if (chosen) frame(*g, r, c);
            else if (over) {
                QColor h = deep ? c.ink : th.c(th.p().hov);
                if (deep || (k && k->paper)) { h = c.ink; h.setAlpha(24); }
                g->setPen(Qt::NoPen);
                g->setBrush(h);
                g->drawRoundedRect(r, 10, 10);
            }
            if (kind == "bag") {
                g->drawPixmap(QPoint(r.left() + 12, r.center().y() - 18), th.tinted("IconBag", tint, 38));
                const QFont f = font(kind);
                const QStringList all = lines(text, f, r.right() - 8 - (row.left() + 76), 2);
                write(*g, QRect(row.left() + 76, r.top(), r.right() - 8 - (row.left() + 76), r.height()), all, f, c.ink);
            } else if (kind == "book") {
                const int x = r.left() + (depth ? 22 : 12);
                g->drawPixmap(QPoint(x, r.center().y() - 11), th.tinted("IconBook", tint, 23));
                const QRect at(x + 36, r.top(), r.right() - 8 - (x + 36), r.height());
                const QFont f = font(kind);
                write(*g, at, lines(text, f, at.width(), 1), f, c.ink);
            } else if (kind == "section") {
                chevron(*g, QPointF(r.left() + 10, r.center().y() + 1), i.data(Tree::kOpen).toBool(), true, c.ink);
                g->drawPixmap(QPoint(r.left() + 20, r.center().y() - 11), th.tinted("IconSection", tint, 24));
                // the dots, and the number of pages before them
                g->setPen(Qt::NoPen);
                g->setBrush(c.ink);
                const QRect dots = dotsOf(row);
                for (int n = -1; n < 2; ++n) g->drawEllipse(QPointF(dots.center().x() + 0.5 + n * 6, r.center().y() + 1), 1.8, 1.8);
                const QFont f = font(kind), small = th.names(13, QFont::Medium);
                const QString count = i.data(Tree::kNote).toString();
                const int wide = QFontMetrics(small).horizontalAdvance(count);
                write(*g, QRect(dots.left() - wide - 4, r.top(), wide + 2, r.height()), {count}, small, c.mute);
                const QRect at(r.left() + 48, r.top(), dots.left() - wide - 12 - (r.left() + 48), r.height());
                write(*g, at, lines(text, f, at.width(), 1), f, c.ink);
            } else {
                const QColor own = tint.isValid() && !chosen ? tint : c.ink;
                g->drawPixmap(QPoint(r.left() + 12, r.center().y() - 11), sheet(i.data(Tree::kPdf).toBool() ? "pdf" : "sheet", tint.isValid() ? tint : own));
                const QRect at(r.left() + 46, r.top() + 5, r.width() - 46 - 10, r.height() - 10);
                const QFont f = font(kind), small = th.names(12, QFont::Normal);
                const QString when = i.data(Tree::kNote).toString();
                const int upper = when.isEmpty() ? at.height() : at.height() * 56 / 100;
                write(*g, QRect(at.left(), at.top(), at.width(), upper), lines(text, f, at.width(), 1), f, c.ink);
                if (!when.isEmpty()) write(*g, QRect(at.left(), at.top() + upper, at.width(), at.height() - upper), {when}, small, chosen ? c.ink : c.mute);
            }
        }
        g->restore();
    }

    static QRect dotsOf(const QRect &row) { return {row.right() - 42, row.top(), 34, row.height()}; }

private:
    /// A colour that is all but the open row's own gives way to that of its words.
    static QColor apart(const QColor &tint, const Skin::Row &row) {
        const int off = std::abs(tint.red() - row.fill.red()) + std::abs(tint.green() - row.fill.green()) + std::abs(tint.blue() - row.fill.blue());
        return off < 110 ? row.ink : tint;
    }

    static QPixmap sheet(const QString &name, const QColor &color, int size = 22) {
        static QHash<QString, QPixmap> kept;
        QPixmap &px = kept[name + color.name()];
        if (px.isNull()) {
            px = Theme::get().icon(name, color).pixmap(QSize(48, 48), 1.0);
            px.setDevicePixelRatio(48.0 / size);
        }
        return px;
    }

    static void write(QPainter &g, const QRect &at, const QStringList &all, const QFont &font, const QColor &color) {
        g.setFont(font);
        g.setPen(color);
        // the letters themselves are in the middle, whatever room a font wants around them
        const double step = font.pixelSize() * 1.28, first = at.top() + at.height() / 2.0 + QFontMetricsF(font).capHeight() / 2 - step * (all.size() - 1) / 2;
        for (int n = 0; n < all.size(); ++n) {
            g.setLayoutDirection(all[n].isRightToLeft() ? Qt::RightToLeft : Qt::LeftToRight);
            g.drawText(QPointF(at.left(), std::round(first + step * n)), all[n]);
        }
    }

    static void chevron(QPainter &g, const QPointF &at, bool open, bool section, const QColor &color) {
        g.setBrush(Qt::NoBrush);
        g.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        // a group's points up while it is open; a section's points down, and to its name when closed
        const double x = at.x(), y = at.y();
        if (section && !open) g.drawPolyline(QPolygonF{{x - 2.5, y - 4.5}, {x + 2, y}, {x - 2.5, y + 4.5}});
        else if (section || !open) g.drawPolyline(QPolygonF{{x - 4.5, y - 2.5}, {x, y + 2}, {x + 4.5, y - 2.5}});
        else g.drawPolyline(QPolygonF{{x - 4.5, y + 2}, {x, y - 2.5}, {x + 4.5, y + 2}});
    }

    /// The row that is open. In the looks with frames its edge glows.
    void frame(QPainter &g, const QRect &row, Colours &c) const {
        const Theme &th = Theme::get();
        const Skin *k = th.skin();
        const QRectF r = QRectF(row).adjusted(0.8, 0.8, -0.8, -0.8);
        if (k && k->paper) {
            const Skin::Row own = k->chosenRow();
            g.setPen(QPen(own.edge, 1.4));
            g.setBrush(own.fill);
            c = {own.ink, own.ink};
        } else {
            if (k)
                for (int glow = 3; glow > 0; --glow) {
                    QColor soft = th.accent();
                    soft.setAlphaF(0.55f * float(4 - glow) / 10);
                    g.setPen(QPen(soft, 2));
                    g.setBrush(Qt::NoBrush);
                    g.drawRoundedRect(r.adjusted(2 - glow, 2 - glow, glow - 2, glow - 2), 9 + glow, 9 + glow);
                }
            g.setPen(QPen(th.accent(), 1.5));
            g.setBrush(th.c(th.p().selb));
        }
        g.drawRoundedRect(r, 10, 10);
    }

    static QColor cardLine() {
        const Theme &th = Theme::get();
        const Skin *k = th.skin();
        QColor q = th.c(k && k->paper ? k->button : th.p().line);
        if (k && k->paper) q.setAlpha(th.p().dark ? 120 : 190);
        else q = QColor((q.red() * 3 + th.c(th.p().mute).red()) / 4, (q.green() * 3 + th.c(th.p().mute).green()) / 4, (q.blue() * 3 + th.c(th.p().mute).blue()) / 4);
        return q;
    }
    static QRectF cardRect(const QRect &row, int depth) {
        return QRectF(row.left() + kEdge + kStep * depth + 0.5, row.top() + 4.5, row.width() - 2 * kEdge - kStep * depth - 4 * depth - 1, kCard - 1);
    }

    /// A group's own row.
    void card(QPainter &g, const QRect &row, int content, int depth, const QModelIndex &i, const Colours &c, bool over) const {
        const Theme &th = Theme::get();
        const QRectF r = cardRect(row, depth);
        const bool filled = m_tree->model()->hasChildren(i), open = filled && i.data(Tree::kOpen).toBool();
        // its sides go on down to its books
        if (open) {
            g.setPen(QPen(cardLine(), 1));
            g.drawLine(QPointF(r.left(), r.center().y()), QPointF(r.left(), row.top() + content));
            g.drawLine(QPointF(r.right(), r.center().y()), QPointF(r.right(), row.top() + content));
        }
        QColor fill = th.p().dark ? QColor(255, 255, 255, 9) : QColor(255, 255, 255, 62);
        if (over) { fill = c.ink; fill.setAlpha(26); }
        g.setPen(QPen(cardLine(), 1));
        g.setBrush(fill);
        g.drawRoundedRect(r, 10, 10);
        const int x = int(r.left()) + 14, y = int(r.center().y());
        const QColor tint = i.data(Tree::kTint).value<QColor>();
        g.drawPixmap(QPoint(x, y - 12), sheet("layers", th.p().dark ? tint : tint.darker(130), 25));
        if (filled) chevron(g, QPointF(r.right() - 16, r.center().y() + 0.5), open, false, c.ink);
        const QRect at(x + 38, int(r.top()), int(r.right()) - (filled ? 28 : 10) - (x + 38), int(r.height()));
        const QFont f = font("group");
        write(g, at, lines(i.data().toString(), f, at.width(), 1), f, c.ink);
    }

    /// The sides of the card this row is in; `end`: where it closes (-1: further down).
    static void side(QPainter &g, const QRect &row, int depth, int end) {
        const QRectF r = cardRect(row, depth);
        g.setPen(QPen(cardLine(), 1));
        g.setBrush(Qt::NoBrush);
        if (end < 0) {
            g.drawLine(QPointF(r.left(), row.top()), QPointF(r.left(), row.bottom() + 1));
            g.drawLine(QPointF(r.right(), row.top()), QPointF(r.right(), row.bottom() + 1));
            return;
        }
        const double b = end + 0.5, q = 10;
        QPainterPath p(QPointF(r.left(), row.top()));
        p.lineTo(r.left(), b - q);
        p.arcTo(QRectF(r.left(), b - 2 * q, 2 * q, 2 * q), 180, 90);
        p.lineTo(r.right() - q, b);
        p.arcTo(QRectF(r.right() - 2 * q, b - 2 * q, 2 * q, 2 * q), 270, 90);
        p.lineTo(r.right(), row.top());
        g.drawPath(p);
    }

    Tree *m_tree;
};

/// A button under a list: its sign and its word stand together in the middle.
class Adder : public QToolButton {
public:
    using QToolButton::QToolButton;
    QSize sizeHint() const override { return {fontMetrics().horizontalAdvance(text()) + 44, 38}; }
    QSize minimumSizeHint() const override { return {fontMetrics().horizontalAdvance(text()) + 24, 38}; }

protected:
    void paintEvent(QPaintEvent *) override {
        QStyleOptionToolButton o;
        initStyleOption(&o);
        o.text.clear();
        o.icon = {};
        QPainter g(this);
        style()->drawComplexControl(QStyle::CC_ToolButton, &o, &g, this);
        const Theme &th = Theme::get();
        const Skin *k = th.skin();
        const int word = fontMetrics().horizontalAdvance(text()), sign = 13, gap = width() > word + 46 ? 7 : 3;
        const int x = (width() - word - sign - gap) / 2;
        // the sign, drawn so that it is as strong on every screen
        g.setRenderHint(QPainter::Antialiasing);
        g.setPen(QPen(k && k->paper ? th.c(k->plus) : th.accent(), 1.7, Qt::SolidLine, Qt::RoundCap));
        const QPointF mid(x + sign / 2.0, height() / 2.0);
        g.drawLine(mid - QPointF(5.5, 0), mid + QPointF(5.5, 0));
        g.drawLine(mid - QPointF(0, 5.5), mid + QPointF(0, 5.5));
        g.setPen(k && !k->paper ? th.accent() : th.c(th.p().ink));
        g.setLayoutDirection(Qt::LeftToRight);
        g.drawText(QPointF(x + sign + gap, std::round(height() / 2.0 + QFontMetricsF(font()).capHeight() / 2)), text());
    }
};

/// The program's own picture, with a thin light rim where it stands on something dark.
QPixmap ownPicture(int size, const QColor &rim) {
    const int px = size * 2;
    const QPixmap plain = QPixmap(":/icons/shadownote.png").scaled(px - 4, px - 4, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPixmap out(px, px);
    out.fill(Qt::transparent);
    QPainter g(&out);
    if (rim.isValid()) {
        QPixmap back(plain);
        QPainter b(&back);
        b.setCompositionMode(QPainter::CompositionMode_SourceIn);
        b.fillRect(back.rect(), rim);
        b.end();
        for (const QPoint &p : {QPoint(0, 2), QPoint(4, 2), QPoint(2, 0), QPoint(2, 4), QPoint(1, 1), QPoint(3, 3), QPoint(1, 3), QPoint(3, 1)}) g.drawPixmap(p, back);
    }
    g.drawPixmap(2, 2, plain);
    g.end();
    out.setDevicePixelRatio(2);
    return out;
}

/// A column's name: it gets shorter with an ellipsis instead of pushing anything.
class HeadLabel : public QLabel {
public:
    using QLabel::QLabel;
    QSize minimumSizeHint() const override { return {20, QLabel::minimumSizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter g(this);
        g.setPen(palette().color(QPalette::WindowText));
        g.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter | Qt::AlignAbsolute, fontMetrics().elidedText(text(), Qt::ElideRight, width()));
    }
};
} // namespace

Tree::Tree(QWidget *parent) : QTreeWidget(parent) {
    setHeaderHidden(true);
    setIndentation(0); // the rows draw themselves, and stand in by themselves
    setItemDelegate(new Rows(this));
    setVerticalScrollMode(ScrollPerPixel);
    viewport()->setAttribute(Qt::WA_Hover);
    setRootIsDecorated(false);
    setDragDropMode(QAbstractItemView::InternalMove);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setExpandsOnDoubleClick(false);
    setFrameShape(QFrame::NoFrame);
}

void Tree::dropEvent(QDropEvent *e) {
    // the library decides where it goes; the widget is filled again from it
    e->setDropAction(Qt::IgnoreAction);
    e->accept();
    QTreeWidgetItem *moved = currentItem();
    QTreeWidgetItem *over = itemAt(e->position().toPoint());
    if (!moved) return;
    int where = 0;
    if (over) {
        const QRect r = visualItemRect(over);
        const double f = (e->position().y() - r.top()) / std::max(1, r.height());
        where = f < 0.3 ? -1 : f > 0.7 ? 1 : 0;
    }
    const QString id = idOf(moved), target = idOf(over);
    QTimer::singleShot(0, this, [this, id, target, where] { emit dropped(id, target, where); });
}

int Tree::contentHeight() const {
    const QTreeWidgetItem *last = topLevelItem(topLevelItemCount() - 1);
    while (last && last->isExpanded() && last->childCount()) last = last->child(last->childCount() - 1);
    return last ? visualItemRect(last).bottom() + 1 + verticalScrollBar()->value() : 0;
}

QRect Tree::dotsRect(const QTreeWidgetItem *i) const {
    if (!i || i->data(0, kKind).toString() != "section") return {};
    const QRect r = visualItemRect(i);
    return Rows::dotsOf(QRect(0, r.top(), viewport()->width(), r.height()));
}

void Tree::mousePressEvent(QMouseEvent *e) {
    QTreeWidgetItem *i = itemAt(e->position().toPoint());
    if (e->button() == Qt::LeftButton && i && dotsRect(i).contains(e->position().toPoint())) {
        e->accept();
        // the menu can change the rows: not from inside their own event
        QTimer::singleShot(0, this, [this, id = idOf(i), at = e->globalPosition().toPoint()] { emit dotsPressed(id, at); });
        return;
    }
    QTreeWidget::mousePressEvent(e);
}

void Tree::resizeEvent(QResizeEvent *e) {
    QTreeWidget::resizeEvent(e);
    // a name can need one line more or less
    if (e->size().width() != e->oldSize().width()) scheduleDelayedItemsLayout();
}

Panes::Panes(Library *lib, QWidget *parent) : QWidget(parent), m_lib(lib) {
    m_row = new QHBoxLayout(this);
    m_row->setContentsMargins(0, 0, 0, 0);
    m_row->setSpacing(0);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    m_back = new Part(Part::Side, this);
    m_bags = column("bags", "SHIORI", &m_bagsHead, &m_bagsBox);
    m_books = column("books", "Books", &m_booksHead, &m_booksBox);
    m_sections = column("sections", "Sections", &m_sectionsHead, &m_sectionsBox);

    // the buttons that add things stand under each list
    auto adders = [this](int column) {
        auto *row = new QHBoxLayout;
        row->setContentsMargins(10, 8, 10, 12);
        row->setSpacing(7);
        m_columns[column].rows->addLayout(row);
        m_columns[column].adders = row;
        return row;
    };
    auto adder = [this](QHBoxLayout *row, const QString &text, const QString &tip, std::function<void()> fn) {
        auto *b = new Adder;
        b->setObjectName("adder");
        b->setText(text);
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(b, &QToolButton::clicked, this, fn);
        row->addWidget(b, int(text.size()) + 5); // the room goes by the words
    };
    adder(adders(0), "Bag", "New bag", [this] { newItem("bag", {}); });
    adder(adders(1), "Book", "New book (inside the group you are in), with its first section and page", [this] { newItem("book", bookParent()); });
    auto *secs = adders(2);
    adder(secs, "Section", "New section (Ctrl+Shift+N)", [this] { newItem("section", m_book); });
    adder(secs, "Page", "New page (Ctrl+N)", [this] { newItem("page", currentSection()); });
    adder(secs, "PDF", "A new page from a PDF", [this] { emit addPdf(currentSection()); });

    connect(m_bags, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i) {
        m_bag = m_bags->idOf(i);
        // bring back the book last open in this bag
        const QString last = Theme::get().prefs().value("last/bag/" + m_bag).toString();
        m_book = m_lib->isAlive(last) && m_lib->isInside(last, m_bag) ? last : QString();
        fill();
        if (m_book.isEmpty()) return;
        const QString page = Theme::get().prefs().value("last/book/" + m_book).toString();
        if (m_lib->isAlive(page) && m_lib->isInside(page, m_book)) emit openPage(page);
    });
    connect(m_books, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i) {
        const QString id = m_books->idOf(i);
        if (m_lib->item(id).value("type").toString() == "group") {
            const bool open = !isOpen(id);
            m_group = open ? id : QString();
            if (open && m_lib->children(id, {"group", "book"}).isEmpty())
                emit toast("This group is empty — press + Book, or drag a book onto it");
            setOpen(id, open);
            return;
        }
        m_book = id;
        const QString holder = m_lib->item(id).value("parentId").toString();
        m_group = m_lib->item(holder).value("type").toString() == "group" ? holder : QString();
        fill();
        QString page = Theme::get().prefs().value("last/book/" + id).toString();
        if (!m_lib->isAlive(page) || !m_lib->isInside(page, id)) {
            page.clear();
            for (const QJsonObject &s : m_lib->children(id, {"section"})) {
                const auto pages = m_lib->children(s.value("id").toString(), {"page"});
                if (!pages.isEmpty()) { page = pages.first().value("id").toString(); break; }
            }
        }
        if (!page.isEmpty()) emit openPage(page);
    });
    connect(m_sections, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i, int) {
        const QString id = m_sections->idOf(i);
        if (m_lib->item(id).value("type").toString() == "section") {
            setOpen(id, !isOpen(id));
            return;
        }
        emit openPage(id);
    });

    for (Tree *t : {m_bags, m_books, m_sections}) {
        connect(t, &QTreeWidget::customContextMenuRequested, this, [this, t](const QPoint &p) {
            const QString id = t->idOf(t->itemAt(p));
            // beside the books: what can be done with their bag
            if (!id.isEmpty() || t == m_books) menu(id.isEmpty() ? m_bag : id, t->viewport()->mapToGlobal(p));
        });
        connect(t, &Tree::dotsPressed, this, &Panes::menu);
        connect(t->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this] { QTimer::singleShot(0, this, [this] { pictures(); }); });
        connect(t, &Tree::dropped, this, &Panes::drop);
        auto *f2 = new QShortcut(Qt::Key_F2, t);
        f2->setContext(Qt::WidgetShortcut);
        connect(f2, &QShortcut::activated, this, [this, t] { rename(t->idOf(t->currentItem())); });
        auto *del = new QShortcut(Qt::Key_Delete, t);
        del->setContext(Qt::WidgetShortcut);
        connect(del, &QShortcut::activated, this, [this, t] {
            const QString id = t->idOf(t->currentItem());
            if (id.isEmpty()) return;
            m_lib->remove(id);
            emit toast("Moved to the Recycle bin");
        });
    }
    connect(&Theme::get(), &Theme::changed, this, &Panes::refresh);
}

namespace {
int leastWidth(const QString &column) { return column == "sections" ? 240 : 170; }
int ownWidth(const QString &column) {
    const int first = column == "sections" ? 276 : column == "books" ? 262 : 228;
    return std::clamp(Theme::get().prefs().value("columns/width/" + column, first).toInt(), leastWidth(column), 460);
}
} // namespace

void Panes::fit(int room) {
    int sum = 0, least = 0;
    QList<QWidget *> shown;
    for (QWidget *box : {m_bagsBox, m_booksBox, m_sectionsBox}) {
        if (box != m_sectionsBox && m_mode == 1) continue;
        shown << box;
        sum += ownWidth(box->objectName());
        least += leastWidth(box->objectName());
        if (const auto *grip = box->property("grip").value<QWidget *>()) room -= grip->width();
    }
    // what is too much is taken from each by what it can give
    const double over = sum > room && sum > least ? std::min(1.0, double(sum - room) / (sum - least)) : 0;
    for (QWidget *box : std::as_const(shown)) {
        const int own = ownWidth(box->objectName());
        box->setFixedWidth(own - int(std::ceil(over * (own - leastWidth(box->objectName())))));
    }
    m_row->activate();
}

Tree *Panes::column(const QString &name, const QString &title, QLabel **head, QWidget **box) {
    const int least = leastWidth(name);
    const QString key = "columns/width/" + name;
    auto *w = new QWidget(this);
    w->setObjectName(name);
    w->setAttribute(Qt::WA_StyledBackground);
    w->setFixedWidth(ownWidth(name));
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(2);
    auto part = [&](Part::Kind kind, QVBoxLayout *&in) {
        auto *p = new Part(kind, w);
        in = new QVBoxLayout(p);
        in->setContentsMargins(0, 0, 0, 0);
        in->setSpacing(2);
        return p;
    };
    QVBoxLayout *top = nullptr, *inside = nullptr;
    Part *headPart = part(Part::Head, top), *list = part(Part::List, inside);
    // its name: the program's over the bags, the bag's over its books, the book's over its pages
    headPart->setObjectName("head");
    headPart->setFixedHeight(50);
    auto *row = new QHBoxLayout;
    row->setContentsMargins(name == "books" ? 16 : 12, 0, 8, 0);
    row->setSpacing(10);
    if (name != "books") {
        auto *icon = new QLabel;
        row->addWidget(icon);
        if (name == "bags") {
            m_ownIcon = icon;
        } else {
            m_bookIcon = icon;
        }
    }
    *head = new HeadLabel(title, w);
    (*head)->setObjectName("paneHead");
    row->addWidget(*head, 1);
    if (name != "bags") {
        auto *dots = new QToolButton;
        dots->setObjectName("dots");
        dots->setIconSize(QSize(22, 22));
        dots->setFocusPolicy(Qt::NoFocus);
        dots->setToolTip(name == "books" ? "This bag: new group, name, colour" : "This book: name, colour, move");
        connect(dots, &QToolButton::clicked, this, [this, dots, name] {
            const QString id = name == "books" ? m_bag : m_book;
            if (!id.isEmpty()) menu(id, dots->mapToGlobal(QPoint(0, dots->height())));
        });
        row->addWidget(dots);
        m_dots << dots;
    }
    top->addLayout(row);
    l->addWidget(headPart);
    if (name == "sections") l->addWidget(m_banner = new SkinBanner(w));
    auto *t = new Tree(w);
    t->setStyleSheet("QTreeWidget{background:transparent;}");
    inside->addWidget(t, 1);
    l->addWidget(list, 1);
    if (name == "sections") l->addWidget(m_foot = new SkinFoot(SkinFoot::Pages, w));
    if (name == "bags") l->addWidget(m_tree = new SkinFoot(SkinFoot::Bags, w));
    list->setDeep(name == "sections");
    w->installEventFilter(this);
    m_columns << Column{w, headPart, list, l, inside};
    m_row->addWidget(w);
    auto *grip = new Grip(w, key, least);
    m_row->addWidget(grip);
    w->setProperty("grip", QVariant::fromValue<QWidget *>(grip));
    *box = w;
    return t;
}

QColor Panes::colorOf(const QString &id) const {
    // the item's colour, else the one of what holds it, else the accent
    QString cur = id;
    for (int i = 0; i < 16 && !cur.isEmpty(); ++i) {
        const QJsonObject o = m_lib->item(cur);
        const QColor c(o.value("color").toString());
        if (c.isValid()) return c;
        cur = o.value("parentId").toString();
    }
    return Theme::get().accent();
}

QString Panes::currentSection() const {
    QString id = m_current;
    const QString selected = m_sections->idOf(m_sections->currentItem());
    if (!selected.isEmpty()) id = selected;
    const QString s = m_lib->ancestor(id, "section").value("id").toString();
    if (!s.isEmpty() && m_lib->isInside(s, m_book) && m_lib->isAlive(s)) return s;
    const auto secs = m_lib->children(m_book, {"section"});
    return secs.isEmpty() ? QString() : secs.first().value("id").toString();
}

bool Panes::isOpen(const QString &id) const { return !Theme::get().prefs().value("closed/" + id, false).toBool(); }

void Panes::setOpen(const QString &id, bool open) {
    if (open) Theme::get().prefs().remove("closed/" + id);
    else Theme::get().prefs().setValue("closed/" + id, true);
    fill();
}

QString Panes::bookParent() const {
    return !m_group.isEmpty() && m_lib->isAlive(m_group) && m_lib->isInside(m_group, m_bag) ? m_group : m_bag;
}

void Panes::refresh() { fill(); }

void Panes::restyle() {
    const Skin *k = Theme::get().skin();
    const bool boxed = k && k->boxed;
    const int edge = boxed ? int(std::ceil(k->line)) + 1 : 0;
    for (const Column &c : std::as_const(m_columns)) {
        c.rows->setSpacing(boxed ? k->gap() : 0);
        c.rows->setContentsMargins(0, boxed ? k->gap() : 0, 0, boxed ? k->gap() : 0);
        c.head->layout()->setContentsMargins(edge, edge, edge, edge);
        c.inside->setContentsMargins(edge, edge + 6, edge, edge);
        c.adders->setContentsMargins(boxed ? QMargins(4, 2, 4, 6) : QMargins(10, 8, 10, 12));
    }
    const Theme &th = Theme::get();
    QColor rim = th.c(k ? k->headInk.value_or(th.p().ink) : th.p().ink);
    rim.setAlpha(150);
    m_ownIcon->setPixmap(ownPicture(31, isLight(rim) ? rim : QColor()));
    for (QToolButton *b : std::as_const(m_dots)) b->setIcon(th.icon("more", k && k->paper ? th.c(k->chosenEdge) : th.c(k ? k->headInk.value_or(th.p().ink) : th.p().ink)));
    pictures();
    QTimer::singleShot(0, this, [this] { pictures(); }); // the letters, and so the rows, can be others now
    update();
}

void Panes::pictures() {
    const QWidget *w = m_sectionsBox;
    m_banner->restyle(w->width());
    // what the rows leave of the column: counted from its parts, which may not be in their places yet
    auto free = [](const Column &c, const Tree *t, const SkinFoot *under) {
        const QMargins m = c.rows->contentsMargins(), in = c.inside->contentsMargins();
        int left = c.box->height() - m.top() - m.bottom() - in.top() - in.bottom() - t->contentHeight() - 10;
        for (int i = 0; i < c.rows->count(); ++i) {
            const QLayoutItem *part = c.rows->itemAt(i);
            if (part->widget() == c.list || part->widget() == under || part->isEmpty()) continue;
            left -= part->widget() && part->widget()->minimumHeight() == part->widget()->maximumHeight() ? part->widget()->minimumHeight() : part->sizeHint().height();
        }
        return left - c.rows->spacing() * (c.rows->count() - 1);
    };
    m_foot->restyle(w->width(), w->height(), free(m_columns[2], m_sections, m_foot));
    m_tree->restyle(m_bagsBox->width(), m_bagsBox->height(), free(m_columns[0], m_bags, m_tree));
}

bool Panes::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::Resize && Theme::get().skin()) {
        // once the column has laid itself out
        pictures();
        QTimer::singleShot(0, this, [this] { pictures(); });
    }
    return QWidget::eventFilter(o, e);
}

void Panes::setFloating(bool on) { m_back->setSide(on ? 1 : 0); }

void Panes::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    m_back->setGeometry(rect());
    m_back->lower();
}

void Panes::fill() {
    if (m_filling) return;
    m_filling = true;
    const auto bags = m_lib->children({});
    if (!m_lib->isAlive(m_bag)) m_bag = bags.isEmpty() ? QString() : bags.first().value("id").toString();
    if (!m_book.isEmpty() && (!m_lib->isAlive(m_book) || !m_lib->isInside(m_book, m_bag))) m_book.clear();

    const Theme &th = Theme::get();
    auto row = [&](Tree *t, QTreeWidgetItem *parent, const QJsonObject &o) {
        const QString id = o.value("id").toString(), title = o.value("title").toString();
        auto *i = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(t);
        i->setText(0, title.isEmpty() ? "Untitled " + o.value("type").toString() : title);
        i->setToolTip(0, i->text(0));
        i->setData(0, Qt::UserRole, id);
        i->setData(0, Tree::kKind, o.value("type").toString());
        i->setData(0, Tree::kTint, colorOf(id));
        return i;
    };

    m_bags->clear();
    for (const QJsonObject &b : bags) {
        auto *i = row(m_bags, nullptr, b);
        if (i->data(0, Qt::UserRole).toString() == m_bag) m_bags->setCurrentItem(i);
    }

    m_books->clear();
    std::function<void(QTreeWidgetItem *, const QString &, int)> books = [&](QTreeWidgetItem *parent, const QString &id, int depth) {
        if (depth > 12) return;
        for (const QJsonObject &o : m_lib->children(id, {"group", "book"})) {
            const bool group = o.value("type").toString() == "group";
            auto *i = row(m_books, parent, o);
            i->setData(0, Tree::kDepth, depth);
            if (group) {
                const bool open = isOpen(o.value("id").toString());
                i->setData(0, Tree::kOpen, open);
                books(i, o.value("id").toString(), depth + 1);
                i->setExpanded(open);
            } else if (o.value("id").toString() == m_book) {
                m_books->setCurrentItem(i);
            }
        }
    };
    if (!m_bag.isEmpty()) books(nullptr, m_bag, 0);
    // the last row in sight of an open group carries the end of its card
    std::function<void(QTreeWidgetItem *)> ends = [&](QTreeWidgetItem *i) {
        if (!i->childCount() || !i->isExpanded()) return;
        QTreeWidgetItem *last = i;
        while (last->childCount() && last->isExpanded()) last = last->child(last->childCount() - 1);
        last->setData(0, Tree::kCloses, last->data(0, Tree::kCloses).toInt() + 1);
        for (int n = 0; n < i->childCount(); ++n) ends(i->child(n));
    };
    for (int n = 0; n < m_books->topLevelItemCount(); ++n) ends(m_books->topLevelItem(n));

    m_sections->clear();
    if (!m_book.isEmpty())
        for (const QJsonObject &s : m_lib->children(m_book, {"section"})) {
            const QString sid = s.value("id").toString();
            auto *si = row(m_sections, nullptr, s);
            si->setData(0, Tree::kOpen, isOpen(sid));
            const auto pages = m_lib->children(sid, {"page"});
            si->setData(0, Tree::kNote, QString::number(pages.size()));
            for (const QJsonObject &p : pages) {
                auto *pi = row(m_sections, si, p);
                const QColor own(p.value("color").toString());
                const bool pdf = p.value("kind").toString() == "pdf";
                pi->setData(0, Tree::kTint, own.isValid() ? own : pdf ? colorOf(sid) : QColor());
                pi->setData(0, Tree::kPdf, pdf);
                const double when = p.value("updatedAt").toDouble();
                if (when > 0) pi->setData(0, Tree::kNote, QLocale(QLocale::English).toString(QDateTime::fromMSecsSinceEpoch(qint64(when)).date(), "d MMM yyyy"));
                if (p.value("id").toString() == m_current) m_sections->setCurrentItem(pi);
            }
            si->setExpanded(isOpen(sid));
            if (sid == m_current) m_sections->setCurrentItem(si);
        }
    if (m_book.isEmpty()) m_bookIcon->clear();
    else {
        // on a head of nearly its own colour (Shuttle: white on white) it takes that of the name
        QColor tint = colorOf(m_book);
        const Skin *k = th.skin();
        if (k && k->head && k->headInk) {
            const QColor head = QColor::fromRgb(*k->head);
            if (std::abs(tint.red() - head.red()) + std::abs(tint.green() - head.green()) + std::abs(tint.blue() - head.blue()) < 110) tint = QColor::fromRgb(*k->headInk);
        }
        m_bookIcon->setPixmap(th.tinted("IconBook", tint, 27));
    }
    m_bookIcon->setVisible(!m_book.isEmpty());
    for (int n = 0; n < m_dots.size(); ++n) m_dots[n]->setVisible(!(n ? m_book : m_bag).isEmpty());
    m_booksHead->setText(m_bag.isEmpty() ? "Books" : m_lib->item(m_bag).value("title").toString());
    m_banner->setTitle(m_book.isEmpty() ? QString() : m_lib->item(m_book).value("title").toString());
    m_sectionsHead->setText(m_book.isEmpty() ? "Sections" : m_lib->item(m_book).value("title").toString());
    m_filling = false;
    if (Theme::get().skin()) pictures();
}

void Panes::reveal(const QString &id) {
    const QString bag = m_lib->ancestor(id, "bag").value("id").toString();
    const QString book = m_lib->ancestor(id, "book").value("id").toString();
    if (!bag.isEmpty()) m_bag = bag;
    m_book = book;
    m_current = id;
    QSettings &p = Theme::get().prefs();
    if (!book.isEmpty()) {
        p.setValue("last/book/" + book, id);
        p.setValue("last/bag/" + bag, book);
        p.setValue("last/page", id);
    }
    fill();
}

void Panes::setMode(int mode) {
    m_mode = mode % 3;
    for (QWidget *box : {m_bagsBox, m_booksBox}) {
        box->setVisible(m_mode == 0);
        box->property("grip").value<QWidget *>()->setVisible(m_mode == 0);
    }
    setVisible(m_mode != 2);
    m_row->activate();
    updateGeometry();
}

void Panes::addSectionAndPage(const QString &bookId) {
    const QString section = m_lib->addItem("section", bookId, "Section 1");
    if (!section.isEmpty()) newItem("page", section);
}

void Panes::newItem(const QString &type, const QString &parentId) {
    // a page asked for in an empty book brings its section with it
    if (type == "page" && parentId.isEmpty() && !m_book.isEmpty()) { addSectionAndPage(m_book); return; }
    const QString parentType = m_lib->item(parentId).value("type").toString();
    if (!Library::canParent(parentType, type) || (type != "bag" && parentId.isEmpty())) {
        const QString need = type == "page" ? "a section" : type == "section" ? "a book" : "a bag";
        emit toast("Make " + need + " first");
        return;
    }
    QString title;
    if (type != "page") {
        bool ok = false;
        const QString inside = parentType == "group" ? "Name (inside “" + m_lib->item(parentId).value("title").toString() + "”)" : "Name";
        title = QInputDialog::getText(this, "New " + type, inside, QLineEdit::Normal, {}, &ok).trimmed();
        if (!ok) return;
    }
    const QString id = m_lib->addItem(type, parentId, title);
    if (id.isEmpty()) return;
    if (parentType == "group" || parentType == "section") setOpen(parentId, true);
    if (type == "group") m_group = id;
    if (type == "bag") { m_bag = id; m_book.clear(); }
    if (type == "book") {
        // a new book is ready to write in
        m_book = id;
        addSectionAndPage(id);
    }
    if (type == "page") {
        m_lib->saveLocal(Kind::Doc, {{"id", id}, {"paper", Theme::get().newPagePaper()}, {"strokes", QJsonArray()},
                                     {"blocks", QJsonArray()}, {"images", QJsonArray()}, {"pdfs", QJsonArray()}});
        emit openPage(id);
    }
    fill();
}

void Panes::rename(const QString &id) {
    if (id.isEmpty()) return;
    bool ok = false;
    const QString t = QInputDialog::getText(this, "Rename", "Name", QLineEdit::Normal, m_lib->item(id).value("title").toString(), &ok);
    if (ok) m_lib->setField(id, "title", t.trimmed().left(200));
}

void Panes::menu(const QString &id, const QPoint &at) {
    const QJsonObject o = m_lib->item(id);
    const QString type = o.value("type").toString();
    QMenu m(this);
    auto add = [&](const QString &childType, const QString &label) {
        m.addAction(label, this, [this, childType, id] { newItem(childType, id); });
    };
    if (type == "bag" || type == "group") { add("book", "New book"); add("group", "New book group"); }
    if (type == "book") add("section", "New section");
    if (type == "section") {
        m.addAction("Section summary", this, [this, id] { emit openPage(id); });
        add("page", "New page");
        m.addAction("New PDF page…", this, [this, id] { emit addPdf(id); });
        m.addAction("Pages from OneNote…", this, [this, id] { emit addOneNote(id); });
    }
    if (type == "page") {
        m.addAction("Open on the right", this, [this, id] { emit openAside(id); });
        m.addAction("Copy link", this, [this, id] {
            toClipboard("nlink:" + id);
            emit toast("Page link copied — paste it anywhere with Ctrl+V");
        });
    }
    if (type == "page" || type == "section") m.addAction("Older versions…", this, [this, id] { emit showVersions(id); });
    m.addSeparator();
    m.addAction("Rename\tF2", this, [this, id] { rename(id); });
    QMenu *colors = m.addMenu("Colour");
    pick::swatches(*colors, pick::named({"#e5534b|Red", "#f08c3a|Orange", "#e8c547|Yellow", "#3fbf7f|Green", "#2fb5b5|Teal",
                                         "#4f8ff7|Blue", "#986ee2|Purple", "#e46fb4|Pink"}),
                   o.value("color").toString(), 4, [this, id, &m](const QString &hex) { m.close(); m_lib->setField(id, "color", hex); });
    colors->addAction(Theme::dot({}), "No colour", this, [this, id] { m_lib->setField(id, "color", QJsonValue()); });
    m.addAction("Move up", this, [this, id] { m_lib->shift(id, -1); });
    m.addAction("Move down", this, [this, id] { m_lib->shift(id, 1); });
    if (type != "bag") m.addAction("Move to…", this, [this, id] { moveDialog(id); });
    m.addSeparator();
    m.addAction("Delete", this, [this, id] {
        m_lib->remove(id);
        emit toast("Moved to the Recycle bin");
    });
    m.exec(at);
}

void Panes::moveDialog(const QString &id) {
    const QString type = m_lib->item(id).value("type").toString();
    QDialog d(this);
    d.setWindowTitle("Move to…");
    d.resize(380, 420);
    auto *l = new QVBoxLayout(&d);
    auto *list = new QListWidget(&d);
    l->addWidget(list);
    for (const QString &other : m_lib->ids(Kind::Item)) {
        if (!m_lib->isAlive(other) || m_lib->isInside(other, id)) continue;
        if (!Library::canParent(m_lib->item(other).value("type").toString(), type)) continue;
        auto *it = new QListWidgetItem(m_lib->path(other).join("  ›  "), list);
        it->setData(Qt::UserRole, other);
    }
    list->sortItems();
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    l->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(list, &QListWidget::itemDoubleClicked, &d, &QDialog::accept);
    if (d.exec() == QDialog::Accepted && list->currentItem())
        m_lib->move(id, list->currentItem()->data(Qt::UserRole).toString());
}

void Panes::drop(const QString &id, const QString &target, int where) {
    if (id == target) return;
    const QString type = m_lib->item(id).value("type").toString();
    const QJsonObject t = m_lib->item(target);
    if (t.isEmpty()) return;
    // onto a container: inside it (most of a group's row counts, so a book lands in it easily)
    const bool intoGroup = t.value("type").toString() == "group" && type == "book";
    if ((where == 0 || intoGroup) && Library::canParent(t.value("type").toString(), type)) {
        m_lib->move(id, target);
        if (t.value("type").toString() == "group") setOpen(target, true);
        return;
    }
    const QString parent = t.value("parentId").toString();
    if (!Library::canParent(m_lib->item(parent).value("type").toString(), type)) {
        if (Library::canParent(t.value("type").toString(), type)) m_lib->move(id, target);
        return;
    }
    int index = 0;
    for (const QJsonObject &s : m_lib->children(parent)) {
        const QString sid = s.value("id").toString();
        if (sid == id) continue;
        if (sid == target) break;
        ++index;
    }
    m_lib->move(id, parent, index + (where > 0 ? 1 : 0));
}

} // namespace sn
