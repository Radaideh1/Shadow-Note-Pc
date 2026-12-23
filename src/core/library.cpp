#include "library.h"
#include "parallel.h"
#include <QDate>
#include <QDateTime>
#include <QDir>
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

static QJsonObject readObject(const QString &path, bool *ok = nullptr) {
    QFile f(path);
    if (ok) *ok = false;
    if (!f.open(QIODevice::ReadOnly)) return {};
    QJsonParseError err;
    const QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !d.isObject()) return {};
    if (ok) *ok = true;
    return d.object();
}

Library::Library(QObject *parent) : QObject(parent) {
    m_writer.setMaxThreadCount(1);
    m_backup.setMaxThreadCount(1);
    m_backup.setThreadPriority(QThread::LowPriority);
    m_cfgTimer.setSingleShot(true);
    m_cfgTimer.setInterval(300);
    connect(&m_cfgTimer, &QTimer::timeout, this, &Library::flushConfig);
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
    m_items.clear(); m_itemIdx.clear(); m_docIdx.clear(); m_files.clear();
    trimCache(); m_problems.clear();

    const QJsonObject cfg = readObject(m_dir + "/config.json");
    m_code = cfg.value("code").toString();
    m_rev = qint64(cfg.value("rev").toDouble());
    if (m_code.isEmpty()) m_code = makeCode();

    // reading is shared between the cores: it is what starting up waits for
    struct Read { QString id; Stamp stamp; QJsonObject rec; bool ok = false; };
    for (Kind k : {Kind::Item, Kind::Doc}) {
        const QString sub = m_dir + (k == Kind::Item ? "/items" : "/docs");
        const auto names = QDir(sub).entryList({"*.json"}, QDir::Files);
        QList<Read> read(names.size());
        Read *slot = read.data();
        parallelFor(names.size(), [&](qsizetype i) {
            bool ok = false;
            const QJsonObject wrap = readObject(sub + '/' + names.at(i), &ok);
            const QJsonObject rec = wrap.value("rec").toObject();
            Read &r = slot[i];
            r.id = rec.value("id").toString();
            r.ok = ok && isSafeId(r.id);
            r.stamp = {qint64(wrap.value("rev").toDouble()), rec.value("updatedAt").toDouble(), rec.value("dev").toString()};
            if (k == Kind::Item) r.rec = rec; // pages are not kept, only when and by whom they changed
        });
        for (qsizetype i = 0; i < read.size(); ++i) {
            const Read &r = read.at(i);
            if (!r.ok) { m_problems << sub + '/' + names.at(i); continue; }
            index(k).insert(r.id, r.stamp);
            if (k == Kind::Item) m_items.insert(r.id, r.rec);
            m_rev = std::max(m_rev, r.stamp.rev);
        }
    }
    const auto metas = QDir(m_dir + "/files").entryList({"*.json"}, QDir::Files);
    for (const QString &name : metas) {
        bool ok = false;
        const QJsonObject m = readObject(m_dir + "/files/" + name, &ok);
        const QString id = m.value("id").toString();
        if (!ok || !isSafeId(id) || !QFile::exists(filePath(id))) { m_problems << m_dir + "/files/" + name; continue; }
        m_files.insert(id, m);
        m_rev = std::max(m_rev, qint64(m.value("rev").toDouble()));
    }
    flushConfig();
    return true;
}

