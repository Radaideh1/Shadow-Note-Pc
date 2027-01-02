#include "mainwindow.h"
#include "dialogs.h"
#include "panes.h"
#include "pickers.h"
#include "skin.h"
#include "theme.h"
#include "canvas/onenote.h"
#include <QTextTable>
#include <QApplication>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QMouseEvent>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPageLayout>
#include <QPainter>
#include <QPixmapCache>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QTextList>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>
#ifdef Q_OS_WIN
#include <malloc.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace sn {

void printPage(Library *lib, const PageView &view, QPrinter &printer);

MainWindow::MainWindow(Library *lib, SyncServer *server) : m_lib(lib), m_server(server) {
    setWindowTitle("SHIORI");
    setWindowIcon(QIcon(":/icons/shadownote.png"));
    resize(1360, 860);
    loadToolState(m_tools);
    PdfStore::get().setFolder(lib->dir() + "/files");

    auto *central = new Part(Part::Wall, this);
    auto *v = new QVBoxLayout(central);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    setCentralWidget(central);
    buildTopBar();
    buildRibbon();
    v->addWidget(m_topBar);
    v->addWidget(m_ribbon);

    m_body = new Part(Part::Body, central);
    auto *body = new QHBoxLayout(m_body);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    auto *rail = m_rail = new Part(Part::Rail, m_body);
    rail->setObjectName("rail");
    rail->setAttribute(Qt::WA_StyledBackground);
    rail->setFixedWidth(44);
    auto *rl = new QVBoxLayout(rail);
    rl->setContentsMargins(5, 8, 5, 8);
    auto railButton = [&](const QString &icon, const QString &tip, std::function<void()> fn) {
        auto *b = new QToolButton(rail);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        b->setIconSize(QSize(20, 20));
        b->setFixedSize(34, 34);
        connect(b, &QToolButton::clicked, this, fn);
        rl->addWidget(b);
        m_icons << qMakePair(b, icon);
    };
    railButton("menu", "Show or hide the columns", [this] {
        if (m_panes->mode() == 2) m_panes->setMode(m_shownMode);
        else { m_shownMode = m_panes->mode(); m_panes->setMode(2); }
        layoutPanes();
    });
    railButton("panes", "Show or hide bags and books", [this] {
        m_panes->setMode(m_panes->mode() == 0 ? 1 : 0);
        m_shownMode = m_panes->mode();
        layoutPanes();
    });
    rl->addStretch();
    m_panes = new Panes(lib, m_body);
    m_views = new QSplitter(Qt::Horizontal, m_body);
    m_views->setHandleWidth(7);
    m_views->setChildrenCollapsible(false);
    m_main = makeView();
    m_mainFrame = new PageFrame(m_main);
    m_views->addWidget(m_mainFrame);
    body->addWidget(rail);
    body->addWidget(m_panes);
    body->addWidget(m_views, 1);
    v->addWidget(m_body, 1);
    m_shownMode = std::clamp(Theme::get().prefs().value("panes/mode", 0).toInt(), 0, 1);
    m_panes->setMode(m_shownMode);
    m_active = m_main;
    m_panes->installEventFilter(this);

    m_toast = new QLabel(central);
    m_toast->setObjectName("toast");
    m_toast->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_toast->hide();
    m_toastTimer.setSingleShot(true);
    m_toastTimer.setInterval(2600);
    connect(&m_toastTimer, &QTimer::timeout, m_toast, &QWidget::hide);

    connect(m_panes, &Panes::openPage, this, [this](const QString &id) { openPage(id); });
    connect(m_panes, &Panes::openAside, this, &MainWindow::openAside);
    connect(m_panes, &Panes::widthChanged, this, &MainWindow::layoutPanes);
    // the columns do not keep the window from going small: there they lie over the page
    m_panes->setMinimumWidth(1);
    connect(m_panes, &Panes::addPdf, this, &MainWindow::addPdfPage);
    connect(m_panes, &Panes::addOneNote, this, &MainWindow::addOneNote);
    connect(m_panes, &Panes::toast, this, &MainWindow::toast);
    connect(m_panes, &Panes::showVersions, this, [this](const QString &id) {
        for (PageView *p : {m_main, m_side})
            if (p) p->save();
        VersionsDialog(m_lib, id, this).exec();
    });

    // one refresh for many changes in a row
    auto *tree = new QTimer(this);
    tree->setSingleShot(true);
    tree->setInterval(60);
    connect(lib, &Library::treeChanged, tree, qOverload<>(&QTimer::start));
    connect(tree, &QTimer::timeout, this, [this] {
        m_panes->refresh();
        for (PageView *p : {m_main, m_side})
            if (p && !p->pageId().isEmpty() && !m_lib->isAlive(p->pageId())) {
                if (p == m_side) closeAside();
                else p->close();
            }
        const QString b = m_panes->book();
        m_bookLabel->setText(b.isEmpty() ? "SHIORI" : m_lib->item(b).value("title").toString());
    });
    // what arrives from other devices
    connect(lib, &Library::remoteChanged, this, [this](Kind k, const QString &id) {
        if (k != Kind::Doc) return;
        for (PageView *p : {m_main, m_side})
            if (p && p->pageId() == id) p->reload();
    });
    connect(lib, &Library::fileArrived, this, [this](const QString &) {
        for (PageView *p : {m_main, m_side})
            if (p) p->viewport()->update();
    });
    connect(server, &SyncServer::aboutToReceive, this, [this] {
        for (PageView *p : {m_main, m_side})
            if (p) p->save();
    });
    connect(server, &SyncServer::devicesChanged, this, &MainWindow::updateCloud);
    connect(lib, &Library::writeFailed, this, [this] { toast("Could not save — check the disk. It is tried again every few seconds."); });
    connect(lib, &Library::versionKept, this, [this](const QString &id) {
        if (!m_lib->isAlive(id)) return; // a page in the bin, or the list of templates
        const QString t = m_lib->item(id).value("title").toString();
        toast("Another copy of “" + (t.isEmpty() ? "Untitled page" : t) + "” was kept: right-click the page › Older versions");
    });
    if (!lib->problems().isEmpty())
        QTimer::singleShot(1500, this, [this] {
            const QString text = "Some files were damaged — see Settings › Storage";
            if (m_tray && !isVisible()) m_tray->showMessage("SHIORI", text);
            else toast(text);
        });
    connect(&Theme::get(), &Theme::changed, this, &MainWindow::restyle);
    connect(&Theme::get(), &Theme::pensChanged, this, [this] { rebuildPenButtons(); syncButtons(); });
    connect(qApp, &QCoreApplication::aboutToQuit, this, &MainWindow::saveAll);
    m_trimTimer.setSingleShot(true);
    m_trimTimer.setInterval(3000);
    connect(&m_trimTimer, &QTimer::timeout, this, &MainWindow::trimMemory);

    buildShortcuts();
    buildTray();
    restyle();
    updateCloud();
    m_panes->refresh();

    // the last page you had open
    QString last = Theme::get().prefs().value("last/page").toString();
    if (lib->isAlive(last)) openPage(last);
    else {
        for (const QString &id : lib->ids(Kind::Item))
            if (lib->item(id).value("type").toString() == "page" && lib->isAlive(id)) { openPage(id); break; }
    }
    const QByteArray geo = Theme::get().prefs().value("window/geometry").toByteArray();
    if (!geo.isEmpty()) restoreGeometry(geo);
    setWindowState(windowState() & ~Qt::WindowFullScreen); // it does not start without its title bar
}

MainWindow::~MainWindow() {
    // The pages go before this window's own members: they report back to it while being taken down.
    for (PageView *p : {m_main, m_side})
        if (p) p->disconnect(this);
    m_main = m_side = m_active = nullptr;
    delete takeCentralWidget();
}

PageView *MainWindow::makeView() {
    auto *p = new PageView(m_lib, &m_tools);
    connect(p, &PageView::toast, this, &MainWindow::toast);
    connect(p, &PageView::activated, this, [this](PageView *v) {
        // a touch on the page puts away the columns that float over it
        if (m_floating && m_panes->mode() != 2) m_panes->setMode(2);
        if (m_active == v) return;
        // both sides may show one page: what was done on the side being left is written first
        if (m_active) m_active->save();
        m_active = v;
        if (m_side) {
            const QString line = "border-top: 2px solid " + Theme::get().accent().name() + ";";
            m_main->setStyleSheet(v == m_main ? "PageView{" + line + "}" : QString());
            m_side->setStyleSheet(v == m_side ? "PageView{" + line + "}" : QString());
        }
        syncButtons();
    });
    connect(p, &PageView::stateChanged, this, [this, p] { if (p == view()) syncButtons(); });
    connect(p, &PageView::toolPicked, this, [this] {
        saveToolState(m_tools);
        syncButtons();
    });
    connect(p, &PageView::linkActivated, this, [this, p](const QString &page, const QString &block) {
        if (page.startsWith("file:")) { openFile(page.mid(5)); return; }
        const QJsonObject it = m_lib->item(page);
        if (it.isEmpty() || !m_lib->isAlive(page)) {
            toast("That page is not here — it was deleted, or it has not synced yet");
            return;
        }
        if (p == m_side) openAside(page);
        else openPage(page, block);
    });
    connect(p, &PageView::saved, this, [this, p](const QString &id) {
        PageView *other = p == m_main ? m_side : m_main;
        if (other && other->pageId() == id) other->reload();
    });
    return p;
}

