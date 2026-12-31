#include "panes.h"
#include "pickers.h"
#include "skin.h"
#include "theme.h"
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QShortcut>
#include <QMouseEvent>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace sn {

Tree::Tree(QWidget *parent) : QTreeWidget(parent) {
    setHeaderHidden(true);
    setIndentation(22); // what is inside a group or section stands clearly inside
    setRootIsDecorated(false);
    setDragDropMode(QAbstractItemView::InternalMove);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setIconSize(QSize(22, 22));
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
    void mousePressEvent(QMouseEvent *e) override {
        m_from = e->globalPosition().x();
        m_width = m_column->width();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!(e->buttons() & Qt::LeftButton)) return;
        const int w = std::clamp(m_width + int(e->globalPosition().x() - m_from), m_least, 460);
        m_column->setFixedWidth(w);
        Theme::get().prefs().setValue(m_key, w);
    }

private:
    QWidget *m_column;
    QString m_key;
    int m_least, m_width = 0;
    double m_from = 0;
};

// In a look with pictures the chosen row has a glowing edge. The glow stays inside the row: a row is
// drawn anew by itself.
static void chosenRow(QPainter *g, const QRect &row, int left) {
    const Theme &th = Theme::get();
    const QRectF r = QRectF(row).adjusted(5, 4, -5, -4);
    g->save();
    g->setRenderHint(QPainter::Antialiasing);
    for (int glow = 4; glow > 0; --glow) {
        QColor c = th.accent();
        c.setAlphaF(0.55f * float(5 - glow) / 11);
        g->setPen(QPen(c, 2));
        g->drawRoundedRect(r.adjusted(-glow, -glow, glow, glow), 8 + glow, 8 + glow);
    }
    g->setPen(QPen(th.accent(), 1.6));
    g->setBrush(th.c(th.p().selb));
    g->drawRoundedRect(r, 8, 8);
    g->setPen(Qt::NoPen);
    g->setBrush(th.accent());
    g->drawRoundedRect(QRectF(std::max(left, row.left() + 9) + 2, r.center().y() - 9, 3.5, 18), 1.7, 1.7);
    g->restore();
}

// Groups and sections show whether they are open: a small mark at the end of the row, drawn, not typed.
void Tree::drawRow(QPainter *g, const QStyleOptionViewItem &option, const QModelIndex &index) const {
    if (Theme::get().skin() && selectionModel()->isSelected(index)) chosenRow(g, option.rect, visualRect(index).left());
    QTreeWidget::drawRow(g, option, index);
    const QVariant open = index.data(kOpen);
    if (!open.isValid()) return;
    const double x = option.rect.right() - 14, y = option.rect.center().y() + 0.5;
    g->save();
    g->setRenderHint(QPainter::Antialiasing);
    g->setPen(QPen(QColor::fromRgb(Theme::get().p().mute), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    g->drawPolyline(open.toBool() ? QPolygonF{{x - 4, y - 2}, {x, y + 2}, {x + 4, y - 2}} : QPolygonF{{x - 2, y - 4}, {x + 2, y}, {x - 2, y + 4}});
    g->restore();
}

Panes::Panes(Library *lib, QWidget *parent) : QWidget(parent), m_lib(lib) {
    m_row = new QHBoxLayout(this);
    m_row->setContentsMargins(0, 0, 0, 0);
    m_row->setSpacing(0);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    m_back = new Part(Part::Side, this);
    m_bags = column("bags", "Bags", &m_bagsHead, &m_bagsBox);
    m_books = column("books", "Books", &m_booksHead, &m_booksBox);
    m_sections = column("sections", "Sections", &m_sectionsHead, &m_sectionsBox);

    // the buttons that add things sit under each column's name, where the eye starts
    auto adders = [this](int column) {
        auto *row = new QHBoxLayout;
        row->setContentsMargins(8, 0, 8, 6);
        row->setSpacing(6);
        m_columns[column].inside->insertLayout(0, row);
        m_columns[column].adders = row;
        return row;
    };
    auto adder = [this](QHBoxLayout *row, const QString &text, const QString &tip, std::function<void()> fn, int stretch = 1) {
        auto *b = new QToolButton;
        b->setObjectName("adder");
        b->setText(text);
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(b, &QToolButton::clicked, this, fn);
        row->addWidget(b, stretch);
        return b;
    };
    adder(adders(0), "+  Add bag", "New bag", [this] { newItem("bag", {}); });
    auto *books = adders(1);
    adder(books, "+  Book", "New book (inside the group you are in), with its first section and page", [this] { newItem("book", bookParent()); });
    adder(books, "+  Group", "New group of books", [this] { newItem("group", m_bag); });
    auto *secs = adders(2);
    adder(secs, "+  Page", "New page (Ctrl+N)", [this] { newItem("page", currentSection()); }, 3)->setProperty("main", true);
    adder(secs, "+  Section", "New section (Ctrl+Shift+N)", [this] { newItem("section", m_book); }, 3);
    adder(secs, "PDF", "A new page from a PDF", [this] { emit addPdf(currentSection()); }, 1);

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
            if (!id.isEmpty()) menu(id, t->viewport()->mapToGlobal(p));
        });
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

Tree *Panes::column(const QString &name, const QString &title, QLabel **head, QWidget **box) {
    const int least = name == "sections" ? 220 : 140;
    const QString key = "panes/width/" + name;
    auto *w = new QWidget(this);
    w->setObjectName(name);
    w->setAttribute(Qt::WA_StyledBackground);
    w->setFixedWidth(std::clamp(Theme::get().prefs().value(key, name == "sections" ? 260 : name == "books" ? 200 : 170).toInt(), least, 460));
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
    *head = new QLabel(title, w);
    (*head)->setObjectName("paneHead");
    top->addWidget(*head);
    l->addWidget(headPart);
    if (name == "sections") l->addWidget(m_banner = new SkinBanner(w));
    auto *t = new Tree(w);
    t->setStyleSheet("QTreeWidget{background:transparent;}");
    inside->addWidget(t, 1);
    l->addWidget(list, 1);
    if (name == "sections") l->addWidget(m_foot = new SkinFoot(w));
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
        c.rows->setSpacing(boxed ? k->gap() : 2);
        c.rows->setContentsMargins(0, boxed ? k->gap() : 0, 0, boxed ? k->gap() : 0);
        c.head->layout()->setContentsMargins(edge, edge, edge, edge);
        c.inside->setContentsMargins(edge, edge + (boxed ? 6 : 0), edge, edge);
        // side by side the buttons are as wide as each other
        for (int i = 0; c.adders && i < c.adders->count(); ++i)
            c.adders->setStretch(i, !k && c.adders->count() == 3 && i < 2 ? 3 : 1);
    }
    pictures();
    update();
}

