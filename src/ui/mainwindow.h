#pragma once
#include "canvas/pageview.h"
#include "sync/syncserver.h"
#include <QMainWindow>
#include <QSystemTrayIcon>

class QComboBox;
class QLabel;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QToolButton;
class QHBoxLayout;

namespace sn {

class Panes;
class Part;
class PageFrame;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(Library *lib, SyncServer *server);
    ~MainWindow() override;
    void showFromTray();
    void toggleFullScreen();
    /// Everything not yet on disk, now: closing, quitting, the computer shutting down.
    void saveAll();
    /// Everything is on disk, or you chose to quit without it.
    bool readyToQuit();
    /// Open a PDF handed to the program (drag and drop, "Open with").
    void importPdf(const QString &path, const QString &sectionId = {});
    /// Pages from OneNote (.one): one goes into the section, several get a section of their own.
    void importOneNote(const QString &path, const QString &sectionId = {});
    /// A file given to the program: a PDF or OneNote pages.
    void openFile(const QString &path);

protected:
    void closeEvent(QCloseEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    void changeEvent(QEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override; // dragging pens along the toolbar

private:
    void buildTopBar();
    void buildRibbon();
    void buildShortcuts();
    void buildTray();
    void rebuildPenButtons();
    void restyle();
    void syncButtons();
    PageView *makeView();
    PageView *view() const { return m_active ? m_active : m_main; }
    void openPage(const QString &id, const QString &block = {});
    void openAside(const QString &id);
    void closeAside();
    void addPdfPage(const QString &sectionId);
    void addOneNote(const QString &sectionId);
    void print();
    void toast(const QString &text);
    void setTool(Tool t, int pen = -1);
    void penEditor(int index);
    void updateCloud();
    void quit();
    void trimMemory();
    /// Beside the page when there is room, over it when there is not.
    void layoutPanes();

    Library *m_lib;
    SyncServer *m_server;
    ToolState m_tools;
    Panes *m_panes = nullptr;
    Part *m_body = nullptr;
    PageFrame *m_mainFrame = nullptr, *m_sideFrame = nullptr;
    Part *m_nameChip = nullptr, *m_toolsChip = nullptr;
    /// Room and frames for the look in use.
    void dress();
    void colourBars();
    void toggleSmallWindow();
    QSplitter *m_views = nullptr;
    PageView *m_main = nullptr, *m_side = nullptr, *m_active = nullptr;
    QWidget *m_sideBox = nullptr, *m_rail = nullptr;
    Part *m_topBar = nullptr, *m_ribbon = nullptr;
    QStackedWidget *m_stack = nullptr;
    QTabBar *m_tabs = nullptr;
    QLabel *m_bookLabel = nullptr, *m_toast = nullptr;
    QTimer m_toastTimer, m_trimTimer;
    QHBoxLayout *m_penRow = nullptr;
    QList<QToolButton *> m_penButtons;
    QHash<QString, QToolButton *> m_buttons;
    QList<QPair<QToolButton *, QString>> m_icons;
    QComboBox *m_font = nullptr, *m_size = nullptr, *m_style = nullptr;
    QLabel *m_zoomLabel = nullptr;
    int m_tabBefore = 0; // the ribbon tab to go back to when the cursor leaves a table
    QSystemTrayIcon *m_tray = nullptr;
    bool m_quitting = false, m_saidTray = false;
    bool m_floating = false, m_dragging = false;
    int m_shownMode = 0; // which columns come back when they are shown again
    QPoint m_dragStart;
};

} // namespace sn