void MainWindow::openPage(const QString &id, const QString &block) {
    if (m_side && m_side->pageId() == id) m_side->save();
    m_main->open(id);
    m_active = m_main;
    m_panes->reveal(id);
    const QString b = m_panes->book();
    m_bookLabel->setText(b.isEmpty() ? "SHIORI" : m_lib->item(b).value("title").toString());
    if (!block.isEmpty()) m_main->scrollToBlock(block);
    syncButtons();
}

void MainWindow::openAside(const QString &id) {
    if (!m_side) {
        m_sideBox = new QWidget;
        auto *l = new QVBoxLayout(m_sideBox);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(0);
        auto *bar = new QHBoxLayout;
        bar->setContentsMargins(8, 2, 6, 2);
        auto *name = new QToolButton;
        name->setObjectName("sideName");
        name->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        name->setIconSize(QSize(12, 12));
        name->setFocusPolicy(Qt::NoFocus);
        bar->addWidget(name);
        bar->addStretch();
        auto button = [&](const QString &icon, const QString &tip, std::function<void()> fn) {
            auto *b = new QToolButton;
            b->setIcon(Theme::get().icon(icon));
            b->setToolTip(tip);
            b->setFocusPolicy(Qt::NoFocus);
            connect(b, &QToolButton::clicked, this, fn);
            bar->addWidget(b);
        };
        button("swap", "Swap sides", [this] {
            if (!m_side) return;
            const QString a = m_main->pageId(), b = m_side->pageId();
            m_side->close();
            openPage(b);
            openAside(a);
        });
        button("close", "Close split view", [this] { closeAside(); });
        l->addLayout(bar);
        m_side = makeView();
        m_side->setMinimumWidth(280);
        m_sideFrame = new PageFrame(m_side);
        m_sideFrame->restyle();
        l->addWidget(m_sideFrame, 1);
        m_views->addWidget(m_sideBox);
        const int w = m_views->width() / 2;
        m_views->setSizes({w, w});
        m_main->setMinimumWidth(280);
        layoutPanes();
        // the name is a menu to pick another page of this section
        connect(name, &QToolButton::clicked, this, [this, name] {
            QMenu m(this);
            const QString section = m_lib->ancestor(m_side->pageId(), "section").value("id").toString();
            for (const QJsonObject &p : m_lib->children(section, {"page"})) {
                const QString pid = p.value("id").toString(), t = p.value("title").toString();
                m.addAction(t.isEmpty() ? "Untitled page" : t, this, [this, pid] { openAside(pid); });
            }
            m.exec(name->mapToGlobal(QPoint(0, name->height())));
        });
    }
    if (m_main->pageId() == id) m_main->save();
    m_side->open(id);
    const QString t = m_lib->item(id).value("title").toString();
    if (auto *name = m_sideBox->findChild<QToolButton *>("sideName")) {
        name->setText(t.isEmpty() ? "Untitled page" : t);
        name->setIcon(Theme::get().icon("down"));
    }
}

void MainWindow::closeAside() {
    if (!m_side) return;
    m_side->save();
    m_active = m_main;
    m_main->setStyleSheet({});
    m_sideBox->hide();
    m_sideBox->deleteLater();
    m_sideBox = nullptr;
    m_side = nullptr;
    m_sideFrame = nullptr;
    layoutPanes();
    syncButtons();
}

// ---------------------------------------------------------------- top bar and ribbon

void MainWindow::buildTopBar() {
    m_topBar = new Part(Part::Top);
    m_topBar->setObjectName("topBar");
    m_topBar->setAttribute(Qt::WA_StyledBackground);
    auto *l = new QHBoxLayout(m_topBar);
    l->setContentsMargins(10, 0, 8, 0);
    m_nameChip = new Part(Part::Chip);
    auto *name = new QHBoxLayout(m_nameChip);
    name->setContentsMargins(0, 0, 0, 0);
    m_bookLabel = new BookLabel("SHIORI");
    m_bookLabel->setObjectName("bookName");
    m_bookLabel->setStyleSheet("font-weight:600;font-size:14px;");
    name->addWidget(m_bookLabel);
    l->addWidget(m_nameChip);
    l->addStretch();
    m_tabs = new RibbonTabs;
    m_tabs->setObjectName("ribbonTabs");
    for (const char *t : {"Home", "Insert", "Draw", "View", "Table"}) m_tabs->addTab(t);
    m_tabs->setTabVisible(4, false); // there while the cursor is in a table
    m_tabs->setDrawBase(false);
    m_tabs->setUsesScrollButtons(false);
    m_tabs->setElideMode(Qt::ElideNone);
    m_tabs->setExpanding(false);
    m_tabs->setFocusPolicy(Qt::NoFocus);
    l->addWidget(m_tabs);
    l->addStretch();
    m_toolsChip = new Part(Part::Chip);
    m_toolsChip->setLean(16);
    auto *tools = new QHBoxLayout(m_toolsChip);
    tools->setContentsMargins(0, 0, 0, 0);
    tools->setSpacing(l->spacing());
    l->addWidget(m_toolsChip);
    auto top = [&](const QString &key, const QString &icon, const QString &tip, std::function<void()> fn) {
        auto *b = new QToolButton;
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        b->setIconSize(QSize(20, 20));
        connect(b, &QToolButton::clicked, this, fn);
        tools->addWidget(b);
        m_buttons.insert(key, b);
        m_icons << qMakePair(b, icon);
    };
    top("read", "read", "Reading mode: look without changing anything", [this] {
        view()->setReadOnly(!view()->readOnly());
        syncButtons();
    });
    m_buttons.value("read")->setCheckable(true);
    top("search", "search", "Search (Ctrl+F)", [this] {
        view()->save();
        SearchDialog d(m_lib, this);
        connect(&d, &SearchDialog::open, this, &MainWindow::openPage);
        d.exec();
    });
    top("cloud", "cloud", "Sync server", [this] {
        SettingsDialog d(m_lib, m_server, &m_tools, this);
        d.findChild<QTabWidget *>()->setCurrentIndex(1);
        d.exec();
    });
    top("bin", "trash", "Recycle bin", [this] { RecycleDialog(m_lib, this).exec(); });
    top("settings", "settings", "Settings", [this] {
        SettingsDialog d(m_lib, m_server, &m_tools, this);
        connect(&d, &SettingsDialog::toolsChanged, this, [this] {
            for (PageView *p : {m_main, m_side})
                if (p) p->restyle();
            syncButtons();
        });
        d.exec();
    });
}

static QFrame *separator() {
    auto *f = new QFrame;
    f->setFixedSize(1, 24);
    f->setStyleSheet("background: rgba(128,128,128,90);");
    return f;
}

