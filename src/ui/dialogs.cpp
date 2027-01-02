#include "dialogs.h"
#include "pickers.h"
#include "skin.h"
#include "theme.h"
#include "canvas/clip.h"
#include "canvas/code.h"
#include "core/backupfile.h"
#include "core/fold.h"
#include "core/parallel.h"
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDate>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QToolButton>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMutex>
#include <QPainter>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QFile>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace sn {

void saveToolState(const ToolState &t) {
    QSettings &p = Theme::get().prefs();
    p.setValue("tools/shape", t.shape);
    p.setValue("tools/eraser", t.eraser);
    p.setValue("tools/scribble", t.scribbleErase);
    p.setValue("tools/penDraws", t.penAlwaysDraws);
    p.setValue("tools/palm", t.palmRejection);
    p.setValue("tools/hand", t.hand);
    p.setValue("tools/textSize", t.textSize);
    p.setValue("tools/pen", t.pen);
}

void loadToolState(ToolState &t) {
    QSettings &p = Theme::get().prefs();
    t.shape = p.value("tools/shape", t.shape).toString();
    t.eraser = p.value("tools/eraser", t.eraser).toString();
    t.scribbleErase = p.value("tools/scribble", t.scribbleErase).toBool();
    t.penAlwaysDraws = p.value("tools/penDraws", t.penAlwaysDraws).toBool();
    t.palmRejection = p.value("tools/palm", t.palmRejection).toBool();
    t.hand = p.value("tools/hand", t.hand).toString();
    t.textSize = p.value("tools/textSize", t.textSize).toInt();
    t.pen = p.value("tools/pen", 0).toInt();
}

static QLabel *note(const QString &text) {
    auto *l = new QLabel(text);
    l->setObjectName("mute");
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}

static QPushButton *button(const QString &text, QLayout *to = nullptr) {
    auto *b = new QPushButton(text);
    b->setObjectName("flat");
    b->setAutoDefault(false);
    if (to) to->addWidget(b);
    return b;
}

static const char *kRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";

