#include "library.h"
#include "backupfile.h"
#include "parallel.h"
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThread>
#include <algorithm>

namespace sn {

double nowMs() { return double(QDateTime::currentMSecsSinceEpoch()); }

QString newId() {
    const QString t = QString::number(QDateTime::currentMSecsSinceEpoch(), 36).right(5);
    static const char chars[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    QString r;
    for (int i = 0; i < 7; ++i) r += QLatin1Char(chars[QRandomGenerator::global()->bounded(36)]);
    return t + r;
}

bool isSafeId(const QString &id) {
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_-]{1,60}$"));
    // names Windows keeps for devices can not be file names
    static const QRegularExpression reserved(QStringLiteral("^(con|prn|aux|nul|com[0-9]|lpt[0-9])$"),
                                             QRegularExpression::CaseInsensitiveOption);
    return re.match(id).hasMatch() && !reserved.match(id).hasMatch();
}

bool isNewer(const QJsonObject &a, double bUpdatedAt, const QString &bDev) {
    const double ua = a.value("updatedAt").toDouble();
    return ua > bUpdatedAt || (ua == bUpdatedAt && a.value("dev").toString() > bDev);
}

bool writeAtomic(const QString &path, const QByteArray &bytes) {
    // the file may be held for a moment (our own backup reading it, a virus scanner): try again
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (attempt) QThread::msleep(30);
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly)) continue;
        if (f.write(bytes) != bytes.size()) { f.cancelWriting(); continue; }
        if (f.commit()) return true;
    }
    return false;
}

QJsonObject defaultPaper() {
    return {{"rule", "lines-college"}, {"color", "blue"}, {"a4", false}, {"orient", "p"},
            {"margin", true}, {"bg", QJsonValue::Null}};
}

enum class Read { Ok, Missing, Locked, Damaged };

static QByteArray readBytes(const QString &path, Read *how) {
    QFile f(path);
    // held for a moment by another program (a virus scanner, a cloud drive): try again
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (attempt) QThread::msleep(30);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = f.readAll();
            *how = f.error() == QFileDevice::NoError ? Read::Ok : Read::Locked;
            return bytes;
        }
        if (!f.exists()) { *how = Read::Missing; return {}; }
    }
    *how = Read::Locked;
    return {};
}

static QJsonObject readObject(const QString &path, Read *how) {
    const QByteArray bytes = readBytes(path, how);
    if (*how != Read::Ok) return {};
    QJsonParseError err;
    const QJsonDocument d = QJsonDocument::fromJson(bytes, &err);
    if (err.error == QJsonParseError::NoError && d.isObject()) return d.object();
    *how = Read::Damaged;
    return {};
}

Library::Library(QObject *parent) : QObject(parent) {
    m_writer.setMaxThreadCount(1);
    m_backup.setMaxThreadCount(1);
    m_backup.setThreadPriority(QThread::LowPriority);
    m_cfgTimer.setSingleShot(true);
    m_cfgTimer.setInterval(300);
    connect(&m_cfgTimer, &QTimer::timeout, this, &Library::flushConfig);
    m_retryTimer.setSingleShot(true);
    m_retryTimer.setInterval(5000);
    connect(&m_retryTimer, &QTimer::timeout, this, [this] {
        for (auto it = m_pending.begin(); it != m_pending.end(); ++it)
            if (it->state->load() == 2) writeLater(it.key(), *it);
    });
}

Library::~Library() {
    m_stopBackup = true; // an unfinished backup is dropped, and made at the next start
    m_backup.waitForDone();
    flush();
    if (m_cfgTimer.isActive()) flushConfig();
}

static QString makeCode() {
    auto part = [] { return QRandomGenerator::system()->bounded(100000, 999999); };
    return QStringLiteral("%1-%2").arg(part()).arg(part());
}