void MainWindow::buildRibbon() {
    m_ribbon = new Part(Part::Tools);
    m_ribbon->setObjectName("ribbon");
    m_ribbon->setAttribute(Qt::WA_StyledBackground);
    m_ribbon->setFixedHeight(48);
    auto *outer = new QHBoxLayout(m_ribbon);
    outer->setContentsMargins(8, 0, 8, 0);
    outer->setSpacing(2);
    m_stack = new QStackedWidget;

    QHBoxLayout *row = nullptr;
    auto button = [&](const QString &key, const QString &icon, const QString &text, const QString &tip,
                      std::function<void()> fn, bool checkable = false) {
        auto *b = new QToolButton;
        b->setToolTip(tip);
        b->setText(text);
        b->setCheckable(checkable);
        b->setFocusPolicy(Qt::NoFocus); // the text keeps its cursor
        b->setIconSize(QSize(20, 20));
        b->setToolButtonStyle(icon.isEmpty() ? Qt::ToolButtonTextOnly
                              : text.isEmpty() ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
        connect(b, &QToolButton::clicked, this, fn);
        row->addWidget(b);
        if (!key.isEmpty()) m_buttons.insert(key, b);
        if (!icon.isEmpty()) m_icons << qMakePair(b, icon);
        return b;
    };

    // undo and redo stay at the left of every tab
    row = outer;
    button("undo", "undo", {}, "Undo (Ctrl+Z)", [this] { view()->undoStep(); });
    button("redo", "redo", {}, "Redo (Ctrl+Y)", [this] { view()->redoStep(); });
    outer->addWidget(separator());
    outer->addWidget(m_stack, 1);

    auto page = [&] {
        auto *area = new QScrollArea;
        area->setWidgetResizable(true);
        area->setFrameShape(QFrame::NoFrame);
        area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *w = new QWidget;
        row = new QHBoxLayout(w);
        row->setContentsMargins(4, 0, 4, 0);
        row->setSpacing(2);
        row->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        area->setWidget(w);
        m_stack->addWidget(area);
    };
    auto combo = [&](int width) {
        auto *c = new QComboBox;
        c->setFocusPolicy(Qt::NoFocus);
        c->setFixedWidth(width);
        row->addWidget(c);
        return c;
    };
    auto format = [this](const QString &what, const QVariant &v = {}) { view()->formatText(what, v); };
    // the small arrow beside a button opens its choices
    auto options = [&](const QString &tip) {
        auto *b = button({}, "down", {}, tip, [] {});
        b->setObjectName("arrow");
        b->setIconSize(QSize(12, 12));
        return b;
    };
    auto colorMenu = [this, format](const QString &what, const QList<pick::Choice> &colors, QToolButton *at) {
        const bool text = what == "color";
        QMenu m(this);
        pick::heading(m, text ? "Text colour" : "Highlight");
        const QTextCursor c = view()->textCursorNow();
        const QBrush now = c.isNull() ? QBrush() : text ? c.charFormat().foreground() : c.charFormat().background();
        auto apply = [format, what](const QString &v) { format(what, v); };
        pick::swatches(m, colors, now.style() == Qt::NoBrush ? QString() : now.color().name(), 6, apply);
        m.addAction(Theme::dot({}), text ? "Page ink" : "No highlight", this, [apply] { apply(QString()); });
        pick::customColor(m, this, now.color(), apply);
        m.exec(at->mapToGlobal(QPoint(0, at->height())));
    };

    // ---- Home
    page();
    m_font = combo(170);
    for (const auto &f : QList<QPair<QString, QString>>{{"Plex Sans Arabic", "IBM Plex Sans Arabic"}, {"Naskh (Arabic)", "Noto Naskh Arabic"},
                                                        {"Calibri", "Calibri"}, {"Segoe UI", "Segoe UI"}, {"Arial", "Arial"},
                                                        {"Times New Roman", "Times New Roman"}, {"Mono", "JetBrains Mono"}})
        m_font->addItem(f.first, f.second);
    connect(m_font, &QComboBox::activated, this, [this, format] { format("font", m_font->currentData()); });
    m_size = combo(64);
    m_size->setMaxVisibleItems(16);
    for (int s : {10, 11, 12, 14, 16, 18, 20, 22, 24, 28, 32, 40, 48}) m_size->addItem(QString::number(s), s);
    m_size->setCurrentText(QString::number(m_tools.textSize));
    connect(m_size, &QComboBox::activated, this, [this, format] { format("size", m_size->currentData()); });
    row->addWidget(separator());
    button("bold", "bold", {}, "Bold (Ctrl+B)", [format] { format("bold"); }, true);
    button("italic", "italic", {}, "Italic (Ctrl+I)", [format] { format("italic"); }, true);
    button("underline", "underline", {}, "Underline (Ctrl+U)", [format] { format("underline"); }, true);
    button("strike", "strike", {}, "Strikethrough", [format] { format("strike"); }, true);
    // a press uses the colour chosen last; the arrow beside it has the others
    auto *fc = button("fcolor", "color", {}, "Font colour", [format] { format("color", "last"); });
    connect(options("Choose the font colour"), &QToolButton::clicked, this, [colorMenu, fc] {
        colorMenu("color", pick::named({"#e5534b|Red", "#f0883e|Orange", "#e3b341|Yellow", "#3fbf7f|Green", "#2fb5b5|Teal", "#4f8ff7|Blue",
                                        "#986ee2|Purple", "#ec6cb9|Pink", "#a0522d|Brown", "#8b949e|Grey", "#ffffff|White", "#1d1d1f|Black"}), fc);
    });
    auto *hc = button("hcolor", "marker", {}, "Highlight (Ctrl+Shift+H) — press again to take it off", [format] { format("highlight", "last"); });
    connect(options("Choose the highlight colour"), &QToolButton::clicked, this, [colorMenu, hc] {
        colorMenu("highlight", pick::named({"#fff3a3|Yellow", "#c6f6c9|Green", "#c4e3ff|Blue", "#ffd1e8|Pink", "#ffd8b0|Orange", "#e2d4ff|Purple"}), hc);
    });
    row->addWidget(separator());
    button({}, "bullets", {}, "Bullets", [format] { format("bullets"); });
    button({}, "numbers", {}, "Numbering", [format] { format("numbers"); });
    button({}, "outdent", {}, "Decrease indent (Shift+Tab)", [format] { format("outdent"); });
    button({}, "indent", {}, "Increase indent (Tab)", [format] { format("indent"); });
    m_style = combo(120);
    for (const auto &s : QList<QPair<QString, QString>>{{"Normal", "div"}, {"Heading 1", "h1"}, {"Heading 2", "h2"},
                                                        {"Heading 3", "h3"}, {"Code", "pre"}, {"Quote", "blockquote"}})
        m_style->addItem(s.first, s.second);
    connect(m_style, &QComboBox::activated, this, [this, format] { format("style", m_style->currentData()); });
    button("code", "code", {}, "Code (Ctrl+Shift+K)", [format] { format("code"); }, true);
    button({}, "todo", {}, "To-do", [format] { format("todo"); });
    auto *al = button("align", "aleft", {}, "Alignment (Ctrl+L, Ctrl+E, Ctrl+R)", [] {});
    connect(al, &QToolButton::clicked, this, [this, al, format] {
        QMenu m(this);
        const QTextCursor c = view()->textCursorNow();
        const QString now = c.isNull() ? QString() : c.blockFormat().stringProperty(rich::AlignProp);
        for (const auto &a : QList<QStringList>{{"aleft", "Left", "left"}, {"acenter", "Centre", "center"}, {"aright", "Right", "right"}}) {
            QAction *x = m.addAction(Theme::get().icon(a[0]), a[1], this, [format, v = a[2]] { format("align", v); });
            x->setCheckable(true);
            x->setChecked(now == a[2]);
        }
        m.addAction(Theme::get().icon("auto"), "Follow the writing direction", this, [format] { format("align", QString()); });
        m.exec(al->mapToGlobal(QPoint(0, al->height())));
    });
    row->addWidget(separator());
    button({}, "auto", {}, "Direction follows the first letter", [format] { format("dir", "auto"); });
    button("rtl", "rtl", {}, "Right to left (Ctrl+Shift at the right of the keyboard)", [format] { format("dir", "rtl"); }, true);
    button("ltr", "ltr", {}, "Left to right (Ctrl+Shift at the left of the keyboard)", [format] { format("dir", "ltr"); }, true);
    button("painter", "painter", {}, "Copy the text style, then select where it goes (Ctrl+Alt+C, Ctrl+Alt+V)",
           [this] { view()->paintStyle(!view()->paintingStyle()); }, true);
    button({}, "clear", {}, "Clear formatting", [format] { format("clear"); });
    button({}, "link", "Copy link", "Copy a link to this line", [this] { view()->copyLineLink(); });

    // ---- Insert
    page();
    button({}, "textbox", "Text box", "Text box", [this] { view()->insertTextBox(); });
    button({}, "picture", "Picture", "Insert a picture", [this] {
        const QPointer<TextBox> writing = view()->writingBox(); // the dialog takes the cursor away
        const QStringList files = QFileDialog::getOpenFileNames(this, "Pictures", {}, "Pictures (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.svg *.tif *.tiff *.emf *.wmf *.heic)");
        for (const QString &f : files) view()->insertImageFile(f, writing);
    });
    auto *pdf = button({}, "pdf", "PDF", "Insert a PDF", [] {});
    connect(pdf, &QToolButton::clicked, this, [this, pdf] {
        QMenu m(this);
        m.addAction("As a new page…", this, [this] { addPdfPage(m_panes->currentSection()); });
        m.addAction("Into this page…", this, [this] {
            const QString path = QFileDialog::getOpenFileName(this, "PDF", {}, "PDF (*.pdf)");
            if (path.isEmpty() || view()->pageId().isEmpty() || view()->isPdfPage()) return;
            const auto sizes = PdfStore::get().pageSizes(path);
            QFile f(path);
            if (sizes.isEmpty() || !f.open(QIODevice::ReadOnly)) { toast("That PDF could not be opened"); return; }
            const QString id = "f" + newId(), name = QFileInfo(path).fileName();
            if (m_lib->addFile(id, name, "application/pdf", f.readAll(), true)) view()->insertPdf(id, name, sizes);
        });
        m.exec(pdf->mapToGlobal(QPoint(0, pdf->height())));
    });
    button({}, "onenote", "OneNote", "Bring in pages saved from OneNote (.one)", [this] { addOneNote(m_panes->currentSection()); });
    button({}, "templates", "Templates", "Templates", [this] {
        TemplatesDialog d(m_lib, view()->paper().value("bg").toString().isEmpty() ? isLight(Theme::get().c(Theme::get().p().paper))
                                                                                  : isLight(QColor(view()->paper().value("bg").toString())), this);
        connect(&d, &TemplatesDialog::place, this, [this](const QString &src, double w, double h, bool keep) {
            view()->insertTemplate(src, w, h, keep);
        });
        d.exec();
    });
    button({}, "date", "Date && time", "Date and time", [this] { view()->insertDateTime(); });
    auto *table = button({}, "table", "Table", "Insert a table", [] {});
    connect(table, &QToolButton::clicked, this, [this, table] {
        QMenu m(this);
        pick::tableSize(m, [this](int rows, int columns) {
            view()->insertTable(rows, columns);
            m_tabs->setCurrentIndex(4);
        });
        m.exec(table->mapToGlobal(QPoint(0, table->height())));
    });
    button({}, "formula", "Equation", "Write an equation (Alt+=)", [this] { view()->editFormula(); });
    row->addWidget(separator());
    button({}, "paste", "Paste link", "Put the copied link on the page", [this] { view()->pasteLink(); });
    button({}, "link", "Copy page link", "Copy a link to this page", [this] { view()->copyPageLink(); });
    row->addWidget(separator());
    button({}, "page", "New page", "New page (Ctrl+N)", [this] { m_panes->newItem("page", m_panes->currentSection()); });
    button({}, "section", "New section", "New section (Ctrl+Shift+N)", [this] { m_panes->newItem("section", m_panes->book()); });

    // ---- Draw
    page();
    button("type", "type", "Type", "Type", [this] { setTool(Tool::Type); }, true);
    button("lasso", "lasso", "Lasso", "Select by drawing around (press again to stop)", [this] {
        setTool(m_tools.tool == Tool::Lasso ? Tool::Type : Tool::Lasso);
    }, true);
    auto *er = button("eraser", "eraser", "Eraser", "Eraser (press again to stop)", [this] {
        setTool(m_tools.tool == Tool::Eraser ? Tool::Type : Tool::Eraser);
    }, true);
    auto *erMore = options("Eraser choices");
    connect(erMore, &QToolButton::clicked, this, [this, er] {
        QMenu m(this);
        auto opt = [&](const QString &text, bool on, std::function<void()> fn) {
            QAction *a = m.addAction(text, this, fn);
            a->setCheckable(true);
            a->setChecked(on);
        };
        opt("Whole stroke", m_tools.eraser == "stroke", [this] { m_tools.eraser = "stroke"; });
        opt("Part of a stroke", m_tools.eraser == "part", [this] { m_tools.eraser = "part"; });
        opt("Scribble to erase", m_tools.scribbleErase, [this] { m_tools.scribbleErase = !m_tools.scribbleErase; });
        m.addSeparator();
        m.addAction("Erase everything on this page…", this, [this] {
            if (QMessageBox::question(this, "Erase ink", "Erase all the ink on this page? (Undo brings it back)") == QMessageBox::Yes)
                view()->eraseAllInk();
        });
        m.exec(er->mapToGlobal(QPoint(0, er->height())));
    });
    row->addWidget(separator());
    auto *pens = new QWidget;
    m_penRow = new QHBoxLayout(pens);
    m_penRow->setContentsMargins(0, 0, 0, 0);
    m_penRow->setSpacing(0);
    row->addWidget(pens);
    auto *penMore = options("Colour and thickness of the pen in hand");
    connect(penMore, &QToolButton::clicked, this, [this] {
        const int i = std::clamp(m_tools.pen, 0, int(m_penButtons.size()) - 1);
        setTool(m_tools.tool == Tool::Shape ? Tool::Shape : Tool::Pen, i);
        penEditor(i);
        syncButtons();
    });
    auto *add = button({}, "plus", {}, "Add a pen or highlighter", [] {});
    connect(add, &QToolButton::clicked, this, [this, add] {
        QMenu m(this);
        auto append = [this](const Pen &p) {
            auto list = Theme::get().pens();
            list << p;
            Theme::get().setPens(list);
            setTool(Tool::Pen, int(list.size()) - 1);
        };
        m.addAction("Add pen", this, [append] { append({false, "#4f8ff7", 3}); });
        m.addAction("Add highlighter", this, [append] { append({true, "#6fd3ff", 20}); });
        m.addSeparator();
        m.addAction("Back to the 6 starting pens", this, [this] {
            Theme::get().setPens(Theme::startingPens());
            setTool(Tool::Pen, 0);
        });
        m.exec(add->mapToGlobal(QPoint(0, add->height())));
    });
    row->addWidget(separator());
    auto *shape = button("shape", "shape", "Shape", "Shapes (press again to stop)", [this] {
        setTool(m_tools.tool == Tool::Shape ? Tool::Type : Tool::Shape);
    }, true);
    auto *shapeMore = options("Which shape");
    connect(shapeMore, &QToolButton::clicked, this, [this, shape] {
        QMenu m(this);
        for (const auto &s : QList<QPair<QString, QString>>{{"line", "Line"}, {"arrow", "Arrow"}, {"rectangle", "Rectangle"}, {"ellipse", "Circle"}})
            m.addAction(Theme::get().icon(s.first), s.second, this, [this, id = s.first] { m_tools.shape = id; setTool(Tool::Shape); });
        m.exec(shape->mapToGlobal(QPoint(0, shape->height())));
    });
    button("ruler", "ruler", "Ruler", "Ruler", [this] {
        m_tools.ruler = !m_tools.ruler;
        view()->viewport()->update();
        syncButtons();
    }, true);
    button("small", "small", "Small window", "Keep another part of this page in sight (Ctrl+Shift+M)", [this] { toggleSmallWindow(); }, true);

    // ---- View
    page();
    auto *rules = button({}, "rules", "Rule lines", "Rule lines", [] {});
    connect(rules, &QToolButton::clicked, this, [this, rules] {
        QMenu m(this);
        const QJsonObject p = view()->paper();
        pick::heading(m, "Rule lines");
        pick::paperStyles(m, p, [this](const QString &v) { view()->setPaper("rule", v); });
        pick::heading(m, "Line colour");
        QList<pick::Choice> colors;
        for (const char *c : {"blue", "gray", "green", "red", "purple"}) {
            QColor q = ruleColor(c);
            q.setAlpha(255);
            colors << pick::Choice{c, c, q};
        }
        pick::swatches(m, colors, p.value("color").toString("blue"), 5, [this](const QString &v) { view()->setPaper("color", v); });
        m.addSeparator();
        QAction *margin = m.addAction("Red margin line", this, [this, p] { view()->setPaper("margin", !p.value("margin").toBool(true)); });
        margin->setCheckable(true);
        margin->setChecked(p.value("margin").toBool(true));
        m.addAction("Always create pages like this", this, [this] {
            Theme::get().setNewPagePaper(view()->paper());
            toast("New pages will look like this one");
        });
        m.exec(rules->mapToGlobal(QPoint(0, rules->height())));
    });
    auto *bg = button({}, "palette", "Page colour", "Page colour", [] {});
    connect(bg, &QToolButton::clicked, this, [this, bg] {
        QMenu m(this);
        const QString now = view()->paper().value("bg").toString();
        auto apply = [this](const QString &v) { view()->setPaper("bg", v); };
        QAction *follow = m.addAction(Theme::dot({}), "Follow the theme", this, [this] { view()->setPaper("bg", QJsonValue()); });
        follow->setCheckable(true);
        follow->setChecked(now.isEmpty());
        pick::heading(m, "Light paper");
        pick::swatches(m, pick::named({"#ffffff|White", "#fdf6e3|Cream", "#fff4e6|Peach", "#fdecef|Rose", "#f1f8e9|Leaf", "#e8f5f3|Mint",
                                       "#e8f0fe|Sky", "#f3e8fd|Lilac", "#fffde7|Lemon", "#eceff1|Mist", "#f5f5f5|Grey", "#fbe9e7|Coral"}), now, 6, apply);
        pick::heading(m, "Dark paper");
        pick::swatches(m, pick::named({"#0f1b2d|Navy", "#0d1f1f|Deep teal", "#12241a|Pine", "#2a0f10|Wine", "#141a33|Indigo", "#10191c|Slate",
                                       "#172416|Moss", "#2e1214|Maroon", "#1b1c38|Night", "#14161f|Charcoal", "#1f2414|Olive", "#2a1a17|Cocoa",
                                       "#251634|Plum", "#2f1028|Berry", "#241f12|Bronze", "#261a10|Coffee"}), now, 8, apply);
        pick::customColor(m, this, QColor(now), apply);
        m.exec(bg->mapToGlobal(QPoint(0, bg->height())));
    });
    auto *themeBtn = button({}, "theme", "Theme", "Theme", [] {});
    connect(themeBtn, &QToolButton::clicked, this, [this, themeBtn] {
        QMenu m(this);
        pick::heading(m, "Theme");
        pick::themes(m, [](const QString &id) { Theme::get().setMode(id); });
        m.exec(themeBtn->mapToGlobal(QPoint(0, themeBtn->height())));
    });
    row->addWidget(separator());
    button({}, "split", "Split view", "A second page on the right", [this] {
        if (m_side) { closeAside(); return; }
        const QString section = m_lib->ancestor(m_main->pageId(), "section").value("id").toString();
        const auto pages = m_lib->children(section, {"page"});
        QString other;
        for (int i = 0; i < pages.size(); ++i) {
            if (pages[i].value("id").toString() != m_main->pageId()) continue;
            if (i + 1 < pages.size()) other = pages[i + 1].value("id").toString();
            else if (i > 0) other = pages[i - 1].value("id").toString();
        }
        if (other.isEmpty()) toast("This section has no other page — right-click a page › Open on the right");
        else openAside(other);
    });
    button("a4", "a4", "A4 guides", "Show the A4 sheets and their numbers", [this] {
        view()->setPaper("a4", !view()->paper().value("a4").toBool());
    }, true);
    button("orient", "portrait", "Portrait", "Portrait or landscape", [this] {
        view()->setPaper("orient", view()->paper().value("orient").toString() == "l" ? "p" : "l");
    });
    row->addWidget(separator());
    button({}, "minus", {}, "Zoom out (Ctrl+−)", [this] { view()->setZoom(view()->zoom() / 1.25); });
    m_zoomLabel = new QLabel("100%");
    m_zoomLabel->setFixedWidth(46);
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    row->addWidget(m_zoomLabel);
    button({}, "plus", {}, "Zoom in (Ctrl++)", [this] { view()->setZoom(view()->zoom() * 1.25); });
    button({}, "fit", "Fit", "One A4 page across (Ctrl+0)", [this] { view()->fitWidth(); });
    button("full", "full", "Full screen", "Full screen (F11)", [this] { toggleFullScreen(); }, true);
    row->addWidget(separator());
    button({}, "print", "Print / PDF", "Print or save as PDF (Ctrl+P)", [this] { print(); });

    // ---- Table: there only while the cursor is in one
    page();
    auto choices = [this, format](QToolButton *at, const QList<QPair<QString, QString>> &list) {
        connect(at, &QToolButton::clicked, this, [this, at, format, list] {
            QMenu m(this);
            for (const auto &x : list) m.addAction(x.second, this, [format, what = x.first] { format(what); });
            m.exec(at->mapToGlobal(QPoint(0, at->height())));
        });
    };
    choices(button({}, "tselect", "Select", "Select part of the table", [] {}),
            {{"select-table", "Whole table"}, {"select-row", "Row"}, {"select-column", "Column"}, {"select-cell", "Cell"}});
    choices(button({}, "tdelete", "Delete", "Delete rows, columns or the table", [] {}),
            {{"row-", "Delete rows"}, {"col-", "Delete columns"}, {"table-", "Delete the table"}});
    row->addWidget(separator());
    button({}, "tabove", "Above", "Insert a row above", [format] { format("row-above"); });
    button({}, "tbelow", "Below", "Insert a row below (Ctrl+Enter)", [format] { format("row+"); });
    button({}, "tleft", "Left", "Insert a column on the left", [format] { format("col-left"); });
    button({}, "tright", "Right", "Insert a column on the right", [format] { format("col+"); });
    row->addWidget(separator());
    button("tmerge", "tmerge", "Merge", "Join the selected cells into one", [format] { format("merge"); });
    button({}, "tsplit", "Split", "Split the cell in two, or a joined one into its parts", [format] { format("split"); });
    row->addWidget(separator());
    button("thead", "thead", "Header row", "The first row is a header", [format] { format("head"); }, true);
    button("tborders", "tborders", "Hide borders", "Hide or show the borders", [format] { format("borders"); }, true);
    auto *shade = button({}, "shade", "Shading", "Colour the selected cells", [] {});
    connect(shade, &QToolButton::clicked, this, [this, shade, format] {
        QMenu m(this);
        pick::heading(m, "Shading");
        QString now;
        const QTextCursor c = view()->textCursorNow();
        if (QTextTable *t = c.isNull() ? nullptr : c.currentTable())
            if (const QTextCharFormat f = t->cellAt(c).format(); f.hasProperty(rich::ShadeProp)) now = f.colorProperty(rich::ShadeProp).name(QColor::HexArgb);
        // see-through, so words stay readable on light and dark pages
        QList<pick::Choice> tints;
        for (const pick::Choice &x : pick::named({"#4f8ff7|Blue", "#2fb5b5|Teal", "#3fbf7f|Green", "#e3b341|Yellow", "#f0883e|Orange", "#e5534b|Red",
                                                  "#ec6cb9|Pink", "#986ee2|Purple", "#8b949e|Grey"}))
            for (int a : {60, 115}) {
                QColor q = x.color;
                q.setAlpha(a);
                tints << pick::Choice{q.name(QColor::HexArgb), a == 60 ? "Light " + x.name.toLower() : x.name, q};
            }
        pick::swatches(m, tints, now, 6, [format](const QString &v) { format("shade", v); });
        m.addAction(Theme::dot({}), "No shading", this, [format] { format("shade", QString()); });
        pick::customColor(m, this, QColor(now), [format](const QString &v) { format("shade", v); });
        m.exec(shade->mapToGlobal(QPoint(0, shade->height())));
    });
    row->addWidget(separator());
    button("tal", "aleft", {}, "Align left (Ctrl+L)", [format] { format("align", "left"); }, true);
    button("tac", "acenter", {}, "Centre (Ctrl+E)", [format] { format("align", "center"); }, true);
    button("tar", "aright", {}, "Align right (Ctrl+R)", [format] { format("align", "right"); }, true);
    row->addWidget(separator());
    button({}, "tturn", "Direction", "First column on the right, or on the left", [format] { format("turn"); });
    choices(button({}, "teven", "Columns", "Column widths (or drag the lines between them)", [] {}),
            {{"even", "All the same width"}, {"fit", "By what is in them"}});

    connect(m_tabs, &QTabBar::currentChanged, m_stack, &QStackedWidget::setCurrentIndex);
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) { if (i >= 0 && i != 4) m_tabBefore = i; });
    rebuildPenButtons();
}