SettingsDialog::SettingsDialog(Library *lib, SyncServer *server, ToolState *tools, QWidget *parent) : QDialog(parent) {
    setWindowTitle("Settings");
    resize(660, 560);
    auto *top = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    top->addWidget(tabs);
    Theme &th = Theme::get();
    QSettings &prefs = th.prefs();

    // ---- appearance
    auto *look = new QWidget;
    auto *ll = new QVBoxLayout(look);
    ll->addWidget(new QLabel("Theme"));
    auto *themes = new QWidget;
    auto *grid = new QGridLayout(themes);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(6);
    auto *area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setStyleSheet("QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }");
    area->setWidget(themes);
    QList<QToolButton *> cards;
    int at = 0;
    bool pictures = false;
    for (const Palette &p : palettes()) {
        if (!pictures && Skin::of(p.id)) {
            pictures = true;
            at = (at + 3) / 4 * 4;
            grid->addWidget(new QLabel("With pictures"), at / 4, 0, 1, 4);
            at += 4;
        }
        auto *b = new QToolButton;
        b->setObjectName("tile");
        b->setText(QString(p.name).replace("&", "&&"));
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setIconSize(QSize(132, 92));
        b->setIcon(QIcon(pick::themeCard(p.id, th.mode() == p.id)));
        b->setProperty("theme", QString(p.id));
        b->setCursor(Qt::PointingHandCursor);
        grid->addWidget(b, at / 4, at % 4);
        ++at;
        cards << b;
        connect(b, &QToolButton::clicked, this, [id = QString(p.id)] { Theme::get().setMode(id); });
    }
    connect(&th, &Theme::changed, this, [cards] {
        for (QToolButton *b : cards) {
            const QString id = b->property("theme").toString();
            b->setIcon(QIcon(pick::themeCard(id.toLatin1().constData(), Theme::get().mode() == id)));
        }
    });
    ll->addWidget(area, 1);
    // the one in use is in sight
    QTimer::singleShot(0, area, [area, cards] {
        for (QToolButton *b : cards)
            if (b->property("theme").toString() == Theme::get().mode()) area->ensureWidgetVisible(b, 0, 30);
    });
    ll->addWidget(new QLabel("Accent colour"));
    auto *acc = new QHBoxLayout;
    // a look with pictures starts with a colour of its own: the way back to it
    auto *own = button({}, acc);
    own->setIconSize(QSize(24, 24));
    own->setToolTip("This theme's own colour");
    connect(own, &QPushButton::clicked, this, [] { if (const Skin *k = Theme::get().skin()) Theme::get().setAccent(k->accent.name()); });
    auto ownColour = [own] {
        const Skin *k = Theme::get().skin();
        own->setVisible(k != nullptr);
        if (k) own->setIcon(Theme::dot(k->accent, 20));
    };
    ownColour();
    connect(&th, &Theme::changed, own, ownColour);
    for (const auto &a : Theme::accents()) {
        auto *b = button({}, acc);
        b->setIcon(Theme::dot(QColor(a.second), 20));
        b->setIconSize(QSize(24, 24));
        b->setToolTip(a.first);
        connect(b, &QPushButton::clicked, this, [hex = a.second] { Theme::get().setAccent(hex); });
    }
    auto *custom = button("Custom…", acc);
    connect(custom, &QPushButton::clicked, this, [this] {
        const QColor c = QColorDialog::getColor(Theme::get().accent(), this, "Accent colour");
        if (c.isValid()) Theme::get().setAccent(c.name());
    });
    acc->addStretch();
    ll->addLayout(acc);
    tabs->addTab(look, "Appearance");

    // ---- server
    auto *srv = new QWidget;
    auto *sl = new QVBoxLayout(srv);
    sl->addWidget(note("This PC is your sync server. Enter the address and the pairing code in the app on the "
                       "iPad or the web (Settings › Sync)."));
    auto *code = new QLabel(lib->code());
    code->setTextInteractionFlags(Qt::TextSelectableByMouse);
    code->setStyleSheet("font-size:30px;font-weight:700;letter-spacing:2px;");
    auto *codeRow = new QHBoxLayout;
    codeRow->addWidget(code);
    codeRow->addStretch();
    auto *copy = button("Copy", codeRow);
    connect(copy, &QPushButton::clicked, this, [lib] { toClipboard(lib->code()); });
    auto *fresh = button("Make a new code", codeRow);
    connect(fresh, &QPushButton::clicked, this, [this, lib, server, code] {
        if (QMessageBox::question(this, "New pairing code", "Every device will need the new code. Continue?") != QMessageBox::Yes) return;
        lib->newCode();
        code->setText(lib->code());
        server->disconnectAll();
    });
    sl->addLayout(codeRow);
    auto *status = new QLabel;
    status->setWordWrap(true);
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    sl->addWidget(status);
    auto refresh = [status, server, lib] {
        QStringList urls;
        for (const QString &a : SyncServer::addresses()) urls << QString("ws://%1:%2").arg(a).arg(server->port());
        const QStringList devices = server->devices();
        status->setText(
            (server->isListening() ? QString("<b>Running</b> on port %1").arg(server->port())
                                   : "<b>Not running:</b> " + server->error().toHtmlEscaped())
            + "<br>On this network: " + (urls.isEmpty() ? "no network" : urls.join(", "))
            + "<br>Connected devices: " + (devices.isEmpty() ? "none" : devices.join(", ").toHtmlEscaped())
            + QString("<br>%1 pages · %2 PDF files").arg(lib->liveCount("page")).arg(lib->fileIds().size()));
    };
    refresh();
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, refresh);
    timer->start(2000);
    auto *portRow = new QHBoxLayout;
    portRow->addWidget(new QLabel("Port"));
    auto *port = new QSpinBox;
    port->setRange(1024, 65535);
    port->setValue(prefs.value("server/port", 8787).toInt());
    portRow->addWidget(port);
    auto *apply = button("Apply", portRow);
    connect(apply, &QPushButton::clicked, this, [server, port, refresh] {
        Theme::get().prefs().setValue("server/port", port->value());
        server->start(quint16(port->value()));
        refresh();
    });
    portRow->addStretch();
    sl->addLayout(portRow);
    sl->addWidget(note("<b>At home and away (Tailscale):</b> install Tailscale on this PC and on the iPad, then run "
                       "<code>tailscale serve --bg " + QString::number(port->value())
                       + "</code> here and use the https://…ts.net address it prints."));
    auto *tray = new QCheckBox("Keep running in the tray when the window is closed");
    tray->setChecked(prefs.value("server/tray", true).toBool());
    connect(tray, &QCheckBox::toggled, this, [](bool on) { Theme::get().prefs().setValue("server/tray", on); });
    sl->addWidget(tray);
#ifdef Q_OS_WIN
    auto *boot = new QCheckBox("Start with Windows (in the tray)");
    boot->setChecked(QSettings(kRunKey, QSettings::NativeFormat).contains("ShadowNote"));
    connect(boot, &QCheckBox::toggled, this, [](bool on) {
        QSettings run(kRunKey, QSettings::NativeFormat);
        if (on) run.setValue("ShadowNote", '"' + QDir::toNativeSeparators(qApp->applicationFilePath()) + "\" --tray");
        else run.remove("ShadowNote");
    });
    sl->addWidget(boot);