void Panes::pictures() {
    const QWidget *w = m_sectionsBox;
    m_banner->restyle(w->width());
    m_foot->restyle(w->width(), w->height());
}

bool Panes::eventFilter(QObject *o, QEvent *e) {
    if (o == m_sectionsBox && e->type() == QEvent::Resize && Theme::get().skin()) pictures();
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
    auto row = [&](Tree *t, QTreeWidgetItem *parent, const QJsonObject &o, const QString &icon) {
        const QString id = o.value("id").toString(), title = o.value("title").toString();
        auto *i = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(t);
        i->setText(0, title.isEmpty() ? "Untitled " + o.value("type").toString() : title);
        i->setToolTip(0, i->text(0));
        i->setData(0, Qt::UserRole, id);
        if (!icon.isEmpty()) i->setIcon(0, QIcon(th.tinted(icon, colorOf(id), 22)));
        return i;
    };

    m_bags->clear();
    for (const QJsonObject &b : bags) {
        auto *i = row(m_bags, nullptr, b, "IconBag");
        if (i->data(0, Qt::UserRole).toString() == m_bag) m_bags->setCurrentItem(i);
    }

    m_books->clear();
    std::function<void(QTreeWidgetItem *, const QString &, int)> books = [&](QTreeWidgetItem *parent, const QString &id, int depth) {
        if (depth > 12) return;
        for (const QJsonObject &o : m_lib->children(id, {"group", "book"})) {
            const bool group = o.value("type").toString() == "group";
            auto *i = row(m_books, parent, o, group ? "IconGroup" : "IconBook");
            if (group) {
                const bool open = isOpen(o.value("id").toString());
                i->setData(0, Tree::kOpen, open);
                QFont f = i->font(0);
                f.setBold(true);
                i->setFont(0, f);
                books(i, o.value("id").toString(), depth + 1);
                i->setExpanded(open);
            } else if (o.value("id").toString() == m_book) {
                m_books->setCurrentItem(i);
            }
        }
    };
    if (!m_bag.isEmpty()) books(nullptr, m_bag, 0);

    m_sections->clear();
    if (!m_book.isEmpty())
        for (const QJsonObject &s : m_lib->children(m_book, {"section"})) {
            const QString sid = s.value("id").toString();
            auto *si = row(m_sections, nullptr, s, "IconSection");
            si->setData(0, Tree::kOpen, isOpen(sid));
            QFont f = si->font(0);
            f.setBold(true);
            si->setFont(0, f);
            for (const QJsonObject &p : m_lib->children(sid, {"page"})) {
                auto *pi = row(m_sections, si, p, {});
                const QColor own(p.value("color").toString());
                if (p.value("kind").toString() == "pdf") pi->setIcon(0, th.icon("pdf", own.isValid() ? own : colorOf(sid)));
                else if (own.isValid()) pi->setIcon(0, Theme::dot(own, 9));
                if (p.value("id").toString() == m_current) m_sections->setCurrentItem(pi);
            }
            si->setExpanded(isOpen(sid));
            if (sid == m_current) m_sections->setCurrentItem(si);
        }
    m_booksHead->setText(m_bag.isEmpty() ? "Books" : m_lib->item(m_bag).value("title").toString());
    m_banner->setTitle(m_book.isEmpty() ? QString() : m_lib->item(m_book).value("title").toString());
    m_sectionsHead->setText(m_book.isEmpty() ? "Sections" : m_lib->item(m_book).value("title").toString());
    m_filling = false;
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
            QApplication::clipboard()->setText("nlink:" + id);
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