static QIcon penIcon(const Pen &p, bool held) {
    const Theme &th = Theme::get();
    const QColor c = p.color == "auto" ? th.barInk() : QColor(p.color);
    const QPixmap tip = th.tinted(p.highlighter ? "IconHighlighter" : "IconPen", c, 34);
    QPixmap px(72, 72);
    px.fill(Qt::transparent);
    QPainter g(&px);
    g.setRenderHint(QPainter::SmoothPixmapTransform);
    // the pen in hand stands a little higher
    g.drawPixmap(QRect(4, held ? 0 : 10, 64, 64), tip);
    return QIcon(px);
}

void MainWindow::rebuildPenButtons() {
    for (QToolButton *b : std::as_const(m_penButtons)) { b->hide(); b->deleteLater(); }
    m_penButtons.clear();
    const auto pens = Theme::get().pens();
    int nPen = 0, nHl = 0;
    for (int i = 0; i < pens.size(); ++i) {
        auto *b = new QToolButton;
        b->setFocusPolicy(Qt::NoFocus);
        b->setCheckable(true);
        b->setIconSize(QSize(34, 34));
        b->setFixedSize(40, 44);
        b->setToolTip(pens[i].highlighter ? QString("Highlighter %1").arg(++nHl) : QString("Pen %1").arg(++nPen));
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(b, &QToolButton::customContextMenuRequested, this, [this, i] { penEditor(i); });
        connect(b, &QToolButton::clicked, this, [this, i] {
            if (m_tools.tool == Tool::Pen && m_tools.pen == i) {
                setTool(Tool::Type); // pressed again: the pen is put down
            } else {
                setTool(m_tools.tool == Tool::Shape ? Tool::Shape : Tool::Pen, i);
            }
        });
        b->installEventFilter(this);
        m_penRow->addWidget(b);
        m_penButtons << b;
    }
}