#endif
    sl->addStretch();
    tabs->addTab(srv, "Sync server");

    // ---- storage
    auto *st = new QWidget;
    auto *tl = new QVBoxLayout(st);
    tl->addWidget(note("Every page is its own file — your notes stay yours even without this app."));
    tl->addWidget(note("Data folder: " + QDir::toNativeSeparators(lib->dir())));
    auto *row = new QHBoxLayout;
    auto *openDir = button("Open the folder", row);
    connect(openDir, &QPushButton::clicked, this, [lib] { QDesktopServices::openUrl(QUrl::fromLocalFile(lib->dir())); });
    auto *change = button("Use another folder…", row);
    connect(change, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, "Choose a shadow-data folder");
        if (dir.isEmpty()) return;
        Theme::get().prefs().setValue("data/dir", dir);
        QMessageBox::information(this, "Data folder", "Close SHIORI (tray › Quit) and open it again to use:\n" + dir);
    });
    row->addStretch();
    tl->addLayout(row);
    tl->addWidget(note("To take over the old Node server: stop it, then choose its <b>server/shadow-data</b> folder here. "
                       "Its pairing code and notes are used as they are."));
    auto *row2 = new QHBoxLayout;
    auto *exp = button("Export backup…", row2);
    connect(exp, &QPushButton::clicked, this, [this, lib] {
        const QString name = "shadow-note-backup-" + QDate::currentDate().toString("yyyy-MM-dd") + ".json";
        const QString path = QFileDialog::getSaveFileName(this, "Export backup", QDir::home().filePath(name), "Backup (*.json)");
        if (path.isEmpty()) return;
        QString err;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const bool ok = lib->exportBackup(path, &err);
        QApplication::restoreOverrideCursor();
        QMessageBox::information(this, "Backup", ok && err.isEmpty() ? "Saved." : err);
    });
    auto *imp = button("Import backup…", row2);
    connect(imp, &QPushButton::clicked, this, [this, lib] {
        const QString path = QFileDialog::getOpenFileName(this, "Import backup", {}, "Backup (*.json)");
        if (path.isEmpty()) return;
        QString err;
        int n = 0;
        QProgressDialog wait("Restoring the backup…", {}, 0, 100, this);
        wait.setWindowTitle("Backup");
        wait.setWindowModality(Qt::ApplicationModal);
        wait.setMinimumDuration(400);
        const bool ok = lib->importBackup(path, &n, &err, [&wait](int percent) { wait.setValue(percent); });
        QMessageBox::information(this, "Backup", ok ? QString("%1 things restored.\n\nPages you changed after this backup stay as they are now. "
                                                                                                       "Their copies in the backup are under right-click › Older versions.").arg(n) : err);
    });
    row2->addStretch();
    tl->addLayout(row2);
    tl->addWidget(note("A dated backup is also made every day in the <b>backups</b> folder (the last 7 are kept, then one a week for a month, "
                       "then one a month for 3 months)."));
    if (!lib->problems().isEmpty())
        tl->addWidget(note("<b>Found at start:</b><br>" + lib->problems().mid(0, 12).join("<br>").toHtmlEscaped()));
    else
        tl->addWidget(note("Integrity check at start: all files were read."));
    tl->addStretch();
    tabs->addTab(st, "Storage");

    // ---- pen and input
    auto *in = new QWidget;
    auto *il = new QFormLayout(in);
    auto check = [&](const QString &text, bool ToolState::*field) {
        auto *c = new QCheckBox(text);
        c->setChecked(tools->*field);
        connect(c, &QCheckBox::toggled, this, [this, tools, field](bool on) {
            tools->*field = on;
            saveToolState(*tools);
            emit toolsChanged();
        });
        il->addRow(c);
    };
    check("The pen always draws, even while typing", &ToolState::penAlwaysDraws);
    check("Palm rejection", &ToolState::palmRejection);
    check("Scribble to erase", &ToolState::scribbleErase);
    auto combo = [&](const QString &label, const QList<QPair<QString, QString>> &items, const QString &now,
                     std::function<void(const QString &)> set) {
        auto *c = new QComboBox;
        for (const auto &i : items) c->addItem(i.first, i.second);
        c->setCurrentIndex(std::max(0, c->findData(now)));
        connect(c, &QComboBox::currentIndexChanged, this, [this, c, tools, set] {
            set(c->currentData().toString());
            saveToolState(*tools);
            emit toolsChanged();
        });
        il->addRow(label, c);
    };
    combo("Writing hand", {{"Right hand, below the line", "rb"}, {"Right hand, beside", "rs"}, {"Right hand, hooked above", "ra"},
                           {"Left hand, below the line", "lb"}, {"Left hand, beside", "ls"}, {"Left hand, hooked above", "la"}},
          tools->hand, [tools](const QString &v) { tools->hand = v; });
    combo("Eraser", {{"Whole stroke", "stroke"}, {"Part of a stroke", "part"}}, tools->eraser,
          [tools](const QString &v) { tools->eraser = v; });
    QList<QPair<QString, QString>> sizes;
    for (int s : {10, 11, 12, 14, 16, 18, 20, 22, 24, 28, 32, 40, 48}) sizes << qMakePair(QString::number(s), QString::number(s));
    combo("Default text size", sizes, QString::number(tools->textSize), [tools](const QString &v) { tools->textSize = v.toInt(); });
    tabs->addTab(in, "Pen and input");

    auto *done = new QPushButton("Done");
    done->setObjectName("primary");
    connect(done, &QPushButton::clicked, this, &QDialog::accept);
    top->addWidget(done, 0, Qt::AlignRight);
}

