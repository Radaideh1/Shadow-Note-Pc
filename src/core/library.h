// The library on disk: the same "shadow-data" layout as the sync server.
//   items/<id>.json, docs/<id>.json   = {"rev": n, "rec": {...}}
//   files/<id>.bin + files/<id>.json  = {id,name,type,size,rev}
//   config.json                       = {"code": "...", "rev": n}
// Records stay raw QJsonObjects, so fields this version does not know survive a save.
#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <atomic>
#include <memory>

namespace sn {

enum class Kind { Item, Doc };

QString newId();
bool isSafeId(const QString &id);
double nowMs();
/// Which of two copies of the same record wins (same rule on every version).
bool isNewer(const QJsonObject &a, double bUpdatedAt, const QString &bDev);
bool writeAtomic(const QString &path, const QByteArray &bytes);
struct BackupJob;
QJsonObject defaultPaper();

class Library : public QObject {
    Q_OBJECT
public:
    explicit Library(QObject *parent = nullptr);
    ~Library() override;

    /// Opens (or creates) a data folder. Unreadable files are skipped and listed in problems().
    bool open(const QString &dir, QString *error = nullptr);
    QString dir() const { return m_dir; }
    QString device() const { return m_device; }
    void setDevice(const QString &d) { m_device = d; }
    QStringList problems() const { return m_problems; }

    // --- pairing and revisions ---
    QString code() const { return m_code; }
    void newCode();
    qint64 rev() const { return m_rev; }

    // --- records ---
    bool has(Kind k, const QString &id) const { return index(k).contains(id); }
    QJsonObject item(const QString &id) const { return m_items.value(id); }
    /// `keep`: hold on to it for next time (not wanted when every page is gone through once).
    QJsonObject doc(const QString &id, bool keep = true) const;
    /// A page as JSON text: copied from its file as it is, without building it in memory.
    QByteArray docJson(const QString &id) const;
    qint64 docSize(const QString &id) const; // on disk, to size messages by
    void trimCache();                        // forget the pages kept at hand
    double updatedAt(Kind k, const QString &id) const { return index(k).value(id).updatedAt; }
    QStringList idsChangedSince(Kind k, qint64 since) const;
    QStringList ids(Kind k) const { return index(k).keys(); }
    /// A change made on this PC: stamped with the time and this device, stored and announced.
    bool saveLocal(Kind k, QJsonObject rec);
    /// A record from another device: stored only if newer than ours.
    /// `json`: the record already written out as text, if the caller has it.
    bool saveRemote(Kind k, const QJsonObject &rec, const QByteArray &json = {});

    // --- tree ---
    QList<QJsonObject> children(const QString &parentId, const QStringList &types = {}) const;
    QList<QJsonObject> deletedItems() const;
    bool isInside(const QString &id, const QString &ancestor) const;
    /// False when the item or anything above it is in the Recycle bin (or missing).
    bool isAlive(const QString &id) const;
    QJsonObject ancestor(const QString &id, const QString &type) const;
    QStringList path(const QString &id) const;
    QString addItem(const QString &type, const QString &parentId, const QString &title, const QJsonObject &extra = {});
    void setField(const QString &id, const QString &key, const QJsonValue &value);
    void remove(const QString &id) { setField(id, QStringLiteral("deleted"), true); }
    void restore(const QString &id);
    void purge(const QString &id);
    void move(const QString &id, const QString &parentId, int index = -1);
    void shift(const QString &id, int step);
    static bool canParent(const QString &parentType, const QString &childType);

    // --- files (PDF bytes) ---
    bool hasFile(const QString &id) const { return m_files.contains(id); }
    QJsonObject fileMeta(const QString &id) const; // {id,name,type,size}
    QStringList fileIds() const { return m_files.keys(); }
    QStringList filesChangedSince(qint64 since) const;
    QString filePath(const QString &id) const;
    /// Files are never overwritten: the same id is the same file.
    bool addFile(const QString &id, const QString &name, const QString &type, const QByteArray &bytes, bool local);

    int liveCount(const QString &type) const;
    void flushConfig();
    /// Waits until every page is on disk (a write that failed is tried once more). False if one still is not.
    bool flush();

    // --- backups (the web app's backup format) ---
    bool exportBackup(const QString &path, QString *error = nullptr) const;
    bool importBackup(const QString &path, int *restored, QString *error = nullptr);
    /// One dated backup a day in <dir>/backups, the last `keep` are kept. Written on another thread.
    void autoBackup(int keep = 14);
    void waitForBackup() { m_backup.waitForDone(); }

signals:
    /// Stored on this PC by the user (to be sent to the other devices).
    void localChanged(sn::Kind kind, const QString &id);
    void localFile(const QString &id);
    /// Arrived from another device (or a backup).
    void remoteChanged(sn::Kind kind, const QString &id);
    void fileArrived(const QString &id);
    /// The tree (names, order, colours…) changed, whoever did it.
    void treeChanged();
    /// A page could not be written; it stays in memory and is tried again on the next save and on quit.
    void writeFailed(const QString &id);

private:
    struct Stamp { qint64 rev = 0; double updatedAt = 0; QString dev; };
    const QHash<QString, Stamp> &index(Kind k) const { return k == Kind::Item ? m_itemIdx : m_docIdx; }
    QHash<QString, Stamp> &index(Kind k) { return k == Kind::Item ? m_itemIdx : m_docIdx; }
    /// `background`: encode and write on the writer thread (pages saved while you work).
    bool store(Kind k, const QJsonObject &rec, bool background = false, const QByteArray &json = {});
    BackupJob backupJob(const QString &path) const;
    void remember(const QString &id, const QJsonObject &rec, qsizetype bytes) const;
    void forget(const QString &id) const;
    QString recPath(Kind k, const QString &id) const;
    void scheduleConfig() { if (!m_cfgTimer.isActive()) m_cfgTimer.start(); }

    QString m_dir, m_device, m_code;
    qint64 m_rev = 0;
    QHash<QString, QJsonObject> m_items;
    QHash<QString, Stamp> m_itemIdx, m_docIdx;
    QHash<QString, QJsonObject> m_files; // includes rev
    struct Cached { QJsonObject rec; qsizetype bytes = 0; };
    mutable QHash<QString, Cached> m_docCache; // pages read lately, up to a budget
    mutable QStringList m_cacheOrder;          // least recently used first
    mutable qsizetype m_cacheBytes = 0;
    QStringList m_problems;
    QTimer m_cfgTimer;

    struct Pending {
        QJsonObject rec;
        qint64 rev;
        std::shared_ptr<std::atomic<int>> state; // 0 waiting, 1 written, 2 failed
    };
    QHash<QString, Pending> m_pending; // pages not yet known to be on disk
    QThreadPool m_writer;              // one thread, so writes keep their order
    QThreadPool m_backup;
    std::atomic<bool> m_stopBackup{false};
};

} // namespace sn