bool MainWindow::eventFilter(QObject *o, QEvent *e) {
    // the side's picture is as wide as the columns
    if (o == m_panes && (e->type() == QEvent::Resize || e->type() == QEvent::Move || e->type() == QEvent::Show || e->type() == QEvent::Hide))
        m_body->setSide(m_floating || m_panes->isHidden() ? m_rail->width() : m_panes->geometry().right() + 1);
    auto *b = qobject_cast<QToolButton *>(o);
    const int from = b ? int(m_penButtons.indexOf(b)) : -1;
    if (from < 0) return QMainWindow::eventFilter(o, e);
    if (e->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent *>(e)->button() == Qt::LeftButton) {
        m_dragStart = static_cast<QMouseEvent *>(e)->globalPosition().toPoint();
        m_dragging = false;
    } else if (e->type() == QEvent::MouseMove && (static_cast<QMouseEvent *>(e)->buttons() & Qt::LeftButton)) {
        const QPoint at = static_cast<QMouseEvent *>(e)->globalPosition().toPoint();
        if (!m_dragging && (at - m_dragStart).manhattanLength() >= QApplication::startDragDistance()) {
            m_dragging = true;
            b->setCursor(Qt::ClosedHandCursor);
        }
    } else if (e->type() == QEvent::MouseButtonRelease && m_dragging) {
        m_dragging = false;
        b->setDown(false); // a drag is not a click
        b->unsetCursor();
        const int x = b->parentWidget()->mapFromGlobal(static_cast<QMouseEvent *>(e)->globalPosition().toPoint()).x();
        int to = 0;
        while (to < m_penButtons.size() - 1 && x > m_penButtons[to]->geometry().right()) ++to;
        auto list = Theme::get().pens();
        if (to != from && from < list.size() && to < list.size()) {
            // the pen in hand stays in hand
            if (m_tools.pen == from) m_tools.pen = to;
            else if (from < m_tools.pen && to >= m_tools.pen) --m_tools.pen;
            else if (from > m_tools.pen && to <= m_tools.pen) ++m_tools.pen;
            list.move(from, to);
            saveToolState(m_tools);
            Theme::get().setPens(list);
        }
        return true;
    }
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::resizeEvent(QResizeEvent *e) {
    QMainWindow::resizeEvent(e);
    layoutPanes();
}

void MainWindow::layoutPanes() {
    if (!m_panes) return;
    const int pages = m_side ? 2 : 1;
    const bool floating = width() < 720 + 280 * pages; // the three columns and a page to write on, or two
    auto *body = static_cast<QHBoxLayout *>(m_body->layout());
    if (floating != m_floating) {
        m_floating = floating;
        m_panes->setFloating(floating);
        if (floating) {
            if (m_panes->mode() != 2) m_shownMode = m_panes->mode();
            body->removeWidget(m_panes);
            m_panes->setAttribute(Qt::WA_StyledBackground);
            m_panes->setAutoFillBackground(true);
            m_panes->setMode(2);
        } else {
            m_panes->setAutoFillBackground(false);
            body->insertWidget(1, m_panes);
            m_panes->setMode(m_shownMode);
        }
    }
    if (m_floating) {
        body->activate();
        m_panes->fit(width() - 44);
        const int w = std::min(m_panes->sizeHint().width(), width() - 44);
        m_panes->setGeometry(44, 0, w, m_body->height());
        m_panes->raise();
    } else {
        m_panes->fit(width() - 44 - 300 * pages); // the body still has the size it had before
    }
}

void MainWindow::penEditor(int index) {
    auto pens = Theme::get().pens();
    if (index < 0 || index >= pens.size()) return;
    const Pen p = pens[index];
    QMenu m(this);
    auto change = [this, index](std::function<void(Pen &)> fn) {
        auto list = Theme::get().pens();
        if (index >= list.size()) return;
        fn(list[index]);
        Theme::get().setPens(list);
    };
    QAction *kindPen = m.addAction("Pen", this, [change] { change([](Pen &x) { x.highlighter = false; x.width = 3; x.color = "auto"; }); });
    QAction *kindHl = m.addAction("Highlighter", this, [change] { change([](Pen &x) { x.highlighter = true; x.width = 20; x.color = "#ffe14d"; }); });
    kindPen->setCheckable(true);
    kindPen->setChecked(!p.highlighter);
    kindHl->setCheckable(true);
    kindHl->setChecked(p.highlighter);
    m.addSeparator();
    const QList<pick::Choice> colors = p.highlighter
        ? pick::named({"#ffe14d|Yellow", "#7dff9a|Green", "#6fd3ff|Blue", "#ff9ad5|Pink", "#ffa94d|Orange", "#c9a2ff|Purple"})
        : QList<pick::Choice>{{"auto", "Page ink", Theme::get().c(Theme::get().p().ink)}}
              + pick::named({"#e5534b|Red", "#f08c3a|Orange", "#e8c547|Yellow", "#3fbf7f|Green", "#2fb5b5|Teal", "#4f8ff7|Blue",
                             "#986ee2|Purple", "#e46fb4|Pink", "#8e8e94|Grey"});
    auto colour = [change](const QString &c) { change([c](Pen &x) { x.color = c; }); };
    pick::heading(m, "Colour");
    pick::swatches(m, colors, p.color, p.highlighter ? 6 : 5, colour);
    pick::customColor(m, this, QColor(p.color), colour);
    pick::heading(m, "Thickness");
    auto *sw = new QWidget;
    auto *sl = new QHBoxLayout(sw);
    sl->setContentsMargins(6, 0, 6, 4);
    const QList<double> sizes = p.highlighter ? QList<double>{8, 14, 20, 28, 38} : QList<double>{1.5, 3, 5, 8, 12};
    for (double s : sizes) {
        auto *b = new QToolButton;
        b->setObjectName("tile");
        QPixmap px(60, 60);
        px.setDevicePixelRatio(2);
        px.fill(Qt::transparent);
        {
            QPainter g(&px);
            g.setRenderHint(QPainter::Antialiasing);
            g.setPen(Qt::NoPen);
            g.setBrush(Theme::get().c(Theme::get().p().ink));
            const double d = p.highlighter ? 6 + s * 0.55 : 3 + s * 1.5;
            g.drawEllipse(QPointF(15, 15), d / 2, d / 2);
        }
        b->setIcon(QIcon(px));
        b->setIconSize(QSize(30, 30));
        b->setToolTip(QString::number(s));
        b->setCheckable(true);
        b->setChecked(std::abs(p.width - s) < 0.3);
        connect(b, &QToolButton::clicked, &m, [&m, change, s] { change([s](Pen &x) { x.width = s; }); m.close(); });
        sl->addWidget(b);
    }
    auto *wa = new QWidgetAction(&m);
    wa->setDefaultWidget(sw);
    m.addAction(wa);
    m.addSeparator();
    auto shift = [this, index](int d) {
        auto list = Theme::get().pens();
        const int to = index + d;
        if (to < 0 || to >= list.size()) return;
        list.swapItemsAt(index, to);
        m_tools.pen = to;
        Theme::get().setPens(list);
    };
    m.addAction("Move left", this, [shift] { shift(-1); });
    m.addAction("Move right", this, [shift] { shift(1); });
    QAction *del = m.addAction("Delete", this, [this, index] {
        auto list = Theme::get().pens();
        if (list.size() <= 1 || index >= list.size()) return;
        list.removeAt(index);
        m_tools.pen = 0;
        Theme::get().setPens(list);
    });
    del->setEnabled(pens.size() > 1);
    const QToolButton *at = m_penButtons.value(index);
    m.exec(at ? at->mapToGlobal(QPoint(0, at->height())) : QCursor::pos());
}

void MainWindow::setTool(Tool t, int pen) {
    m_tools.tool = t;
    if (pen >= 0) m_tools.pen = pen;
    saveToolState(m_tools);
    syncButtons();
}

void MainWindow::syncButtons() {
    if (!m_main) return;
    PageView *v = view();
    auto check = [&](const QString &k, bool on) {
        if (QToolButton *b = m_buttons.value(k)) b->setChecked(on);
    };
    check("type", m_tools.tool == Tool::Type);
    check("lasso", m_tools.tool == Tool::Lasso);
    check("eraser", m_tools.tool == Tool::Eraser);
    check("shape", m_tools.tool == Tool::Shape);
    check("ruler", m_tools.ruler);
    check("small", v->smallWindow());
    check("read", v->readOnly());
    check("a4", v->paper().value("a4").toBool());
    if (auto *o = m_buttons.value("orient")) o->setText(v->paper().value("orient").toString() == "l" ? "Landscape" : "Portrait");
    const auto pens = Theme::get().pens();
    for (int i = 0; i < m_penButtons.size() && i < pens.size(); ++i) {
        const bool held = (m_tools.tool == Tool::Pen || m_tools.tool == Tool::Shape) && m_tools.pen == i;
        m_penButtons[i]->setChecked(held);
        m_penButtons[i]->setIcon(penIcon(pens[i], held));
    }
    const QTextCursor c = v->textCursorNow();
    // the Table tab comes and goes with the cursor
    QTextTable *table = v->inText() && !v->readOnly() && !c.isNull() ? c.currentTable() : nullptr;
    if (m_tabs->isTabVisible(4) != (table != nullptr)) {
        const int back = m_tabBefore;
        if (!table && m_tabs->currentIndex() == 4) m_tabs->setCurrentIndex(back);
        m_tabs->setTabVisible(4, table != nullptr);
        m_tabs->updateGeometry();
    }
    const QTextBlockFormat bf = c.isNull() ? QTextBlockFormat() : c.blockFormat();
    const QString align = bf.stringProperty(rich::AlignProp), dir = bf.stringProperty(rich::DirProp);
    if (table) {
        check("thead", table->cellAt(0, 0).format().boolProperty(rich::HeadProp));
        check("tborders", table->format().boolProperty(rich::TablePlainProp));
        check("tal", align == "left");
        check("tac", align == "center");
        check("tar", align == "right");
        if (QToolButton *b = m_buttons.value("tmerge")) b->setEnabled(c.hasComplexSelection());
    }
    check("rtl", dir == "rtl");
    check("ltr", dir == "ltr");
    check("painter", v->paintingStyle());
    check("code", bf.stringProperty(rich::TagProp) == "pre");
    colourBars();
    const QTextCharFormat f = c.isNull() ? QTextCharFormat() : c.charFormat();
    check("bold", !c.isNull() && f.fontWeight() >= QFont::Bold);
    check("italic", f.fontItalic());
    check("underline", f.fontUnderline() && !f.isAnchor());
    check("strike", f.fontStrikeOut());
    if (!c.isNull()) {
        const int px = f.intProperty(QTextFormat::FontPixelSize);
        if (px) m_size->setCurrentIndex(m_size->findData(px));
        const QString family = f.fontFamilies().toStringList().value(0);
        m_font->setCurrentIndex(family.isEmpty() ? 0 : m_font->findData(family));
        const int s = m_style->findData(c.blockFormat().stringProperty(rich::TagProp));
        m_style->setCurrentIndex(s < 0 ? 0 : s);
    }
    if (m_zoomLabel) m_zoomLabel->setText(QString::number(int(std::round(v->zoom() * 100))) + "%");
}

void MainWindow::restyle() {
    // setting them again, even unchanged, styles every widget anew
    if (const QPalette p = Theme::get().palette(); p != qApp->palette()) qApp->setPalette(p);
    if (const QString s = Theme::get().styleSheet(); s != qApp->styleSheet()) qApp->setStyleSheet(s);
    dress();
    for (const auto &p : std::as_const(m_icons)) p.first->setIcon(Theme::get().icon(p.second, Theme::get().barInk()));
    colourBars();
    for (PageView *p : {m_main, m_side})
        if (p) p->restyle();
    syncButtons();
    updateCloud();
}

/// Under the marker and the letter: the colour a press gives.
void MainWindow::colourBars() {
    for (const auto &[key, icon, pref, first] : {std::tuple{"hcolor", "marker", "text/highlight", "#fff3a3"}, {"fcolor", "color", "text/colour", "#e5534b"}}) {
        QToolButton *b = m_buttons.value(key);
        if (!b) continue;
        const QString name = Theme::get().prefs().value(pref, first).toString(), now = name + Theme::get().barInk().name();
        if (b->property("bar") == now) continue;
        b->setProperty("bar", now);
        QPixmap px = Theme::get().icon(icon, Theme::get().barInk()).pixmap(QSize(48, 48), 1.0);
        QPixmap out(48, 48);
        out.fill(Qt::transparent);
        QPainter g(&out);
        g.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        g.drawPixmap(QRect(5, 0, 38, 38), px);
        g.setPen(Qt::NoPen);
        g.setBrush(QColor(name));
        g.drawRoundedRect(QRectF(4, 39, 40, 9), 3, 3);
        g.end();
        b->setIcon(QIcon(out));
    }
}

/// One small window, on the side that is in use.
void MainWindow::toggleSmallWindow() {
    const bool on = !view()->smallWindow();
    for (PageView *p : {m_main, m_side}) if (p && p != view()) p->setSmallWindow(false);
    view()->setSmallWindow(on);
    syncButtons();
}

void MainWindow::dress() {
    const Skin *k = Theme::get().skin();
    const int gap = k ? k->gap() : 0, edge = k && k->boxed ? int(std::ceil(k->line)) + 1 : 0;
    m_topBar->layout()->setContentsMargins(k ? QMargins(6, 5, 6, 5) : QMargins(10, 0, 8, 0));
    m_topBar->setMinimumHeight(k ? k->top ? 60 : 54 : 0);
    m_topBar->setMaximumHeight(k ? k->top ? 60 : 54 : QWIDGETSIZE_MAX);
    m_nameChip->setFixedHeight(k ? 42 : QWIDGETSIZE_MAX);
    m_nameChip->setMinimumHeight(k ? 42 : 0);
    m_nameChip->layout()->setContentsMargins(k ? QMargins(14, 0, 14, 0) : QMargins());
    m_bookLabel->setMinimumWidth(k ? 40 : 180);
    m_toolsChip->setFixedHeight(k ? 42 : QWIDGETSIZE_MAX);
    m_toolsChip->setMinimumHeight(k ? 42 : 0);
    m_toolsChip->layout()->setContentsMargins(k ? QMargins(k->cut > 0 ? 20 : 8, 0, 8, 0) : QMargins());
    const QMargins around(gap, 0, gap, 0);
    m_ribbon->setOuter(around);
    m_ribbon->setFixedHeight(48 + (edge ? 4 : 0));
    m_ribbon->layout()->setContentsMargins(QMargins(8, 0, 8, 0) + around + edge);
    m_panes->restyle();
    for (PageFrame *f : {m_mainFrame, m_sideFrame})
        if (f) f->restyle();
}

void MainWindow::updateCloud() {
    QToolButton *b = m_buttons.value("cloud");
    if (!b) return;
    const int n = int(m_server->devices().size());
    const QColor c = !m_server->isListening() ? QColor("#e5534b") : n ? QColor("#3fbf7f") : Theme::get().barInk();
    b->setIcon(Theme::get().icon("cloud", c));
    b->setText(n ? QString::number(n) : QString());
    b->setToolButtonStyle(n ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    b->setToolTip(!m_server->isListening() ? "Sync server is not running: " + m_server->error()
                  : n ? QString("%1 device(s) connected").arg(n) : "Sync server is running — no device connected");
}

// ---------------------------------------------------------------- actions

void MainWindow::buildShortcuts() {
    auto key = [this](const QKeySequence &k, std::function<void()> fn) {
        connect(new QShortcut(k, this), &QShortcut::activated, this, fn);
    };
    key(QKeySequence("Ctrl+N"), [this] { m_panes->newItem("page", m_panes->currentSection()); });
    key(QKeySequence("Ctrl+Shift+N"), [this] { m_panes->newItem("section", m_panes->book()); });
    key(QKeySequence("Ctrl+F"), [this] { m_buttons.value("search")->click(); });
    key(QKeySequence("Ctrl+P"), [this] { print(); });
    key(QKeySequence("Ctrl++"), [this] { view()->setZoom(view()->zoom() * 1.25); });
    key(QKeySequence("Ctrl+="), [this] { view()->setZoom(view()->zoom() * 1.25); });
    key(QKeySequence("Ctrl+-"), [this] { view()->setZoom(view()->zoom() / 1.25); });
    key(QKeySequence("Ctrl+0"), [this] { view()->fitWidth(); });
    key(QKeySequence("F11"), [this] { toggleFullScreen(); });
    key(QKeySequence("Ctrl+Shift+M"), [this] { toggleSmallWindow(); });
    // undo and redo also work right after clicking in the columns
    auto inPanes = [this](const QKeySequence &k, std::function<void()> fn) {
        auto *s = new QShortcut(k, m_panes);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, fn);
    };
    inPanes(QKeySequence("Ctrl+Z"), [this] { view()->undo(); });
    inPanes(QKeySequence("Ctrl+Y"), [this] { view()->redo(); });
    inPanes(QKeySequence("Ctrl+Shift+Z"), [this] { view()->redo(); });
}

void MainWindow::addPdfPage(const QString &sectionId) {
    if (sectionId.isEmpty()) { toast("Make a section first"); return; }
    const QString path = QFileDialog::getOpenFileName(this, "PDF", {}, "PDF (*.pdf)");
    if (!path.isEmpty()) importPdf(path, sectionId);
}

void MainWindow::importPdf(const QString &path, const QString &sectionId) {
    const QString section = sectionId.isEmpty() ? m_panes->currentSection() : sectionId;
    if (section.isEmpty()) { toast("Make a section first"); return; }
    const auto sizes = PdfStore::get().pageSizes(path);
    QFile f(path);
    if (sizes.isEmpty() || !f.open(QIODevice::ReadOnly)) { toast("That PDF could not be opened"); return; }
    if (f.size() > 200ll * 1024 * 1024) { toast("That PDF is too large to sync (over 200 MB)"); return; }
    const QString fileId = "f" + newId(), name = QFileInfo(path).completeBaseName();
    if (!m_lib->addFile(fileId, QFileInfo(path).fileName(), "application/pdf", f.readAll(), true)) {
        toast("Could not save the PDF");
        return;
    }
    const QString id = m_lib->addItem("page", section, name, {{"kind", "pdf"}});
    QJsonArray pages;
    for (const QSizeF &s : sizes) pages << QJsonArray{std::round(s.width() * 10) / 10, std::round(s.height() * 10) / 10};
    QJsonObject paper = defaultPaper();
    paper.insert("rule", "none");
    paper.insert("margin", false);
    m_lib->saveLocal(Kind::Doc, {{"id", id}, {"paper", paper}, {"strokes", QJsonArray()}, {"blocks", QJsonArray()},
                                 {"images", QJsonArray()},
                                 {"pdfs", QJsonArray{QJsonObject{{"id", newId()}, {"file", fileId}, {"name", name},
                                                                 {"x", 40}, {"y", 110}, {"w", 794}, {"pages", pages}}}}});
    openPage(id);
}

void MainWindow::openFile(const QString &path) {
    if (path.endsWith(".pdf", Qt::CaseInsensitive)) importPdf(path);
    else if (path.endsWith(".one", Qt::CaseInsensitive) || path.endsWith(".onepkg", Qt::CaseInsensitive)) importOneNote(path);
}

void MainWindow::addOneNote(const QString &sectionId) {
    if (sectionId.isEmpty()) { toast("Make a section first"); return; }
    const QStringList files = QFileDialog::getOpenFileNames(this, "Pages from OneNote", {}, "OneNote pages (*.one);;All files (*)");
    for (const QString &f : files) importOneNote(f, sectionId);
}

void MainWindow::importOneNote(const QString &path, const QString &sectionId) {
    const QString section = sectionId.isEmpty() ? m_panes->currentSection() : sectionId;
    if (section.isEmpty()) { toast("Make a section first"); return; }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { toast("That file could not be opened"); return; }
    if (f.size() > 500ll * 1024 * 1024) { toast("That file is too large (over 500 MB)"); return; }
    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const QList<one::Page> pages = one::read(f.readAll(), &error);
    const QString name = QFileInfo(path).completeBaseName();
    QString into = section, first;
    QStringList lost;
    if (pages.size() > 1) into = m_lib->addItem("section", m_lib->item(section).value("parentId").toString(), name);
    for (const one::Page &p : pages) {
        QJsonObject extra;
        if (p.created > 0) extra.insert("createdAt", p.created);
        const QString id = m_lib->addItem("page", into, p.title.isEmpty() ? pages.size() == 1 ? name : "Untitled page" : p.title, extra);
        if (id.isEmpty()) continue;
        m_lib->saveLocal(Kind::Doc, {{"id", id}, {"paper", p.paper}, {"strokes", p.strokes}, {"blocks", p.blocks}, {"images", p.images}, {"pdfs", QJsonArray()}});
        if (first.isEmpty()) first = id;
        for (const QString &x : p.lost) if (!lost.contains(x)) lost << x;
    }
    QApplication::restoreOverrideCursor();
    if (first.isEmpty()) { QMessageBox::information(this, "OneNote", error.isEmpty() ? "The pages could not be saved" : error); return; }
    openPage(first);
    if (lost.isEmpty()) toast(pages.size() == 1 ? "The page is here" : QString("%1 pages are here").arg(pages.size()));
    else QMessageBox::information(this, "OneNote", "The pages are here, without:\n\n" + QStringList(lost.mid(0, 12)).join("\n") + (lost.size() > 12 ? "\n…" : ""));
}

void MainWindow::print() {
    PageView *v = view();
    if (v->pageId().isEmpty()) return;
    v->save();
    QPrinter printer(QPrinter::HighResolution);
    QString name = m_lib->item(v->pageId()).value("title").toString();
    static const QRegularExpression bad("[^\\p{L}\\p{N} ._-]");
    name.remove(bad);
    printer.setDocName(name.trimmed().isEmpty() ? "SHIORI page" : name.trimmed());
    printer.setPageLayout(QPageLayout(QPageSize(QPageSize::A4),
                                      v->paper().value("orient").toString() == "l" ? QPageLayout::Landscape : QPageLayout::Portrait,
                                      QMarginsF(0, 0, 0, 0)));
    printer.setFullPage(true);
    QMenu m(this);
    QAction *pdf = m.addAction(Theme::get().icon("pdf"), "Save as PDF…");
    QAction *paper = m.addAction(Theme::get().icon("print"), "Print…");
    QAction *picked = m.exec(QCursor::pos());
    if (picked == pdf) {
        const QString path = QFileDialog::getSaveFileName(this, "Save as PDF", QDir::home().filePath(printer.docName() + ".pdf"), "PDF (*.pdf)");
        if (path.isEmpty()) return;
        printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(path);
        printPage(m_lib, *v, printer);
        toast("Saved " + QFileInfo(path).fileName());
    } else if (picked == paper) {
        QPrintDialog dialog(&printer, this);
        dialog.setOption(QAbstractPrintDialog::PrintPageRange);
        if (dialog.exec() == QDialog::Accepted) printPage(m_lib, *v, printer);
    }
}

void MainWindow::toast(const QString &text) {
    m_toast->setText(text);
    m_toast->adjustSize();
    m_toast->move((centralWidget()->width() - m_toast->width()) / 2, centralWidget()->height() - m_toast->height() - 24);
    m_toast->show();
    m_toast->raise();
    m_toastTimer.start();
}

// ---------------------------------------------------------------- tray and closing

void MainWindow::buildTray() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
    m_tray = new QSystemTrayIcon(windowIcon(), this);
    m_tray->setToolTip("SHIORI — sync server");
    auto *m = new QMenu(this);
    m->addAction("Open SHIORI", this, &MainWindow::showFromTray);
    m->addSeparator();
    m->addAction("Quit (stops syncing)", this, &MainWindow::quit);
    m_tray->setContextMenu(m);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) showFromTray();
    });
    m_tray->show();
}

