// Settings (with the server panel), Recycle bin, templates and search.
#pragma once
#include "canvas/pageview.h"
#include "sync/syncserver.h"
#include <QDialog>

namespace sn {

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    SettingsDialog(Library *lib, SyncServer *server, ToolState *tools, QWidget *parent);

signals:
    void toolsChanged();
};

class RecycleDialog : public QDialog {
    Q_OBJECT
public:
    RecycleDialog(Library *lib, QWidget *parent);
};

/// Older copies of one page: those another device's changes replaced, and those in the daily backups.
class VersionsDialog : public QDialog {
    Q_OBJECT
public:
    VersionsDialog(Library *lib, const QString &page, QWidget *parent);
};

class TemplatesDialog : public QDialog {
    Q_OBJECT
public:
    TemplatesDialog(Library *lib, bool lightPage, QWidget *parent);

signals:
    void place(const QString &src, double w, double h, bool keep);
};

class SearchDialog : public QDialog {
    Q_OBJECT
public:
    SearchDialog(Library *lib, QWidget *parent);

signals:
    void open(const QString &page, const QString &block);
};

void saveToolState(const ToolState &t);
void loadToolState(ToolState &t);

} // namespace sn