static QByteArray compact(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

static QByteArray wrapped(qint64 rev, const QByteArray &rec) {
    return "{\"rec\":" + rec + ",\"rev\":" + QByteArray::number(rev) + '}';
}

// The record inside a stored file, as the text it already is. Written {"rec":…,"rev":n} here, and
// {"rev":n,"rec":…} by the Node server; anything else is read as JSON.
static QByteArray recordIn(const QByteArray &file) {
    auto digits = [&](qsizetype from, qsizetype to) {
        if (from >= to) return false;
        for (qsizetype i = from; i < to; ++i)
            if (file[i] < '0' || file[i] > '9') return false;
        return true;
    };
    if (file.startsWith("{\"rec\":{") && file.endsWith('}')) {
        const qsizetype end = file.lastIndexOf(",\"rev\":");
        if (end > 7 && digits(end + 7, file.size() - 1) && file[end - 1] == '}') return file.mid(7, end - 7);
    } else if (file.startsWith("{\"rev\":") && file.endsWith("}}")) {
        const qsizetype at = file.indexOf(",\"rec\":{");
        if (digits(7, at)) return file.mid(at + 7, file.size() - at - 8);
    }
    const QJsonObject rec = QJsonDocument::fromJson(file).object().value("rec").toObject();
    return rec.isEmpty() ? QByteArray() : compact(rec);
}

bool Library::flush() {
    m_writer.waitForDone();
    for (auto it = m_pending.begin(); it != m_pending.end();) {
        if (it->state->load() == 1 || writeAtomic(recPath(Kind::Doc, it.key()), wrapped(it->rev, compact(it->rec)))) it = m_pending.erase(it);
        else ++it;
    }
    return m_pending.isEmpty();
}

bool Library::open(const QString &dir, QString *error) {
    m_stopBackup = true;
    m_backup.waitForDone();
    flush();
    QDir d(dir);
    for (const char *sub : {"items", "docs", "files"}) {
        if (!d.mkpath(QLatin1String(sub))) {
            if (error) *error = QStringLiteral("Cannot create the data folder: %1").arg(dir);
            return false;
        }
    }
    m_dir = d.absolutePath();
    m_items.clear(); m_inside.clear(); m_itemIdx.clear(); m_docIdx.clear(); m_files.clear();
    trimCache(); m_problems.clear(); m_unread.clear();
    readConfig();

    // reading is shared between the cores: it is what starting up waits for
    struct Record { QString id; Stamp stamp; QJsonObject rec; Read how = Read::Ok; };
    Damage damage;
    for (Kind k : {Kind::Item, Kind::Doc}) {
        const QString sub = m_dir + (k == Kind::Item ? "/items" : "/docs");
        const auto names = QDir(sub).entryList({"*.json"}, QDir::Files);
        QList<Record> read(names.size());
        Record *slot = read.data();
        parallelFor(names.size(), [&](qsizetype i) {
            Record &r = slot[i];
            const QJsonObject wrap = readObject(sub + '/' + names.at(i), &r.how);
            const QJsonObject rec = wrap.value("rec").toObject();
            r.id = rec.value("id").toString();
            if (r.how == Read::Ok && !isSafeId(r.id)) r.how = Read::Damaged;
            r.stamp = {qint64(wrap.value("rev").toDouble()), rec.value("updatedAt").toDouble(), rec.value("dev").toString()};
            if (k == Kind::Item) r.rec = rec; // pages are not kept, only when and by whom they changed
        });
        for (qsizetype i = 0; i < read.size(); ++i) {
            const Record &r = read.at(i);
            const QString path = sub + '/' + names.at(i), named = names.at(i).chopped(5);
            if (r.how != Read::Ok) {
                if (r.how == Read::Damaged && setAside(path) && isSafeId(named)) (k == Kind::Item ? damage.items : damage.docs).insert(named);
                else m_problems << path;
                // held by another program just now: the page is there, and is read when it is asked for
                if (r.how == Read::Locked && k == Kind::Doc && isSafeId(named)) index(k).insert(named, {});
                continue;
            }
            // a copy left by a cloud drive ("name (1).json") must not take the place of the real one
            if (named != r.id && (QFile::exists(recPath(k, r.id)) || !QFile::rename(path, recPath(k, r.id)))) {
                m_problems << path;
                continue;
            }
            index(k).insert(r.id, r.stamp);
            if (k == Kind::Item) putItem(r.id, r.rec);
            m_rev = std::max(m_rev, r.stamp.rev);
        }
    }
    const auto metas = QDir(m_dir + "/files").entryList({"*.json"}, QDir::Files);
    for (const QString &name : metas) {
        Read how;
        const QString path = m_dir + "/files/" + name;
        const QJsonObject m = readObject(path, &how);
        const QString id = m.value("id").toString();
        if (how != Read::Ok || !isSafeId(id) || !QFile::exists(filePath(id))) {
            if (how == Read::Damaged && setAside(path) && isSafeId(name.chopped(5))) damage.files.insert(name.chopped(5));
            else m_problems << path;
            continue;
        }
        m_files.insert(id, m);
        m_rev = std::max(m_rev, qint64(m.value("rev").toDouble()));
    }
    if (!damage.items.isEmpty() || !damage.docs.isEmpty() || !damage.files.isEmpty()) repair(damage);
    flushConfig();
    return true;
}

// The pairing code is kept twice: without it every device would have to be connected again.
void Library::readConfig() {
    const QString path = m_dir + "/config.json";
    Read how, spareHow;
    const QJsonObject cfg = readObject(path, &how), spare = readObject(m_dir + "/config.bak.json", &spareHow);
    m_code = cfg.value("code").toString();
    m_spareCode = spare.value("code").toString();
    if (m_code.isEmpty()) m_code = m_spareCode;
    // (rev only ever grows: the records themselves tell where it had got to)
    m_rev = qint64(std::max(cfg.value("rev").toDouble(), spare.value("rev").toDouble()));
    if (!m_code.isEmpty()) return;
    m_code = makeCode();
    if (how == Read::Damaged && setAside(path)) m_problems << "config.json was damaged: the devices need the new pairing code";
}

void Library::flushConfig() {
    m_cfgTimer.stop();
    if (m_dir.isEmpty()) return;
    const QByteArray text = QJsonDocument(QJsonObject{{"code", m_code}, {"rev", m_rev}}).toJson(QJsonDocument::Indented);
    writeAtomic(m_dir + "/config.json", text);
    if (m_spareCode != m_code && writeAtomic(m_dir + "/config.bak.json", text)) m_spareCode = m_code;
}

// A damaged file is moved into "damaged", never written over: something may still be saved from it by hand.
bool Library::setAside(const QString &path) {
    const QFileInfo f(path);
    QDir d(m_dir);
    d.mkpath("damaged");
    return QFile::rename(path, d.filePath("damaged/" + f.dir().dirName() + '-' + f.completeBaseName() + '-'
                                          + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmsszzz") + ".json"));
}

// What was damaged is taken from the newest daily backup that has it. It keeps its old time, so a newer copy
// on another device still wins.
void Library::repair(Damage damage) {
    const QDir dir(m_dir + "/backups");
    const QStringList names = dir.entryList({"shadow-note-backup-*.json"}, QDir::Files, QDir::Name | QDir::Reversed);
    const auto total = damage.items.size() + damage.docs.size() + damage.files.size();
    for (const QString &name : names) {
        if (damage.items.isEmpty() && damage.docs.isEmpty() && damage.files.isEmpty()) break;
        BackupFile b;
        if (!b.open(dir.filePath(name))) continue;
        for (qsizetype i = 0; i < b.items() && !damage.items.isEmpty(); ++i) {
            const QJsonObject o = b.item(i);
            const QString id = o.value("id").toString();
            if (damage.items.contains(id) && store(Kind::Item, o)) damage.items.remove(id);
        }
        for (qsizetype i = 0; i < b.docs() && !damage.docs.isEmpty(); ++i) {
            if (std::none_of(damage.docs.cbegin(), damage.docs.cend(), [&](const QString &id) { return b.docMentions(i, id.toLatin1()); })) continue;
            const QJsonObject o = b.doc(i);
            const QString id = o.value("id").toString();
            if (damage.docs.contains(id) && store(Kind::Doc, o)) damage.docs.remove(id);
        }
        for (qsizetype i = 0; i < b.files() && !damage.files.isEmpty(); ++i) {
            const QJsonObject o = b.file(i);
            const QString id = o.value("id").toString();
            if (damage.files.contains(id) && takeFile(o, true)) damage.files.remove(id);
        }
    }
    // the bytes of a PDF whose description was damaged are still good without its name
    for (const QString &id : damage.files.values()) {
        const QFileInfo bin(filePath(id));
        if (!bin.exists()) continue;
        const QJsonObject meta{{"id", id}, {"name", "file.pdf"}, {"type", "application/pdf"}, {"size", double(bin.size())}, {"rev", double(m_rev + 1)}};
        if (!writeAtomic(m_dir + "/files/" + id + ".json", compact(meta))) continue;
        ++m_rev;
        m_files.insert(id, meta);
        damage.files.remove(id);
    }
    const auto left = damage.items.size() + damage.docs.size() + damage.files.size();
    if (left < total) m_problems << QString("%1 damaged files were brought back from the backups").arg(total - left);
    if (left) m_problems << QString("%1 damaged files are in no backup: they were moved to %2/damaged").arg(left).arg(m_dir);
}

void Library::newCode() {
    m_code = makeCode();
    flushConfig();
}

QString Library::recPath(Kind k, const QString &id) const {
    return m_dir + (k == Kind::Item ? "/items/" : "/docs/") + id + ".json";
}

QJsonObject Library::doc(const QString &id, bool keep) const {
    if (const auto p = m_pending.constFind(id); p != m_pending.constEnd()) return p->rec;
    if (const auto it = m_docCache.constFind(id); it != m_docCache.constEnd()) {
        const QJsonObject rec = it->rec;
        m_cacheOrder.removeOne(id);
        m_cacheOrder << id;
        return rec;
    }
    if (!m_docIdx.contains(id)) return {};
    Read how;
    const QByteArray bytes = readBytes(recPath(Kind::Doc, id), &how);
    const QJsonObject rec = QJsonDocument::fromJson(bytes).object().value("rec").toObject();
    if (rec.isEmpty()) {
        if (how != Read::Missing) m_unread.insert(id); // there is something in it: saveLocal() leaves it alone
        return {};
    }
    m_unread.remove(id);
    if (keep) remember(id, rec, bytes.size());
    return rec;
}

QByteArray Library::docJson(const QString &id) const {
    // still on its way to the disk (or it failed to get there): the copy in memory is the newer one
    if (const auto p = m_pending.constFind(id); p != m_pending.constEnd() && p->state->load() != 1) return compact(p->rec);
    if (!m_docIdx.contains(id)) return {};
    QFile f(recPath(Kind::Doc, id));
    return f.open(QIODevice::ReadOnly) ? recordIn(f.readAll()) : QByteArray();
}

std::function<QByteArray()> Library::docReader(const QString &id) const {
    if (const auto p = m_pending.constFind(id); p != m_pending.constEnd()) return [rec = p->rec] { return compact(rec); };
    return [path = recPath(Kind::Doc, id)] {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? recordIn(f.readAll()) : QByteArray();
    };
}

qint64 Library::docSize(const QString &id) const { return QFileInfo(recPath(Kind::Doc, id)).size(); }

void Library::remember(const QString &id, const QJsonObject &rec, qsizetype bytes) const {
    forget(id);
    m_docCache.insert(id, {rec, bytes});
    m_cacheOrder << id;
    m_cacheBytes += bytes;
    // the newest always stays, however large
    while (m_cacheOrder.size() > 1 && (m_cacheOrder.size() > 8 || m_cacheBytes > 24 * 1024 * 1024)) forget(QString(m_cacheOrder.first()));
}

void Library::forget(const QString &id) const {
    const auto it = m_docCache.constFind(id);
    if (it == m_docCache.constEnd()) return;
    m_cacheBytes -= it->bytes;
    m_docCache.remove(id);
    m_cacheOrder.removeOne(id);
}

void Library::trimCache() {
    m_docCache.clear();
    m_cacheOrder.clear();
    m_cacheBytes = 0;
}

// Encoded and written on the writer thread.
void Library::writeLater(const QString &id, Pending &p) {
    p.state = std::make_shared<std::atomic<int>>(0);
    m_writer.start([this, path = recPath(Kind::Doc, id), id, rev = p.rev, rec = p.rec, state = p.state] {
        const bool ok = writeAtomic(path, wrapped(rev, compact(rec)));
        state->store(ok ? 1 : 2);
        QMetaObject::invokeMethod(this, [this, id, state, ok] {
            const auto p = m_pending.find(id);
            if (p == m_pending.end() || p->state != state) return; // saved again since
            if (ok) { m_pending.erase(p); return; }
            m_retryTimer.start();
            if (!std::exchange(p->told, true)) emit writeFailed(id);
        }, Qt::QueuedConnection);
    });
}

bool Library::store(Kind k, const QJsonObject &rec, bool background, const QByteArray &json) {
    const QString id = rec.value("id").toString();
    const qint64 rev = m_rev + 1;
    if (k == Kind::Doc && background) {
        writeLater(id, *m_pending.insert(id, {rec, rev, {}}));
    } else {
        // an older copy still on its way must not land on top of this one
        if (k == Kind::Doc && m_pending.contains(id)) m_writer.waitForDone();
        const QByteArray text = json.isEmpty() ? compact(rec) : json;
        if (!writeAtomic(recPath(k, id), wrapped(rev, text))) return false;
        if (k == Kind::Doc) m_pending.remove(id);
    }
    m_rev = rev;
    index(k).insert(id, {rev, rec.value("updatedAt").toDouble(), rec.value("dev").toString()});
    if (k == Kind::Item) putItem(id, rec);
    else {
        forget(id); // read again if asked for; until written it is in m_pending
        m_unread.remove(id);
    }
    scheduleConfig();
    return true;
}

QJsonObject Library::stamped(Kind k, QJsonObject rec) const {
    // never older than what we replace, even if another device's clock runs ahead
    const auto cur = index(k).constFind(rec.value("id").toString());
    double t = nowMs();
    if (cur != index(k).constEnd()) t = std::max(t, cur->updatedAt + 1);
    rec.insert("updatedAt", t);
    rec.insert("dev", m_device);
    return rec;
}

bool Library::saveLocal(Kind k, QJsonObject rec) {
    const QString id = rec.value("id").toString();
    if (!isSafeId(id)) return false;
    if (k == Kind::Doc && m_unread.contains(id)) return false; // whoever changed it never saw what is in it
    if (!store(k, stamped(k, rec), true)) {
        emit writeFailed(id);
        return false;
    }
    emit localChanged(k, id);
    if (k == Kind::Item) emit treeChanged();
    return true;
}

bool Library::saveRemote(Kind k, const QJsonObject &rec, const QByteArray &json) {
    const QString id = rec.value("id").toString();
    if (!isSafeId(id)) return false;
    const auto cur = index(k).constFind(id);
    const bool have = cur != index(k).constEnd();
    const bool newer = !have || isNewer(rec, cur->updatedAt, cur->dev);
    // the same page changed on two devices: the copy that loses is put with the page's versions
    if (k == Kind::Doc && have && rec.value("dev").toString() != cur->dev) {
        const QJsonObject ours = doc(id, false);
        if (newer) keepVersion(ours, rec);
        else if (keepVersion(rec, ours)) emit versionKept(id);
    }
    if (!newer || !store(k, rec, false, json)) return false;
    if (k == Kind::Item && rec.value("purged").toInt()) dropVersions(id);
    emit remoteChanged(k, id);
    if (k == Kind::Item) emit treeChanged();
    return true;
}

// ---------------------------------------------------------------- versions

// Whether something on the page `lost` is not on the page `kept` any more. Another device usually only adds
// to a page, and then there is nothing to hold on to.
static bool loses(const QJsonObject &lost, const QJsonObject &kept) {
    for (const char *part : {"strokes", "blocks", "images", "pdfs"}) {
        auto key = [&](const QJsonObject &o) {
            const QString id = o.value("id").toString();
            // each version of the program writes the tags its own way; the words are what counts
            static const QRegularExpression tags("<[^>]*>|&nbsp;|\\s");
            if (*part == 'b') return id + ' ' + o.value("html").toString().remove(tags);
            return id.isEmpty() ? QString::fromUtf8(compact(o)) : id;
        };
        QSet<QString> there;
        for (const QJsonValue &v : kept.value(QLatin1String(part)).toArray()) there.insert(key(v.toObject()));
        for (const QJsonValue &v : lost.value(QLatin1String(part)).toArray())
            if (!there.contains(key(v.toObject()))) return true;
    }
    return false;
}

QString Library::versionDir(const QString &id) const { return m_dir + "/versions/" + id; }

bool Library::keepVersion(const QJsonObject &lost, const QJsonObject &kept) {
    const QString id = lost.value("id").toString();
    if (!isSafeId(id) || m_items.value(id).value("purged").toInt() || !loses(lost, kept)) return false;
    QDir d(versionDir(id));
    d.mkpath(".");
    static const QRegularExpression odd("[^A-Za-z0-9_-]");
    const QString name = QString::number(qint64(lost.value("updatedAt").toDouble())) + '-'
                         + lost.value("dev").toString().remove(odd).left(60) + ".json";
    if (d.exists(name) || !writeAtomic(d.filePath(name), compact(lost))) return false;
    const QStringList all = d.entryList({"*.json"}, QDir::Files, QDir::Time); // the one kept last comes first
    for (qsizetype i = 10; i < all.size(); ++i) d.remove(all.at(i));
    return true;
}

void Library::dropVersions(const QString &id) { QDir(versionDir(id)).removeRecursively(); }

QList<Library::Version> Library::versions(const QString &id) const {
    QList<Version> out;
    if (!isSafeId(id)) return out;
    const QDir d(versionDir(id));
    for (const QString &n : d.entryList({"*.json"}, QDir::Files)) {
        const qsizetype dash = n.indexOf('-');
        out << Version{id, n.mid(dash + 1).chopped(5), d.filePath(n), n.left(dash).toDouble()};
    }
    std::sort(out.begin(), out.end(), [](const Version &a, const Version &b) { return a.updatedAt > b.updatedAt; });
    return out;
}

QJsonObject Library::version(const Version &v) const {
    Read how;
    return readObject(v.file, &how);
}

bool Library::restoreVersion(const QString &page, const QJsonObject &old) {
    if (old.value("id").toString() != page) return false;
    keepVersion(doc(page, false), old);
    m_unread.remove(page); // this is how a page that can not be read is given up for an older copy
    if (!saveLocal(Kind::Doc, old)) return false;
    emit remoteChanged(Kind::Doc, page);
    return true;
}

// Old ones go after two months, and the oldest first when they take too much room.
void Library::pruneVersions(const QString &dir) {
    QList<QFileInfo> all;
    for (QDirIterator it(dir + "/versions", {"*.json"}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) all << it.nextFileInfo();
    std::sort(all.begin(), all.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });
    const QDateTime limit = QDateTime::currentDateTime().addDays(-60);
    qint64 room = 1024ll * 1024 * 1024;
    for (const QFileInfo &f : std::as_const(all))
        if ((room -= f.size()) < 0 || f.lastModified() < limit) QFile::remove(f.filePath());
}

QStringList Library::idsChangedSince(Kind k, qint64 since) const {
    QStringList out;
    const auto &idx = index(k);
    for (auto it = idx.constBegin(); it != idx.constEnd(); ++it)
        if (it->rev > since) out << it.key();
    return out;
}

// ---------------------------------------------------------------- tree

static bool byOrder(const QJsonObject &a, const QJsonObject &b) {
    const double x = a.value("order").toDouble(), y = b.value("order").toDouble();
    return x != y ? x < y : a.value("id").toString() < b.value("id").toString();
}

void Library::putItem(const QString &id, const QJsonObject &rec) {
    QJsonObject &mine = m_items[id];
    if (const auto in = m_inside.find(mine.value("parentId").toString()); in != m_inside.end()) in->remove(id);
    mine = rec;
    m_inside[rec.value("parentId").toString()].insert(id);
}

QList<QJsonObject> Library::children(const QString &parentId, const QStringList &types) const {
    QList<QJsonObject> out;
    const QSet<QString> inside = m_inside.value(parentId);
    for (const QString &id : inside) {
        const QJsonObject o = m_items.value(id);
        if (o.value("deleted").toBool() || o.value("purged").toInt()) continue;
        const QString t = o.value("type").toString();
        if (parentId.isEmpty() && t != "bag") continue;
        if (!types.isEmpty() && !types.contains(t)) continue;
        out << o;
    }
    std::sort(out.begin(), out.end(), byOrder);
    return out;
}

QList<QJsonObject> Library::deletedItems() const {
    QList<QJsonObject> out;
    for (const QJsonObject &o : m_items)
        if (o.value("deleted").toBool() && !o.value("purged").toInt()) out << o;
    std::sort(out.begin(), out.end(), [](const QJsonObject &a, const QJsonObject &b) {
        return a.value("updatedAt").toDouble() > b.value("updatedAt").toDouble();
    });
    return out;
}

bool Library::isInside(const QString &id, const QString &ancestorId) const {
    QString cur = id;
    for (int i = 0; i < 64 && !cur.isEmpty(); ++i) {
        if (cur == ancestorId) return true;
        cur = m_items.value(cur).value("parentId").toString();
    }
    return false;
}

bool Library::isAlive(const QString &id) const {
    QString cur = id;
    for (int i = 0; i < 64 && !cur.isEmpty(); ++i) {
        const auto it = m_items.constFind(cur);
        if (it == m_items.constEnd() || it->value("deleted").toBool()) return false;
        cur = it->value("parentId").toString();
    }
    return !id.isEmpty() && cur.isEmpty(); // not at the top after all that: things inside each other
}

QList<QJsonObject> Library::strays() const {
    QList<QJsonObject> out;
    for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it) {
        const QJsonObject &o = *it;
        if (o.value("deleted").toBool() || o.value("purged").toInt()) continue;
        const QString parent = o.value("parentId").toString(), type = o.value("type").toString();
        const QString above = m_items.value(parent).value("type").toString();
        // (a kind this version does not know is not lost: a newer one made it)
        if (type != "bag" && type != "group" && type != "book" && type != "section" && type != "page") continue;
        bool lost = parent.isEmpty() ? type != "bag" : !m_items.contains(parent) || (!above.isEmpty() && !canParent(above, type));
        // inside itself, by way of others
        QString cur = parent;
        for (int i = 0; i < 64 && !lost && !cur.isEmpty(); ++i) {
            lost = cur == it.key();
            const QJsonObject up = m_items.value(cur);
            if (up.value("deleted").toBool()) break;
            cur = up.value("parentId").toString();
        }
        if (lost) out << o;
    }
    std::sort(out.begin(), out.end(), byOrder);
    return out;
}

QJsonObject Library::ancestor(const QString &id, const QString &type) const {
    QString cur = id;
    for (int i = 0; i < 64 && !cur.isEmpty(); ++i) {
        const QJsonObject o = m_items.value(cur);
        if (o.value("type").toString() == type) return o;
        cur = o.value("parentId").toString();
    }
    return {};
}

QStringList Library::path(const QString &id) const {
    QStringList out;
    QString cur = id;
    for (int i = 0; i < 64 && !cur.isEmpty(); ++i) {
        const QJsonObject o = m_items.value(cur);
        if (o.isEmpty()) break;
        const QString t = o.value("title").toString();
        out.prepend(t.isEmpty() ? QStringLiteral("Untitled") : t);
        cur = o.value("parentId").toString();
    }
    return out;
}

bool Library::canParent(const QString &p, const QString &c) {
    if (p.isEmpty()) return c == "bag";
    if (p == "bag") return c == "book" || c == "group";
    if (p == "group") return c == "book" || c == "group";
    if (p == "book") return c == "section";
    if (p == "section") return c == "page";
    return false;
}

QString Library::addItem(const QString &type, const QString &parentId, const QString &title, const QJsonObject &extra) {
    const auto sibs = children(parentId);
    const double order = sibs.isEmpty() ? 1 : sibs.last().value("order").toDouble() + 1;
    QJsonObject o{{"id", newId()}, {"type", type},
                  {"parentId", parentId.isEmpty() ? QJsonValue() : QJsonValue(parentId)},
                  {"order", order}, {"title", title.left(200)}, {"color", QJsonValue::Null},
                  {"collapsed", false}, {"deleted", false}, {"createdAt", nowMs()}};
    for (auto it = extra.begin(); it != extra.end(); ++it) o.insert(it.key(), it.value());
    const QString id = o.value("id").toString();
    return saveLocal(Kind::Item, o) ? id : QString();
}

void Library::setField(const QString &id, const QString &key, const QJsonValue &value) {
    QJsonObject o = m_items.value(id);
    if (o.isEmpty() || o.value(key) == value) return;
    o.insert(key, value);
    saveLocal(Kind::Item, o);
}

void Library::restore(const QString &id) {
    // restoring something inside a deleted parent brings the parents back too
    QString cur = id;
    for (int i = 0; i < 64 && !cur.isEmpty(); ++i) {
        if (m_items.value(cur).value("purged").toInt()) setField(cur, "purged", 0);
        setField(cur, "deleted", false);
        cur = m_items.value(cur).value("parentId").toString();
    }
    // what it was in is gone, or is inside it: it goes to a place of its own
    for (const QJsonObject &o : strays())
        if (isInside(id, o.value("id").toString())) {
            const QString type = o.value("type").toString();
            auto place = [this](const QString &kind, const QString &in) {
                for (const QJsonObject &c : children(in, {kind}))
                    if (c.value("title").toString() == "Recovered") return c.value("id").toString();
                return addItem(kind, in, "Recovered");
            };
            QString into = place("bag", {});
            if (type == "section" || type == "page") into = place("book", into);
            if (type == "page") into = place("section", into);
            QJsonObject back = o;
            const auto there = children(into);
            back.insert("parentId", into);
            back.insert("order", there.isEmpty() ? 1 : there.last().value("order").toDouble() + 1);
            saveLocal(Kind::Item, back);
            break;
        }
}

void Library::purge(const QString &id) {
    // The sync protocol has no hard delete: the item is hidden from the bin and its page emptied.
    QStringList all{id};
    QSet<QString> seen{id};
    for (qsizetype i = 0; i < all.size(); ++i)
        for (const QString &x : m_inside.value(all.at(i)))
            if (!seen.contains(x)) { seen.insert(x); all << x; }
    for (const QString &x : all) {
        QJsonObject o = m_items.value(x);
        o.insert("deleted", true);
        o.insert("purged", 1);
        saveLocal(Kind::Item, o);
        dropVersions(x);
        if (m_docIdx.contains(x)) {
            QJsonObject d = doc(x, false);
            for (const char *k : {"strokes", "blocks", "images", "pdfs"}) d.insert(QLatin1String(k), QJsonArray());
            saveLocal(Kind::Doc, d);
        }
    }
}

void Library::move(const QString &id, const QString &parentId, int at) {
    QJsonObject o = m_items.value(id);
    if (o.isEmpty()) return;
    if (!parentId.isEmpty() && isInside(parentId, id)) return; // never inside itself
    if (!canParent(m_items.value(parentId).value("type").toString(), o.value("type").toString())) return;
    auto sibs = children(parentId);
    sibs.removeIf([&](const QJsonObject &s) { return s.value("id").toString() == id; });
    const int i = at < 0 ? sibs.size() : std::min<int>(at, sibs.size());
    const double before = i > 0 ? sibs[i - 1].value("order").toDouble()
                                : (sibs.isEmpty() ? 0 : sibs.first().value("order").toDouble() - 2);
    const double after = i < sibs.size() ? sibs[i].value("order").toDouble() : before + 2;
    double order = (before + after) / 2;
    if (order <= before || order >= after) {
        // no room between them (two devices gave them one number): they are counted anew
        for (int k = 0; k < sibs.size(); ++k) setField(sibs[k].value("id").toString(), "order", k < i ? k + 1 : k + 2);
        order = i + 1;
    }
    o.insert("parentId", parentId.isEmpty() ? QJsonValue() : QJsonValue(parentId));
    o.insert("order", order);
    saveLocal(Kind::Item, o);
}

void Library::shift(const QString &id, int step) {
    const QJsonObject o = m_items.value(id);
    const auto sibs = children(o.value("parentId").toString());
    int i = -1;
    for (int k = 0; k < sibs.size(); ++k)
        if (sibs[k].value("id").toString() == id) i = k;
    const int j = i + step;
    if (i >= 0 && j >= 0 && j < sibs.size()) move(id, o.value("parentId").toString(), j);
}

int Library::liveCount(const QString &type) const {
    int n = 0;
    for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it)
        if (it->value("type").toString() == type && isAlive(it.key())) ++n;
    return n;
}

// ---------------------------------------------------------------- files

QString Library::filePath(const QString &id) const { return m_dir + "/files/" + id + ".bin"; }

QJsonObject Library::fileMeta(const QString &id) const {
    QJsonObject m = m_files.value(id);
    m.remove("rev");
    return m;
}

QStringList Library::filesChangedSince(qint64 since) const {
    QStringList out;
    for (auto it = m_files.constBegin(); it != m_files.constEnd(); ++it)
        if (qint64(it->value("rev").toDouble()) > since) out << it.key();
    return out;
}

bool Library::addFile(const QString &id, const QString &name, const QString &type, const QByteArray &bytes, bool local) {
    if (!isSafeId(id) || m_files.contains(id)) return false;
    if (!writeAtomic(filePath(id), bytes)) return false;
    const qint64 rev = m_rev + 1;
    const QJsonObject meta{{"id", id}, {"name", name.left(200)}, {"type", type.left(80)},
                           {"size", double(bytes.size())}, {"rev", rev}};
    if (!writeAtomic(m_dir + "/files/" + id + ".json", QJsonDocument(meta).toJson(QJsonDocument::Compact))) return false;
    m_rev = rev;
    m_files.insert(id, meta);
    scheduleConfig();
    if (local) emit localFile(id);
    else emit fileArrived(id);
    return true;
}

// A file as a backup holds it. Without its bytes there is nothing to store.
bool Library::takeFile(const QJsonObject &f, bool local) {
    const QByteArray data = QByteArray::fromBase64(f.value("data").toString().toLatin1());
    return !data.isEmpty() && addFile(f.value("id").toString(), f.value("name").toString("file"),
                                      f.value("type").toString("application/pdf"), data, local);
}

// ---------------------------------------------------------------- backups

// Everything a backup holds, gathered on the window's thread. Records are shared, not copied, and
// pages and PDFs are read one at a time while writing.
struct BackupJob {
    QString path;
    QJsonObject head;
    QList<QJsonObject> items;
    QList<QPair<QString, QJsonObject>> docs;  // the file, or the record itself while it is not written yet
    QList<QPair<QString, QJsonObject>> files; // the file and its description
};

static bool writeBackup(const BackupJob &job, const std::atomic<bool> &stop, int *leftOut = nullptr) {
    QSaveFile out(job.path);
    if (!out.open(QIODevice::WriteOnly)) return false;
    auto open = [](QByteArray object) { object.chop(1); return object; }; // without its closing brace
    out.write(open(compact(job.head)) + ",\"items\":[");
    for (qsizetype i = 0; i < job.items.size(); ++i) out.write((i ? "," : "") + compact(job.items.at(i)));
    out.write("],\"docs\":[");
    bool first = true;
    for (const auto &d : job.docs) {
        if (stop) return false; // nothing is kept of an unfinished one
        QByteArray json;
        if (!d.second.isEmpty()) json = compact(d.second);
        else if (QFile f(d.first); f.open(QIODevice::ReadOnly)) json = recordIn(f.readAll());
        if (json.isEmpty()) { if (leftOut) ++*leftOut; continue; }
        if (!first) out.write(",");
        out.write(json);
        first = false;
    }
    out.write("],\"files\":[");
    first = true;
    for (const auto &m : job.files) {
        QFile f(m.first);
        if (!f.open(QIODevice::ReadOnly)) { if (leftOut) ++*leftOut; continue; }
        out.write((first ? "" : ",") + open(compact(m.second)) + ",\"data\":\"");
        first = false;
        while (!f.atEnd()) {
            if (stop) return false;
            const QByteArray part = f.read(3 * 256 * 1024); // thirds join up into one base64 text
            if (part.isEmpty()) return false;
            out.write(part.toBase64());
        }
        out.write("\"}");
    }
    out.write("],\"settings\":{}}");
    return out.commit();
}

BackupJob Library::backupJob(const QString &path) const {
    BackupJob job;
    job.path = path;
    job.head = {{"app", "satchel-notes"}, {"v", 2},
                {"at", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}, {"device", m_device}};
    job.items = m_items.values();
    for (auto it = m_docIdx.constBegin(); it != m_docIdx.constEnd(); ++it) {
        const auto p = m_pending.constFind(it.key());
        const bool waiting = p != m_pending.constEnd() && p->state->load() != 1;
        job.docs << qMakePair(recPath(Kind::Doc, it.key()), waiting ? p->rec : QJsonObject());
    }
    for (auto it = m_files.constBegin(); it != m_files.constEnd(); ++it) {
        QJsonObject m = fileMeta(it.key());
        m.remove("size");
        job.files << qMakePair(filePath(it.key()), m);
    }
    return job;
}

bool Library::exportBackup(const QString &path, QString *error) const {
    const std::atomic<bool> never{false};
    int leftOut = 0;
    const bool ok = writeBackup(backupJob(path), never, &leftOut);
    if (error && !ok) *error = QStringLiteral("Could not write %1").arg(path);
    if (error && ok && leftOut) *error = QStringLiteral("Saved, but %1 pages or files could not be read and are not in it.").arg(leftOut);
    return ok;
}

bool Library::importBackup(const QString &path, int *restored, QString *error, const std::function<void(int)> &progress) {
    BackupFile b;
    if (!b.open(path)) {
        if (error) *error = QStringLiteral("This is not a Shadow Note backup, or it is not complete. Nothing was changed.");
        return false;
    }
    int n = 0;
    auto tell = [&, all = std::max<qsizetype>(1, b.files() + b.docs())](qsizetype done) { if (progress) progress(int(done * 100 / all)); };
    static const QStringList types{"bag", "group", "book", "section", "page"};
    QList<QJsonObject> items;
    QSet<QString> back; // emptied here by "Delete forever", and there in the backup
    for (qsizetype i = 0; i < b.items(); ++i) {
        const QJsonObject it = b.item(i);
        const QString id = it.value("id").toString();
        if (!isSafeId(id) || !types.contains(it.value("type").toString())) continue;
        if (m_items.value(id).value("purged").toInt() && !it.value("deleted").toBool()) back.insert(id);
        items << it;
    }
    for (qsizetype i = 0; i < b.files(); ++i) {
        tell(i);
        if (takeFile(b.file(i), true)) ++n;
    }
    for (qsizetype i = 0; i < b.docs(); ++i) {
        tell(b.files() + i);
        QJsonObject d = b.doc(i);
        const QString id = d.value("id").toString();
        if (!isSafeId(id)) continue;
        if (const auto cur = m_docIdx.constFind(id); cur != m_docIdx.constEnd()) {
            const bool newer = isNewer(d, cur->updatedAt, cur->dev);
            if (back.contains(id)) d = stamped(Kind::Doc, d);
            else if (cur->updatedAt == d.value("updatedAt").toDouble() && cur->dev == d.value("dev").toString()) continue;
            else {
                const QJsonObject ours = doc(id, false);
                keepVersion(newer ? ours : d, newer ? d : ours);
                if (!newer) continue;
            }
        }
        if (store(Kind::Doc, d)) { ++n; emit localChanged(Kind::Doc, id); emit remoteChanged(Kind::Doc, id); }
    }
    for (const QJsonObject &it : std::as_const(items)) {
        const QString id = it.value("id").toString();
        const QJsonObject mine = m_items.value(id);
        const bool wasDeleted = mine.value("deleted").toBool();
        const auto cur = m_itemIdx.constFind(id);
        const bool newer = cur == m_itemIdx.constEnd() || isNewer(it, cur->updatedAt, cur->dev);
        if (wasDeleted && !it.value("deleted").toBool()) { // deleted items come back
            QJsonObject o = newer ? it : mine;
            o.insert("deleted", false);
            o.remove("purged");
            if (saveLocal(Kind::Item, o)) ++n;
        } else if (newer && store(Kind::Item, it)) {
            ++n;
            emit localChanged(Kind::Item, id);
        }
    }
    tell(b.files() + b.docs());
    if (restored) *restored = n;
    emit treeChanged();
    return true;
}

void Library::autoBackup() {
    if (m_items.isEmpty() || m_backup.activeThreadCount()) return;
    QDir d(m_dir);
    d.mkpath("backups");
    d.cd("backups");
    const QString name = "shadow-note-backup-" + QDate::currentDate().toString("yyyy-MM-dd") + ".json";
    auto prune = [folder = d.path(), data = m_dir] {
        QDir dir(folder);
        for (const QString &n : spareBackups(dir.entryList({"shadow-note-backup-*.json"}, QDir::Files))) dir.remove(n);
        pruneVersions(data);
    };
    if (d.exists(name)) { m_backup.start(prune); return; }
    m_stopBackup = false;
    m_backup.start([this, prune, job = backupJob(d.filePath(name))] {
        if (writeBackup(job, m_stopBackup)) prune();
    });
}

} // namespace sn
