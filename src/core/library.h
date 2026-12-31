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
#include <QSet>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <atomic>
#include <functional>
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

    /// Opens (or creates) a data folder. Damaged files are moved to <dir>/damaged and taken from the newest
    /// daily backup that has them; problems() tells what happened.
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
    /// The same, to be called on another thread later on.
    std::function<QByteArray()> docReader(const QString &id) const;
    qint64 docSize(const QString &id) const; // on disk, to size messages by
    void trimCache();                        // forget the pages kept at hand
    /// The page is there but could not be read. Nothing is saved over it.
    bool unreadable(const QString &id) const { return m_unread.contains(id); }
    double updatedAt(Kind k, const QString &id) const { return index(k).value(id).updatedAt; }
    QStringList idsChangedSince(Kind k, qint64 since) const;
    QStringList ids(Kind k) const { return index(k).keys(); }
    /// A change made on this PC: stamped with the time and this device, stored and announced.
    bool saveLocal(Kind k, QJsonObject rec);
    /// A record from another device: stored only if newer than ours.
    /// `json`: the record already written out as text, if the caller has it.
    bool saveRemote(Kind k, const QJsonObject &rec, const QByteArray &json = {});

    // --- older copies of a page ---
    struct Version {
        QString page, dev, file;
        double updatedAt = 0;
    };
    /// Copies another device's change replaced, or that arrived too late to win. The newest first.
    QList<Version> versions(const QString &id) const;
    QJsonObject version(const Version &v) const;
    /// Makes an older copy the page again; what it replaces is kept as a version itself.
    bool restoreVersion(const Version &v) { return restoreVersion(v.page, version(v)); }
    bool restoreVersion(const QString &page, const QJsonObject &old);

    // --- tree ---
    QList<QJsonObject> children(const QString &parentId, const QStringList &types = {}) const;
    QList<QJsonObject> deletedItems() const;
    /// Things that are in no bag and in no bin: what they were in is missing, or they are inside each other.
    /// Only the outermost ones; restore() puts them back.
    QList<QJsonObject> strays() const;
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
    /// `progress` is told how far it is, in percent.
    bool importBackup(const QString &path, int *restored, QString *error = nullptr, const std::function<void(int)> &progress = {});
    /// One dated backup a day in <dir>/backups; spareBackups() tells which stay. Written on another thread.
    void autoBackup();
    void waitForBackup() { m_backup.waitForDone(); }

signals:
    /// Stored on this PC by the user (to be sent to the other devices).
    void localChanged(sn::Kind kind, const QString &id);
    void localFile(const QString &id);
    /// Arrived from another device (or a backup).
    void remoteChanged(sn::Kind kind, const QString &id);
    void fileArrived(const QString &id);
    /// A copy of a page that lost against a newer one was kept.
    void versionKept(const QString &id);
    /// The tree (names, order, colours…) changed, whoever did it.
    void treeChanged();
    /// Something could not be written. A page stays in memory and is tried again every few seconds and on quit.
    void writeFailed(const QString &id);

private:
    struct Stamp { qint64 rev = 0; double updatedAt = 0; QString dev; };
    const QHash<QString, Stamp> &index(Kind k) const { return k == Kind::Item ? m_itemIdx : m_docIdx; }
    QHash<QString, Stamp> &index(Kind k) { return k == Kind::Item ? m_itemIdx : m_docIdx; }
    /// `background`: encode and write on the writer thread (pages saved while you work).
    bool store(Kind k, const QJsonObject &rec, bool background = false, const QByteArray &json = {});
    struct Damage { QSet<QString> items, docs, files; };
    void readConfig();
    bool setAside(const QString &path);
    void repair(Damage damage);
    QJsonObject stamped(Kind k, QJsonObject rec) const;
    bool takeFile(const QJsonObject &f, bool local);
    BackupJob backupJob(const QString &path) const;
    /// `lost` gives way to `kept`: held on to if it has something the other has not.
    bool keepVersion(const QJsonObject &lost, const QJsonObject &kept);
    void dropVersions(const QString &id);
    QString versionDir(const QString &id) const;
    static void pruneVersions(const QString &dir);
    void remember(const QString &id, const QJsonObject &rec, qsizetype bytes) const;
    void forget(const QString &id) const;
    QString recPath(Kind k, const QString &id) const;
    void scheduleConfig() { if (!m_cfgTimer.isActive()) m_cfgTimer.start(); }

    QString m_dir, m_device, m_code, m_spareCode;
    qint64 m_rev = 0;
    QHash<QString, QJsonObject> m_items;
    QHash<QString, QSet<QString>> m_inside; // what is in each item, so a list is made without going through all
    void putItem(const QString &id, const QJsonObject &rec);
    QHash<QString, Stamp> m_itemIdx, m_docIdx;
    QHash<QString, QJsonObject> m_files; // includes rev
    struct Cached { QJsonObject rec; qsizetype bytes = 0; };
    mutable QHash<QString, Cached> m_docCache; // pages read lately, up to a budget
    mutable QStringList m_cacheOrder;          // least recently used first
    mutable qsizetype m_cacheBytes = 0;
    QStringList m_problems;
    mutable QSet<QString> m_unread;            // pages whose file is there but can not be read
    QTimer m_cfgTimer, m_retryTimer;

    struct Pending {
        QJsonObject rec;
        qint64 rev;
        std::shared_ptr<std::atomic<int>> state; // 0 waiting, 1 written, 2 failed
        bool told = false;                       // that it failed
    };
    void writeLater(const QString &id, Pending &p);
    QHash<QString, Pending> m_pending; // pages not yet known to be on disk
    QThreadPool m_writer;              // one thread, so writes keep their order
    QThreadPool m_backup;
    std::atomic<bool> m_stopBackup{false};
};

} // namespace sn