RecycleDialog::RecycleDialog(Library *lib, QWidget *parent) : QDialog(parent) {
    setWindowTitle("Recycle bin");
    resize(520, 440);
    auto *l = new QVBoxLayout(this);
    auto *list = new QListWidget;
    l->addWidget(list);
    auto fill = [lib, list] {
        list->clear();
        for (const QJsonObject &o : lib->deletedItems()) {
            const QString id = o.value("id").toString();
            auto *it = new QListWidgetItem(o.value("type").toString() + "  ·  " + lib->path(id).join("  ›  "), list);
            it->setData(Qt::UserRole, id);
        }
        // not deleted, but what they were in is gone: nowhere else would they be seen
        for (const QJsonObject &o : lib->strays()) {
            const QString title = o.value("title").toString();
            auto *it = new QListWidgetItem(o.value("type").toString() + "  ·  " + (title.isEmpty() ? "Untitled" : title) + "  (lost its place)", list);
            it->setToolTip("What it was in is missing. Restore puts it in a bag called Recovered.");
            it->setData(Qt::UserRole, o.value("id").toString());
        }
    };
    fill();
    auto *row = new QHBoxLayout;
    auto *restore = button("Restore", row);
    auto *purge = button("Delete forever", row);
    row->addStretch();
    auto *close = button("Close", row);
    l->addLayout(row);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(restore, &QPushButton::clicked, this, [lib, list, fill] {
        if (!list->currentItem()) return;
        lib->restore(list->currentItem()->data(Qt::UserRole).toString());
        fill();
    });
    connect(purge, &QPushButton::clicked, this, [this, lib, list, fill] {
        if (!list->currentItem()) return;
        if (QMessageBox::warning(this, "Delete forever",
                                 "“" + list->currentItem()->text() + "” and everything in it will be emptied on all your "
                                 "devices. This can not be undone.",
                                 QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
            return;
        lib->purge(list->currentItem()->data(Qt::UserRole).toString());
        fill();
    });
}

static QPixmap thumbnail(const QString &src, double w, double h, bool keep, bool light) {
    QPixmap px(150, 110);
    px.fill(light ? QColor("#ffffff") : QColor("#101012"));
    QPainter g(&px);
    const double k = std::min(140.0 / std::max(1.0, w), 100.0 / std::max(1.0, h));
    QJsonObject o{{"x", 75 - w * k / 2}, {"y", 55 - h * k / 2}, {"w", w * k}, {"h", h * k}, {"src", src}, {"tpl", 1}};
    if (keep) o.insert("keep", 1);
    paintImage(g, o, loadPicture(o, light, false).get()); // read for this small copy only, not held on to
    return px;
}

TemplatesDialog::TemplatesDialog(Library *lib, bool lightPage, QWidget *parent) : QDialog(parent) {
    setWindowTitle("Templates");
    resize(760, 560);
    auto *l = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    auto *search = new QLineEdit;
    search->setPlaceholderText("Search templates");
    auto *cat = new QComboBox;
    top->addWidget(search, 1);
    top->addWidget(cat);
    l->addLayout(top);
    auto *list = new QListWidget;
    list->setViewMode(QListView::IconMode);
    list->setMovement(QListView::Static);
    list->setResizeMode(QListView::Adjust);
    list->setIconSize(QSize(150, 110));
    list->setGridSize(QSize(172, 156));
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setWordWrap(true);
    l->addWidget(list, 1);
    l->addWidget(note("Double-click to put it on the page. Select several and press Remove to hide them."));
    auto *row = new QHBoxLayout;
    auto *removeBtn = button("Remove", row);
    auto *deleteBtn = button("Delete for good", row);
    row->addStretch();
    auto *placeBtn = new QPushButton("Place on page");
    placeBtn->setObjectName("primary");
    row->addWidget(placeBtn);
    l->addLayout(row);

    QFile f(":/templates.json");
    f.open(QIODevice::ReadOnly);
    const QJsonObject data = QJsonDocument::fromJson(f.readAll()).object();
    const QJsonArray builtIn = data.value("templates").toArray();
    cat->addItem("All categories", "");
    const QList<QPair<QString, QString>> cats{{"m", "Maths & graphs"}, {"k", "K-maps & tables"}, {"g", "Logic gates"},
                                              {"esp", "ESP & boards"}, {"sen", "Sensors"}, {"act", "Actuators"},
                                              {"dsp", "Displays"}, {"pwr", "Power & wireless"}, {"sym", "Circuit symbols"},
                                              {"mine", "My templates"}, {"removed", "Removed"}};
    for (const auto &c : cats) cat->addItem(c.second, c.first);

    // the drawings come a few at a time once the window is up, so that it opens at once
    QPixmap empty(150, 110);
    empty.fill(lightPage ? QColor("#ffffff") : QColor("#101012"));
    const QIcon blank(empty);
    constexpr int kDrawn = Qt::UserRole + 1;
    auto *later = new QTimer(this);
    later->setSingleShot(true);
    connect(later, &QTimer::timeout, this, [=] {
        QElapsedTimer busy;
        busy.start();
        for (int i = 0; i < list->count(); ++i) {
            QListWidgetItem *it = list->item(i);
            if (it->data(kDrawn).toBool()) continue;
            const QVariantList d = it->data(Qt::UserRole).toList();
            it->setIcon(QIcon(thumbnail(d[1].toString(), d[2].toDouble(), d[3].toDouble(), d[4].toBool(), lightPage)));
            it->setData(kDrawn, true);
            if (busy.elapsed() >= 12) { later->start(0); return; }
        }
    });

    auto fill = [=] {
        list->clear();
        later->start(0);
        const QJsonObject doc = lib->doc("tpl-lib");
        QStringList hidden;
        for (const QJsonValue &v : doc.value("tl").toArray()) hidden << v.toString();
        const QString want = cat->currentData().toString(), q = search->text().trimmed();
        auto add = [&](const QString &id, const QString &name, const QString &c, const QString &src, double w, double h,
                       bool keep, bool removed, bool mine) {
            if (want == "removed" ? !removed : removed || (!want.isEmpty() && want != c)) return;
            if (!q.isEmpty() && !name.contains(q, Qt::CaseInsensitive)) return;
            auto *it = new QListWidgetItem(blank, name, list);
            it->setData(Qt::UserRole, QVariantList{id, src, w, h, keep, mine});
        };
        for (const QJsonValue &v : builtIn) {
            const QJsonObject t = v.toObject();
            const QString src = "data:image/svg+xml;base64," + QString::fromLatin1(t.value("svg").toString().toUtf8().toBase64());
            add(t.value("id").toString(), t.value("name").toString(), t.value("cat").toString(), src, t.value("w").toDouble(),
                t.value("h").toDouble(), t.value("keep").toInt(), hidden.contains(t.value("id").toString()), false);
        }
        for (const QJsonValue &v : doc.value("images").toArray()) {
            const QJsonObject t = v.toObject();
            add(t.value("id").toString(), t.value("name").toString("My template"), "mine", t.value("src").toString(),
                t.value("w").toDouble(200), t.value("h").toDouble(150), t.value("keep").toInt(), t.value("gone").toInt(), true);
        }
        removeBtn->setText(want == "removed" ? "Restore" : "Remove");
        deleteBtn->setVisible(want == "removed");
    };

    auto change = [=](bool forGood) {
        const bool restoring = cat->currentData().toString() == "removed" && !forGood;
        const auto selected = list->selectedItems();
        if (selected.isEmpty()) return;
        if (forGood && QMessageBox::question(this, "Delete templates", "Delete your selected templates for good? "
                                             "Built-in ones only stay hidden.") != QMessageBox::Yes) return;
        QJsonObject doc = lib->doc("tpl-lib");
        if (doc.isEmpty()) doc = {{"id", "tpl-lib"}};
        QJsonArray images = doc.value("images").toArray();
        QStringList hidden;
        for (const QJsonValue &v : doc.value("tl").toArray()) hidden << v.toString();
        for (QListWidgetItem *it : selected) {
            const QVariantList d = it->data(Qt::UserRole).toList();
            const QString id = d[0].toString();
            if (!d[5].toBool()) {
                if (restoring) hidden.removeAll(id);
                else if (!hidden.contains(id)) hidden << id;
                continue;
            }
            for (int i = images.size() - 1; i >= 0; --i) {
                QJsonObject o = images[i].toObject();
                if (o.value("id").toString() != id) continue;
                if (forGood) { images.removeAt(i); continue; }
                if (restoring) o.remove("gone");
                else o.insert("gone", 1);
                images[i] = o;
            }
        }
        doc.insert("images", images);
        doc.insert("tl", QJsonArray::fromStringList(hidden));
        lib->saveLocal(Kind::Doc, doc);
        fill();
    };

    auto put = [=] {
        QListWidgetItem *it = list->currentItem();
        if (!it || cat->currentData().toString() == "removed") return;
        const QVariantList d = it->data(Qt::UserRole).toList();
        emit place(d[1].toString(), d[2].toDouble(), d[3].toDouble(), d[4].toBool());
        accept();
    };
    connect(search, &QLineEdit::textChanged, this, fill);
    connect(cat, &QComboBox::currentIndexChanged, this, fill);
    connect(list, &QListWidget::itemDoubleClicked, this, put);
    connect(placeBtn, &QPushButton::clicked, this, put);
    connect(removeBtn, &QPushButton::clicked, this, [change] { change(false); });
    connect(deleteBtn, &QPushButton::clicked, this, [change] { change(true); });
    fill();
}

// A page as a small picture, on white paper.
static QPixmap pagePicture(const QJsonObject &page, QSize size, double ratio) {
    const rich::Style style{QColor("#1d1d1f"), QColor("#8a6a10"), QColor("#6e6e73"), 18, kTextLine};
    QList<Stroke> strokes;
    QRectF all(0, 0, 500, 300);
    for (const QJsonValue &v : page.value("strokes").toArray()) {
        strokes << Stroke::fromJson(v.toObject());
        all |= strokes.last().box;
    }
    const QJsonArray images = page.value("images").toArray();
    std::vector<std::pair<std::unique_ptr<QTextDocument>, QPointF>> texts;
    for (const QJsonValue &v : page.value("blocks").toArray()) {
        const QJsonObject b = v.toObject();
        auto doc = std::make_unique<QTextDocument>();
        rich::load(doc.get(), b.value("html").toString(), ownStyle(b, style));
        for (const QJsonValue &i : images)
            if (i.toObject().value("in") == b.value("id")) rich::givePicture(doc.get(), i.toObject());
        code::dress(doc.get(), true);
        doc->setTextWidth(std::max(60.0, b.value("w").toDouble(300)));
        const QPointF at(b.value("x").toDouble(), b.value("y").toDouble());
        all |= QRectF(at, doc->size());
        texts.emplace_back(std::move(doc), at);
    }
    QList<QJsonObject> pdfs;
    for (const QJsonValue &v : page.value("pdfs").toArray()) pdfs << v.toObject();
    const QList<PdfRect> sheets = pdfRects(pdfs, false);
    for (const QJsonValue &i : images) all |= imageRect(i.toObject());
    for (const PdfRect &r : sheets) all |= r.rect;

    QPixmap px(size * ratio);
    px.setDevicePixelRatio(ratio);
    px.fill(Qt::white);
    QPainter g(&px);
    g.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    // a very long page is shown from its top
    const double k = std::min(size.width() / (all.right() + 20), 1.0);
    g.scale(k, k);
    for (const PdfRect &r : sheets) {
        g.fillRect(r.rect, QColor("#ececef"));
        g.drawText(r.rect, Qt::AlignCenter, "PDF");
    }
    for (const QJsonValue &i : images)
        if (const QJsonObject o = i.toObject(); !standsInText(o)) paintImage(g, o, loadPicture(o, true, false).get());
    for (const auto &t : texts) {
        g.save();
        g.translate(t.second);
        QAbstractTextDocumentLayout::PaintContext c;
        c.palette.setColor(QPalette::Text, style.ink);
        code::paintCards(&g, t.first.get(), true, false);
        t.first->documentLayout()->draw(&g, c);
        g.restore();
    }
    for (const Stroke &s : std::as_const(strokes)) {
        g.setOpacity(s.hl ? 0.38 : 1);
        paintStroke(g, s, style.ink);
    }
    return px;
}

VersionsDialog::VersionsDialog(Library *lib, const QString &page, QWidget *parent) : QDialog(parent) {
    const QString title = lib->item(page).value("title").toString();
    setWindowTitle("Older versions of “" + (title.isEmpty() ? "Untitled page" : title) + "”");
    resize(820, 560);
    auto *l = new QVBoxLayout(this);
    l->addWidget(note("When a page changes on two devices, the newest copy is shown and the other is kept here. "
                      "Bringing one back keeps the page as it is now here too."));
    auto *middle = new QHBoxLayout;
    auto *list = new QListWidget;
    list->setFixedWidth(270);
    auto *preview = new QLabel;
    preview->setObjectName("preview");
    preview->setAlignment(Qt::AlignCenter);
    preview->setMinimumSize(500, 400);
    middle->addWidget(list);
    middle->addWidget(preview, 1);
    l->addLayout(middle, 1);
    auto *row = new QHBoxLayout;
    auto *back = button("Bring this one back", row);
    auto *look = button("Look in the daily backups", row);
    row->addStretch();
    auto *close = button("Close", row);
    l->addLayout(row);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);

    auto records = std::make_shared<QHash<QListWidgetItem *, QJsonObject>>(); // those found in backups
    auto versions = std::make_shared<QHash<QListWidgetItem *, Library::Version>>();
    auto seen = std::make_shared<QSet<QString>>(); // the same copy is in many backups
    auto add = [=](double at, const QString &dev, const QString &from) -> QListWidgetItem * {
        const QString key = QString::number(qint64(at)) + dev;
        if (seen->contains(key)) return nullptr;
        seen->insert(key);
        const QString who = dev == lib->device() ? "this PC" : dev.startsWith("ipad", Qt::CaseInsensitive) ? "iPad" : "another device";
        auto *it = new QListWidgetItem(QLocale().toString(QDateTime::fromMSecsSinceEpoch(qint64(at)), "d MMM yyyy, HH:mm") + "\n" + who + from, list);
        return it;
    };
    seen->insert(QString::number(qint64(lib->updatedAt(Kind::Doc, page))) + lib->doc(page, false).value("dev").toString());
    for (const Library::Version &v : lib->versions(page))
        if (auto *it = add(v.updatedAt, v.dev, {})) versions->insert(it, v);

    auto record = [=](QListWidgetItem *it) {
        return versions->contains(it) ? lib->version(versions->value(it)) : records->value(it);
    };
    auto show = [=, this] {
        QListWidgetItem *it = list->currentItem();
        back->setEnabled(it);
        if (it) preview->setPixmap(pagePicture(record(it), {500, 440}, devicePixelRatioF()));
        else preview->setText(list->count() ? QString() : "No older copy of this page is kept.\nThe daily backups may have one.");
    };
    connect(list, &QListWidget::currentItemChanged, this, show);
    list->setCurrentRow(0);
    show();
    connect(back, &QPushButton::clicked, this, [=, this] {
        QListWidgetItem *it = list->currentItem();
        if (!it) return;
        if (lib->restoreVersion(page, record(it))) accept();
        else QMessageBox::warning(this, "Older versions", "This copy could not be brought back. The page is as it was.");
    });

    // the backups are large: they are gone through on another thread, the newest first
    struct Found {
        QMutex lock;
        QList<QPair<QString, QJsonObject>> docs; // the date of the backup, and the page in it
        std::atomic<bool> stop{false}, done{false};
    };
    auto found = std::make_shared<Found>();
    connect(this, &QObject::destroyed, [found] { found->stop = true; });
    connect(look, &QPushButton::clicked, this, [=, this] {
        look->setEnabled(false);
        look->setText("Looking…");
        QThreadPool::globalInstance()->start([found, page, folder = lib->dir() + "/backups"] {
            const QDir d(folder);
            for (const QString &name : d.entryList({"shadow-note-backup-*.json"}, QDir::Files, QDir::Name | QDir::Reversed)) {
                BackupFile b;
                if (found->stop) break;
                if (!b.open(d.filePath(name))) continue;
                for (qsizetype i = 0; i < b.docs() && !found->stop; ++i) {
                    if (!b.docMentions(i, page.toLatin1())) continue;
                    const QJsonObject o = b.doc(i);
                    if (o.value("id").toString() != page) continue;
                    QMutexLocker hold(&found->lock);
                    found->docs << qMakePair(name.mid(19, 10), o);
                    break;
                }
            }
            found->done = true;
        });
        auto *poll = new QTimer(this);
        connect(poll, &QTimer::timeout, this, [=] {
            const bool done = found->done;
            QMutexLocker hold(&found->lock);
            for (const auto &[date, doc] : std::exchange(found->docs, {}))
                if (auto *it = add(doc.value("updatedAt").toDouble(), doc.value("dev").toString(), ", in the backup of " + date)) records->insert(it, doc);
            if (!list->currentItem()) list->setCurrentRow(0);
            if (!done) return;
            look->setText("All backups were searched");
            poll->stop();
        });
        poll->start(100);
    });
}

SearchDialog::SearchDialog(Library *lib, QWidget *parent) : QDialog(parent) {
    setWindowTitle("Search");
    resize(560, 480);
    auto *l = new QVBoxLayout(this);
    auto *edit = new QLineEdit;
    edit->setPlaceholderText("Search titles and typed text in all books");
    l->addWidget(edit);
    auto *list = new QListWidget;
    l->addWidget(list, 1);
    auto *status = note({});
    status->setObjectName("status");
    l->addWidget(status);

    // Titles are at hand. The text of every page is read once, on other threads, when the dialog opens.
    struct Hit { QString page, block, text, folded, where; };
    struct Index {
        QList<Hit> titles, words;
        std::atomic<bool> stop{false}, done{false}; // `words` belongs to the reader until done
    };
    auto index = std::make_shared<Index>();
    struct Source { QString id, where; std::function<QByteArray()> read; };
    QList<Source> sources;
    for (const QString &id : lib->ids(Kind::Item)) {
        const QJsonObject o = lib->item(id);
        const QString type = o.value("type").toString();
        if ((type != "page" && type != "section" && type != "book") || !lib->isAlive(id)) continue;
        const QString where = lib->path(id).join("  ›  "), title = o.value("title").toString();
        index->titles.append({id, {}, title, foldText(title), where});
        if (type != "book" && lib->has(Kind::Doc, id)) sources.append({id, where, lib->docReader(id)});
    }
    std::sort(index->titles.begin(), index->titles.end(), [](const Hit &a, const Hit &b) { return a.where < b.where; });
    std::sort(sources.begin(), sources.end(), [](const Source &a, const Source &b) { return a.where < b.where; });
    connect(this, &QObject::destroyed, [index] { index->stop = true; });
    QThreadPool::globalInstance()->start([index, sources] {
        QList<QList<Hit>> of(sources.size());
        QList<Hit> *slot = of.data();
        parallelFor(sources.size(), [&](qsizetype i) {
            if (index->stop) return;
            const Source &s = sources.at(i);
            const QByteArray text = s.read();
            if (!text.contains("\"html\"")) return; // only handwriting: nothing to read in it
            for (const QJsonValue &v : QJsonDocument::fromJson(text).object().value("blocks").toArray()) {
                const QString html = v.toObject().value("html").toString();
                static const QRegularExpression first("data-id=\"([A-Za-z0-9_-]+)\"");
                const QString words = rich::plainText(html);
                slot[i].append({s.id, first.match(html).captured(1), words, foldText(words), s.where});
            }
        });
        for (const QList<Hit> &h : std::as_const(of)) index->words += h;
        index->done = true;
    });
    auto search = [=] {
        list->clear();
        const QString want = foldText(edit->text().trimmed());
        const bool done = index->done;
        if (want.isEmpty()) { status->clear(); return; }
        qsizetype n = 0;
        auto through = [&](const QList<Hit> &hits) {
            for (const Hit &h : hits) {
                const qsizetype at = h.folded.indexOf(want);
                if (at < 0 || ++n > 200) continue;
                QList<int> places;
                foldText(h.text, &places);
                const QString snippet = h.text.mid(std::max(0, places.at(at) - 30), 90).simplified();
                auto *it = new QListWidgetItem(snippet + "\n" + h.where, list);
                it->setData(Qt::UserRole, h.page);
                it->setData(Qt::UserRole + 1, h.block);
            }
        };
        through(index->titles);
        if (done) through(index->words);
        if (list->count()) list->setCurrentRow(0);
        status->setText(!done ? "Reading the pages…" : !n ? "Nothing was found." : n > 200 ? QString("The first 200 of %1 results. Type more to narrow them down.").arg(n)
                              : n == 1 ? "1 result" : QString("%1 results").arg(n));
    };
    auto *wait = new QTimer(this); // for a pause in the typing
    wait->setSingleShot(true);
    wait->setInterval(120);
    connect(wait, &QTimer::timeout, this, search);
    connect(edit, &QLineEdit::textChanged, wait, qOverload<>(&QTimer::start));
    auto *reading = new QTimer(this);
    connect(reading, &QTimer::timeout, this, [=] {
        if (!index->done) return;
        reading->stop();
        if (!edit->text().isEmpty()) search();
    });
    reading->start(50);
    auto go = [=, this] {
        if (wait->isActive()) { wait->stop(); search(); } // Enter right after the last letter
        QListWidgetItem *it = list->currentItem();
        if (!it) return;
        const QString id = it->data(Qt::UserRole).toString();
        if (lib->item(id).value("type").toString() != "book") emit open(id, it->data(Qt::UserRole + 1).toString());
        else {
            const auto s = lib->children(id, {"section"});
            if (!s.isEmpty()) emit open(s.first().value("id").toString(), {});
        }
        accept();
    };
    connect(list, &QListWidget::itemActivated, this, go);
    connect(edit, &QLineEdit::returnPressed, this, go);
    edit->setFocus();
}

} // namespace sn
