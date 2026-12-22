#include "panes.h"
#include "theme.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QShortcut>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace sn {

Tree::Tree(QWidget *parent) : QTreeWidget(parent) {
    setHeaderHidden(true);
    setIndentation(14);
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

Panes::Panes(Library *lib, QWidget *parent) : QWidget(parent), m_lib(lib) {
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    m_split = new QSplitter(Qt::Horizontal, this);
    m_split->setHandleWidth(1);
    m_split->setChildrenCollapsible(false);
    l->addWidget(m_split);

    m_bags = column("bags", "BAGS", &m_bagsHead, &m_bagsBox);
    m_books = column("books", "BOOKS", &m_booksHead, &m_booksBox);
    m_sections = column("sections", "SECTIONS", &m_sectionsHead, &m_sectionsBox);

    auto adder = [this](QWidget *box, const QString &text, std::function<void()> fn) {
        auto *b = new QToolButton(box);
        b->setText(text);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QToolButton::clicked, this, fn);
        return b;
    };
    static_cast<QVBoxLayout *>(m_bagsBox->layout())->addWidget(adder(m_bagsBox, "+ Bag", [this] { newItem("bag", {}); }));
    auto *row = new QHBoxLayout;
    row->setContentsMargins(4, 0, 4, 4);
    row->addWidget(adder(m_booksBox, "+ Book", [this] { newItem("book", m_bag); }));
    row->addWidget(adder(m_booksBox, "+ Group", [this] { newItem("group", m_bag); }));
    row->addStretch();
    static_cast<QVBoxLayout *>(m_booksBox->layout())->addLayout(row);
    auto *row2 = new QHBoxLayout;
    row2->setContentsMargins(4, 0, 4, 4);
    row2->addWidget(adder(m_sectionsBox, "+ Section", [this] { newItem("section", m_book); }));
    row2->addWidget(adder(m_sectionsBox, "+ Page", [this] { newItem("page", currentSection()); }));
    row2->addWidget(adder(m_sectionsBox, "+ PDF", [this] { emit addPdf(currentSection()); }));
    row2->addStretch();
    static_cast<QVBoxLayout *>(m_sectionsBox->layout())->addLayout(row2);

    m_split->setSizes({150, 190, 250});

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
            m_lib->setField(id, "collapsed", !m_lib->item(id).value("collapsed").toBool());
            return;
        }
        m_book = id;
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
        const bool section = m_lib->item(id).value("type").toString() == "section";
        // the arrow area folds the section, the name opens its summary
        const int x = m_sections->viewport()->mapFromGlobal(QCursor::pos()).x();
        if (section && x < 30) {
            m_lib->setField(id, "collapsed", !m_lib->item(id).value("collapsed").toBool());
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
    auto *w = new QWidget(this);
    w->setObjectName(name);
    w->setAttribute(Qt::WA_StyledBackground);
    w->setMinimumWidth(name == "sections" ? 230 : 130);
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(0, 0, 1, 0);
    l->setSpacing(2);
    if (name == "bags") {
        auto *cover = new QLabel(w);
        cover->setAlignment(Qt::AlignCenter);
        QPixmap px = QPixmap(":/icons/Cover.png").scaled(150, 150, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        px.setDevicePixelRatio(1.6);
        cover->setPixmap(px);
        cover->setContentsMargins(0, 8, 0, 0);
        l->addWidget(cover);
    }
    *head = new QLabel(title, w);
    (*head)->setObjectName("paneHead");
    l->addWidget(*head);
    auto *t = new Tree(w);
    t->setStyleSheet("QTreeWidget{background:transparent;}");
    l->addWidget(t, 1);
    m_split->addWidget(w);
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

void Panes::refresh() { fill(); }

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
                QFont f = i->font(0);
                f.setBold(true);
                i->setFont(0, f);
                books(i, o.value("id").toString(), depth + 1);
                i->setExpanded(!o.value("collapsed").toBool());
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
            QFont f = si->font(0);
            f.setBold(true);
            si->setFont(0, f);
            for (const QJsonObject &p : m_lib->children(sid, {"page"})) {
                auto *pi = row(m_sections, si, p, {});
                if (p.value("kind").toString() == "pdf") pi->setIcon(0, th.icon("pdf", colorOf(sid)));
                if (p.value("id").toString() == m_current) m_sections->setCurrentItem(pi);
            }
            si->setExpanded(!s.value("collapsed").toBool());
            if (sid == m_current) m_sections->setCurrentItem(si);
        }
    m_booksHead->setText(m_bag.isEmpty() ? "BOOKS" : m_lib->item(m_bag).value("title").toString().toUpper());
    m_sectionsHead->setText(m_book.isEmpty() ? "SECTIONS" : m_lib->item(m_book).value("title").toString().toUpper());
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
    m_bagsBox->setVisible(m_mode == 0);
    m_booksBox->setVisible(m_mode == 0);
    setVisible(m_mode != 2);
    setMaximumWidth(m_mode == 1 ? 280 : QWIDGETSIZE_MAX);
}

void Panes::newItem(const QString &type, const QString &parentId) {
    const QString parentType = m_lib->item(parentId).value("type").toString();
    if (!Library::canParent(parentType, type) || (type != "bag" && parentId.isEmpty())) {
        const QString need = type == "page" ? "a section" : type == "section" ? "a book" : "a bag";
        emit toast("Make " + need + " first");
        return;
    }
    QString title;
    if (type != "page") {
        bool ok = false;
        title = QInputDialog::getText(this, "New " + type, "Name", QLineEdit::Normal, {}, &ok).trimmed();
        if (!ok) return;
    }
    const QString id = m_lib->addItem(type, parentId, title);
    if (id.isEmpty()) return;
    if (type == "bag") { m_bag = id; m_book.clear(); }
    if (type == "book") m_book = id;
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
        add("page", "New page");
        m.addAction("New PDF page…", this, [this, id] { emit addPdf(id); });
    }
    if (type == "page") m.addAction("Open on the right", this, [this, id] { emit openAside(id); });
    m.addSeparator();
    m.addAction("Rename\tF2", this, [this, id] { rename(id); });
    QMenu *colors = m.addMenu("Colour");
    const QList<QPair<QString, QString>> list{{"No colour", ""}, {"Red", "#e5534b"}, {"Orange", "#f08c3a"}, {"Yellow", "#e8c547"},
                                              {"Green", "#3fbf7f"}, {"Teal", "#2fb5b5"}, {"Blue", "#4f8ff7"},
                                              {"Purple", "#986ee2"}, {"Pink", "#e46fb4"}};
    for (const auto &c : list)
        colors->addAction(Theme::dot(QColor(c.second)), c.first, this, [this, id, hex = c.second] {
            m_lib->setField(id, "color", hex.isEmpty() ? QJsonValue() : QJsonValue(hex));
        });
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
    // onto a container: inside it
    if (where == 0 && Library::canParent(t.value("type").toString(), type)) {
        m_lib->move(id, target);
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
