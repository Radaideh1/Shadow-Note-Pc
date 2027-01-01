// The three OneNote-like columns: bags · groups and books · sections and pages.
#pragma once
#include "core/library.h"
#include <QSet>
#include <QTreeWidget>
#include <QWidget>

class QLabel;
class QHBoxLayout;
class QToolButton;
class QVBoxLayout;

namespace sn {

class Part;
class SkinBanner;
class SkinFoot;

class Tree : public QTreeWidget {
    Q_OBJECT
public:
    explicit Tree(QWidget *parent = nullptr);
    QString idOf(const QTreeWidgetItem *i) const { return i ? i->data(0, Qt::UserRole).toString() : QString(); }
    static constexpr int kOpen = Qt::UserRole + 1; // set on rows that open and close
    enum More { kKind = Qt::UserRole + 2, kTint, kNote, kDepth, kCloses, kPdf }; // what the row is, its colour, the small words
                                                                           // (a date, a count), how many groups it is in,
                                                                           // and how many of their frames end under it
    /// How high the rows are together.
    int contentHeight() const;
    /// Where the dots of a section's row are.
    QRect dotsRect(const QTreeWidgetItem *i) const;

signals:
    /// Something was dragged and dropped onto another row.
    void dropped(const QString &id, const QString &target, int where); // where: -1 above, 0 on, 1 below
    /// The dots at the end of a row were pressed.
    void dotsPressed(const QString &id, const QPoint &globalPos);

protected:
    void dropEvent(QDropEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
};

class Panes : public QWidget {
    Q_OBJECT
public:
    Panes(Library *lib, QWidget *parent = nullptr);

    void refresh();
    /// After the look has changed: frames, pictures and the room between the parts.
    void restyle();
    /// They lie over the page (a narrow window) instead of beside it.
    void setFloating(bool on);
    /// Show the bag, book and page this item lives in.
    void reveal(const QString &id);
    QString bag() const { return m_bag; }
    QString book() const { return m_book; }
    QString current() const { return m_current; }
    QString currentSection() const;
    void setMode(int mode); // 0 all three, 1 sections and pages only, 2 hidden
    int mode() const { return m_mode; }
    /// Narrows the columns to this much room; with enough of it they have the widths they were given.
    void fit(int room);

    void newItem(const QString &type, const QString &parentId);
    void rename(const QString &id);
    void menu(const QString &id, const QPoint &globalPos);

signals:
    void widthChanged(); // a column was drawn wider or narrower
    void openPage(const QString &id);
    void openAside(const QString &id);
    void addPdf(const QString &sectionId);
    void addOneNote(const QString &sectionId);
    void showVersions(const QString &id);
    void toast(const QString &text);

protected:
    void resizeEvent(QResizeEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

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
    struct Column { QWidget *box; Part *head, *list; QVBoxLayout *rows, *inside; QHBoxLayout *adders = nullptr; };
    QList<QToolButton *> m_dots;
    QList<Column> m_columns;
    SkinBanner *m_banner = nullptr;
    SkinFoot *m_foot = nullptr, *m_tree = nullptr; // the scene under the pages, the drawing under the bags
    Part *m_back = nullptr; // under the columns while they lie over the page
    void pictures();
    Tree *m_bags, *m_books, *m_sections;
    QWidget *m_bagsBox, *m_booksBox, *m_sectionsBox;
    QLabel *m_bagsHead, *m_booksHead, *m_sectionsHead, *m_bookIcon = nullptr, *m_ownIcon = nullptr;
    QString m_bag, m_book, m_current;
    int m_mode = 0;
    bool m_filling = false;
};

} // namespace sn