void MainWindow::showFromTray() {
    setWindowState(windowState() & ~Qt::WindowMinimized); // as large as it was
    show();
    raise();
    activateWindow();
}

// Back to what it was before: a window, or one as large as the screen.
void MainWindow::toggleFullScreen() {
    setWindowState(windowState() ^ Qt::WindowFullScreen);
}

void MainWindow::quit() {
    if (!readyToQuit()) { showFromTray(); return; }
    m_quitting = true;
    close();
    qApp->quit();
}

bool MainWindow::readyToQuit() {
    saveAll();
    while (!m_lib->flush()) {
        const auto answer = QMessageBox::warning(this, "Not everything is saved",
                                                 "Some pages could not be written to the disk (is it full?).\n"
                                                 "If you quit now, what you wrote on them last is lost.",
                                                 QMessageBox::Retry | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Retry);
        if (answer == QMessageBox::Discard) return true;
        if (answer != QMessageBox::Retry) return false;
    }
    return true;
}

void MainWindow::saveAll() {
    for (PageView *p : {m_main, m_side})
        if (p) p->save();
    saveToolState(m_tools);
    Theme::get().prefs().setValue("window/geometry", saveGeometry());
    Theme::get().prefs().setValue("panes/mode", m_shownMode);
    Theme::get().prefs().sync();
    m_lib->flush();
    m_lib->flushConfig();
}

