// The three OneNote-like columns: bags · groups and books · sections and pages.
#pragma once
#include "core/library.h"
#include <QSet>
#include <QTreeWidget>
#include <QWidget>

class QLabel;
class QHBoxLayout;

namespace sn {

class Tree : public QTreeWidget {
    Q_OBJECT
public:
    explicit Tree(QWidget *parent = nullptr);
    QString idOf(const QTreeWidgetItem *i) const { return i ? i->data(0, Qt::UserRole).toString() : QString(); }
    static constexpr int kOpen = Qt::UserRole + 1; // set on rows that open and close

signals:
    /// Something was dragged and dropped onto another row.
    void dropped(const QString &id, const QString &target, int where); // where: -1 above, 0 on, 1 below

protected:
    void dropEvent(QDropEvent *e) override;
    void drawRow(QPainter *g, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

class Panes : public QWidget {
    Q_OBJECT
public:
    Panes(Library *lib, QWidget *parent = nullptr);

    void refresh();
    /// Show the bag, book and page this item lives in.
    void reveal(const QString &id);
    QString bag() const { return m_bag; }
    QString book() const { return m_book; }
    QString current() const { return m_current; }
    QString currentSection() const;
    void setMode(int mode); // 0 all three, 1 sections and pages only, 2 hidden
    int mode() const { return m_mode; }

    void newItem(const QString &type, const QString &parentId);
    void rename(const QString &id);
    void menu(const QString &id, const QPoint &globalPos);

signals:
    void openPage(const QString &id);
    void openAside(const QString &id);
    void addPdf(const QString &sectionId);
    void addOneNote(const QString &sectionId);
    void toast(const QString &text);

private:
    void fill();
    // open or closed is how this device looks at the tree: kept here, never in the synced record
    bool isOpen(const QString &id) const;
    void setOpen(const QString &id, bool open);
    /// Where "+ Book" puts the book: the group being worked in, else the bag.
    QString bookParent() const;
    QString m_group;
    void addSectionAndPage(const QString &bookId);
    Tree *column(const QString &name, const QString &title, QLabel **head, QWidget **box);
    QColor colorOf(const QString &id) const;
    void moveDialog(const QString &id);
    void drop(const QString &id, const QString &target, int where);

    Library *m_lib;
    QHBoxLayout *m_row;
    Tree *m_bags, *m_books, *m_sections;
    QWidget *m_bagsBox, *m_booksBox, *m_sectionsBox;
    QLabel *m_bagsHead, *m_booksHead, *m_sectionsHead;
    QString m_bag, m_book, m_current;
    int m_mode = 0;
    bool m_filling = false;
};

} // namespace sn