void Library::flushConfig() {
    m_cfgTimer.stop();
    if (m_dir.isEmpty()) return;
    writeAtomic(m_dir + "/config.json",
                QJsonDocument(QJsonObject{{"code", m_code}, {"rev", m_rev}}).toJson(QJsonDocument::Indented));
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
    QFile f(recPath(Kind::Doc, id));
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray bytes = f.readAll();
    const QJsonObject rec = QJsonDocument::fromJson(bytes).object().value("rec").toObject();
    if (rec.isEmpty()) return {};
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

bool Library::store(Kind k, const QJsonObject &rec, bool background, const QByteArray &json) {
    const QString id = rec.value("id").toString();
    const qint64 rev = m_rev + 1;
    if (k == Kind::Doc && background) {
        auto state = std::make_shared<std::atomic<int>>(0);
        m_pending.insert(id, {rec, rev, state});
        const QString path = recPath(k, id);
        m_writer.start([this, path, id, rev, rec, state] {
            const bool ok = writeAtomic(path, wrapped(rev, compact(rec)));
            state->store(ok ? 1 : 2);
            QMetaObject::invokeMethod(this, [this, id, state, ok] {
                const auto p = m_pending.constFind(id);
                if (p == m_pending.constEnd() || p->state != state) return; // saved again since
                if (ok) m_pending.remove(id);
                else emit writeFailed(id);
            }, Qt::QueuedConnection);
        });
    } else {
        // an older copy still on its way must not land on top of this one
        if (k == Kind::Doc && m_pending.contains(id)) m_writer.waitForDone();
        const QByteArray text = json.isEmpty() ? compact(rec) : json;
        if (!writeAtomic(recPath(k, id), wrapped(rev, text))) return false;
        if (k == Kind::Doc) m_pending.remove(id);
    }
    m_rev = rev;
    index(k).insert(id, {rev, rec.value("updatedAt").toDouble(), rec.value("dev").toString()});
    if (k == Kind::Item) m_items.insert(id, rec);
    else forget(id); // read again if asked for; until written it is in m_pending
    scheduleConfig();
    return true;
}

bool Library::saveLocal(Kind k, QJsonObject rec) {
    const QString id = rec.value("id").toString();
    if (!isSafeId(id)) return false;
    // never older than what we replace, even if another device's clock runs ahead
    const auto cur = index(k).constFind(id);
    double t = nowMs();
    if (cur != index(k).constEnd()) t = std::max(t, cur->updatedAt + 1);
    rec.insert("updatedAt", t);
    rec.insert("dev", m_device);
    if (!store(k, rec, true)) return false;
    emit localChanged(k, id);
    if (k == Kind::Item) emit treeChanged();
    return true;
}

bool Library::saveRemote(Kind k, const QJsonObject &rec, const QByteArray &json) {
    const QString id = rec.value("id").toString();
    if (!isSafeId(id)) return false;
    const auto cur = index(k).constFind(id);
    if (cur != index(k).constEnd() && !isNewer(rec, cur->updatedAt, cur->dev)) return false;
    if (!store(k, rec, false, json)) return false;
    emit remoteChanged(k, id);
    if (k == Kind::Item) emit treeChanged();
    return true;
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

QList<QJsonObject> Library::children(const QString &parentId, const QStringList &types) const {
    QList<QJsonObject> out;
    for (const QJsonObject &o : m_items) {
        if (o.value("deleted").toBool() || o.value("purged").toInt()) continue;
        if (o.value("parentId").toString() != parentId) continue;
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
    return !id.isEmpty();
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
        setField(cur, "deleted", false);
        cur = m_items.value(cur).value("parentId").toString();
    }
}

void Library::purge(const QString &id) {
    // The sync protocol has no hard delete: the item is hidden from the bin and its page emptied.
    QStringList all{id};
    for (int i = 0; i < all.size(); ++i)
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it)
            if (it->value("parentId").toString() == all[i] && !all.contains(it.key())) all << it.key();
    for (const QString &x : all) {
        QJsonObject o = m_items.value(x);
        o.insert("deleted", true);
        o.insert("purged", 1);
        saveLocal(Kind::Item, o);
        if (m_docIdx.contains(x)) {
            QJsonObject d = doc(x);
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
    o.insert("parentId", parentId.isEmpty() ? QJsonValue() : QJsonValue(parentId));
    o.insert("order", (before + after) / 2);
    saveLocal(Kind::Item, o);
}

void Library::shift(const QString &id, int step) {
    const QJsonObject o = m_items.value(id);
    const auto sibs = children(o.value("parentId").toString());
    int i = -1;
    for (int k = 0; k < sibs.size(); ++k)
        if (sibs[k].value("id").toString() == id) i = k;
    const int j = i + step;
    if (i < 0 || j < 0 || j >= sibs.size()) return;
    QJsonObject a = sibs[i], b = sibs[j];
    const double oa = a.value("order").toDouble(), ob = b.value("order").toDouble();
    a.insert("order", ob);
    b.insert("order", oa == ob ? ob + step * 0.5 : oa);
    saveLocal(Kind::Item, a);
    saveLocal(Kind::Item, b);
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

static bool writeBackup(const BackupJob &job, const std::atomic<bool> &stop) {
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
        if (json.isEmpty()) continue;
        if (!first) out.write(",");
        out.write(json);
        first = false;
    }
    out.write("],\"files\":[");
    first = true;
    for (const auto &m : job.files) {
        QFile f(m.first);
        if (!f.open(QIODevice::ReadOnly)) continue;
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
    if (writeBackup(backupJob(path), never)) return true;
    if (error) *error = QStringLiteral("Could not write %1").arg(path);
    return false;
}

bool Library::importBackup(const QString &path, int *restored, QString *error) {
    bool ok = false;
    const QJsonObject root = readObject(path, &ok);
    if (!ok || root.value("app").toString() != "satchel-notes") {
        if (error) *error = QStringLiteral("This is not a Shadow Note backup file.");
        return false;
    }
    int n = 0;
    static const QStringList types{"bag", "group", "book", "section", "page"};
    for (const QJsonValue &v : root.value("files").toArray()) {
        const QJsonObject f = v.toObject();
        if (addFile(f.value("id").toString(), f.value("name").toString("file"),
                    f.value("type").toString("application/pdf"),
                    QByteArray::fromBase64(f.value("data").toString().toLatin1()), true)) ++n;
    }
    for (const QJsonValue &v : root.value("docs").toArray()) {
        const QJsonObject d = v.toObject();
        const QString id = d.value("id").toString();
        if (!isSafeId(id)) continue;
        const auto cur = m_docIdx.constFind(id);
        if (cur != m_docIdx.constEnd() && !isNewer(d, cur->updatedAt, cur->dev)) continue;
        if (store(Kind::Doc, d)) { ++n; emit localChanged(Kind::Doc, id); emit remoteChanged(Kind::Doc, id); }
    }
    for (const QJsonValue &v : root.value("items").toArray()) {
        QJsonObject it = v.toObject();
        const QString id = it.value("id").toString();
        if (!isSafeId(id) || !types.contains(it.value("type").toString())) continue;
        const QJsonObject mine = m_items.value(id);
        const bool wasDeleted = mine.value("deleted").toBool();
        const auto cur = m_itemIdx.constFind(id);
        const bool newer = cur == m_itemIdx.constEnd() || isNewer(it, cur->updatedAt, cur->dev);
        if (wasDeleted && !it.value("deleted").toBool()) { // deleted items come back
            QJsonObject back = newer ? it : mine;
            back.insert("deleted", false);
            back.remove("purged");
            if (saveLocal(Kind::Item, back)) ++n;
        } else if (newer && store(Kind::Item, it)) {
            ++n;
            emit localChanged(Kind::Item, id);
        }
    }
    if (restored) *restored = n;
    emit treeChanged();
    return true;
}

void Library::autoBackup(int keep) {
    if (m_items.isEmpty() || m_backup.activeThreadCount()) return;
    QDir d(m_dir);
    d.mkpath("backups");
    d.cd("backups");
    const QString name = "shadow-note-backup-" + QDate::currentDate().toString("yyyy-MM-dd") + ".json";
    auto prune = [folder = d.path(), keep] {
        QDir dir(folder);
        QStringList all = dir.entryList({"shadow-note-backup-*.json"}, QDir::Files, QDir::Name);
        while (all.size() > keep) dir.remove(all.takeFirst());
    };
    if (d.exists(name)) { prune(); return; }
    m_stopBackup = false;
    m_backup.start([this, prune, job = backupJob(d.filePath(name))] {
        if (writeBackup(job, m_stopBackup)) prune();
    });
}

} // namespace sn