// Put away in the tray or minimized for a while: what can be drawn or read again is let go.
// The program stays running all day as the sync server, so this is most of its life.
void MainWindow::trimMemory() {
    if (isVisible() && !isMinimized()) return;
    for (PageView *p : {m_main, m_side})
        if (p) p->trimMemory();
    dropPictures();
    skin::trim();
    PdfStore::get().trim();
    m_lib->trimCache();
    QPixmapCache::clear();
#ifdef Q_OS_WIN
    _heapmin();
    SetProcessWorkingSetSize(GetCurrentProcess(), SIZE_T(-1), SIZE_T(-1));
#endif
}

void MainWindow::hideEvent(QHideEvent *e) {
    m_trimTimer.start();
    QMainWindow::hideEvent(e);
}

void MainWindow::changeEvent(QEvent *e) {
    if (e->type() == QEvent::WindowStateChange && isMinimized()) m_trimTimer.start();
    if (e->type() == QEvent::WindowStateChange)
        if (QToolButton *b = m_buttons.value("full")) b->setChecked(isFullScreen());
    QMainWindow::changeEvent(e);
}

void MainWindow::closeEvent(QCloseEvent *e) {
    saveAll();
    if (!m_quitting && m_tray && Theme::get().prefs().value("server/tray", true).toBool()) {
        hide();
        e->ignore();
        if (!m_saidTray) {
            m_saidTray = true;
            m_tray->showMessage("SHIORI", "Still syncing in the tray. Right-click the icon to quit.");
        }
        return;
    }
    if (!m_quitting && !readyToQuit()) { e->ignore(); return; }
    e->accept();
    qApp->quit();
}

} // namespace sn
