#include "onestore.h"
#include <QSet>
#include <QtEndian>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace sn::one {

double Props::real(quint32 id, double other) const {
    const Value *v = get(id);
    if (!v) return other;
    const quint32 bits = quint32(v->n);
    float f;
    std::memcpy(&f, &bits, 4);
    return std::isfinite(f) && std::abs(f) < 1e7f ? f : other;
}

QString Props::text(quint32 id) const {
    const QByteArray d = data(id);
    QString s(d.size() / 2, Qt::Uninitialized);
    for (qsizetype i = 0; i < s.size(); ++i) s[i] = QChar(qFromLittleEndian<quint16>(d.constData() + i * 2));
    while (s.endsWith(QChar(0))) s.chop(1);
    return s;
}

namespace {

struct Damaged : std::runtime_error { using std::runtime_error::runtime_error; };

struct Ref { quint64 at = 0, size = 0; bool nil() const { return size == 0; } };
struct Node { int id = 0; quint64 at = 0, end = 0; Ref ref; };
struct Declared { quint32 kind = 0; Ref ref; std::shared_ptr<QHash<quint32, QByteArray>> names; QString file, ext; };
struct Revision { Id before; QHash<Id, Declared> objects; QHash<quint32, Id> roots; };

QString guidText(const uchar *g) {
    return QString::asprintf("%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", qFromLittleEndian<quint32>(g), qFromLittleEndian<quint16>(g + 4),
                             qFromLittleEndian<quint16>(g + 6), g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
}

class Reader {
public:
    explicit Reader(const QByteArray &bytes) : b(reinterpret_cast<const uchar *>(bytes.constData())), n(quint64(bytes.size())) {}

    void read(Store *store) {
        counts();
        for (const Node &x : list({u64(0xAC), u32(0xB4)})) {
            if (x.id == 0x004) store->root = ext(x.at);
            else if (x.id == 0x008) space(ext(x.at), x.ref, store);
            else if (x.id == 0x090)
                for (const Node &f : list(x.ref))
                    if (f.id == 0x094) fileData(f, store);
        }
    }

private:
    const uchar *b;
    const quint64 n;
    QHash<quint32, quint64> m_counts; // how many nodes of each list are really saved
    QSet<quint64> m_lists;            // lists read so far: each is reached once

    void need(quint64 at, quint64 size) const { if (at > n || size > n - at) throw Damaged("the file ends too early"); }
    quint8 u8(quint64 at) const { need(at, 1); return b[at]; }
    quint16 u16(quint64 at) const { need(at, 2); return qFromLittleEndian<quint16>(b + at); }
    quint32 u32(quint64 at) const { need(at, 4); return qFromLittleEndian<quint32>(b + at); }
    quint64 u64(quint64 at) const { need(at, 8); return qFromLittleEndian<quint64>(b + at); }
    Id ext(quint64 at) const { need(at, 20); return Id(reinterpret_cast<const char *>(b + at), 20); }
    QByteArray bytes(quint64 at, quint64 size) const { need(at, size); return QByteArray(reinterpret_cast<const char *>(b + at), qsizetype(size)); }

    /// The log of saves says how long each list is; what is written past that was never finished.
    void counts() {
        const quint32 saves = u32(0x60);
        Ref r{u64(0xA0), u32(0xA8)};
        QSet<quint64> seen;
        quint32 done = 0;
        while (done < saves && r.size >= 20 && !seen.contains(r.at)) {
            seen.insert(r.at);
            need(r.at, r.size);
            const quint64 next = r.at + r.size - 12;
            for (quint64 p = r.at; p + 8 <= next && done < saves; p += 8) {
                const quint32 id = u32(p);
                if (id == 1) ++done;
                else if (id) m_counts.insert(id, u32(p + 4));
            }
            r = {u64(next), u32(next + 8)};
        }
    }

    QList<Node> list(Ref r) {
        QList<Node> out;
        if (m_lists.contains(r.at)) return out;
        QSet<quint64> seen;
        while (r.size > 36 && !seen.contains(r.at)) {
            seen.insert(r.at);
            m_lists.insert(r.at);
            need(r.at, r.size);
            if (u64(r.at) != 0xA4567AB1F5F7F4C4ull) throw Damaged("a part of it is not where it should be");
            const quint64 most = m_counts.value(u32(r.at + 8), ~0ull), end = r.at + r.size - 20;
            for (quint64 p = r.at + 16; p + 4 <= end && quint64(out.size()) < most;) {
                const quint32 h = u32(p);
                const quint32 size = (h >> 10) & 0x1FFF;
                Node x;
                x.id = int(h & 0x3FF);
                if (!x.id || x.id == 0x0FF || size < 4 || p + size > end) break;
                x.at = p + 4;
                x.end = p + size;
                if ((h >> 27) & 15) x.ref = shortRef(&x.at, (h >> 23) & 3, (h >> 25) & 3);
                out << x;
                p += size;
            }
            const quint64 next = u64(end);
            if (next == ~0ull) break;
            r = {next, u32(end + 8)};
        }
        return out;
    }

    Ref shortRef(quint64 *p, int where, int size) const {
        Ref r;
        bool nil = false;
        switch (where) {
        case 0: r.at = u64(*p); nil = r.at == ~0ull; *p += 8; break;
        case 1: r.at = u32(*p); nil = r.at == 0xFFFFFFFFull; *p += 4; break;
        case 2: r.at = u16(*p) * 8ull; nil = r.at == 0xFFFFull * 8; *p += 2; break;
        default: r.at = u32(*p) * 8ull; nil = r.at == 0xFFFFFFFFull * 8; *p += 4; break;
        }
        switch (size) {
        case 0: r.size = u32(*p); *p += 4; break;
        case 1: r.size = u64(*p); *p += 8; break;
        case 2: r.size = u8(*p) * 8ull; *p += 1; break;
        default: r.size = u16(*p) * 8ull; *p += 2; break;
        }
        if (nil) return {};
        need(r.at, r.size);
        return r;
    }

    void fileData(const Node &f, Store *store) {
        need(f.at, 16);
        if (f.ref.size < 36) return;
        const quint64 size = u64(f.ref.at + 16);
        if (size > f.ref.size - 36) return;
        store->files.insert(guidText(b + f.at), bytes(f.ref.at + 36, size));
    }

    // ------------------------------------------------ revisions

    using Names = std::shared_ptr<QHash<quint32, QByteArray>>;

    static Id full(quint32 compact, const Names &names) {
        if (!compact) return {};
        const QByteArray g = names ? names->value(compact >> 8) : QByteArray();
        if (g.isEmpty()) return {};
        char num[4];
        qToLittleEndian<quint32>(compact & 0xFF, num);
        return g + QByteArray(num, 4);
    }

    void space(const Id &id, Ref ref, Store *store) {
        Ref last;
        for (const Node &x : list(ref))
            if (x.id == 0x010) last = x.ref; // the newest list of revisions
        if (last.nil()) return;
        QHash<Id, Revision> revisions;
        Id now, current; // being read; and the one that is shown
        nodes(list(last), revisions, now, current, std::make_shared<QHash<quint32, QByteArray>>(), 0);

        // each revision holds what changed since the one before it
        QList<const Revision *> chain;
        QSet<Id> seen;
        for (Id r = current; revisions.contains(r) && !seen.contains(r); r = revisions[r].before) {
            seen.insert(r);
            chain.prepend(&revisions[r]);
        }
        QHash<Id, Declared> all;
        Space s;
        for (const Revision *r : std::as_const(chain)) {
            for (auto it = r->objects.begin(); it != r->objects.end(); ++it) all.insert(it.key(), it.value());
            for (auto it = r->roots.begin(); it != r->roots.end(); ++it) s.roots.insert(it.key(), it.value());
        }
        for (auto it = all.begin(); it != all.end(); ++it) {
            auto o = std::make_shared<Object>();
            o->kind = it->kind;
            o->file = it->file;
            o->ext = it->ext;
            if (!it->ref.nil()) o->props = objectProps(it->ref, it->names);
            s.objects.insert(it.key(), o);
        }
        store->order << id;
        store->spaces.insert(id, s);
    }

    void nodes(const QList<Node> &list_, QHash<Id, Revision> &revisions, Id &now, Id &current, Names names, int depth) {
        static const QByteArray none(20, 0);
        for (const Node &x : list_) {
            const quint64 p = x.at;
            switch (x.id) {
            case 0x01B: case 0x01E: case 0x01F: { // a revision begins
                now = ext(p);
                revisions[now].before = ext(p + 20);
                const quint32 role = u32(x.id == 0x01B ? p + 48 : p + 40);
                const bool other = x.id == 0x01F && ext(p + 46) != none; // an older version of the page
                if (role == 1 && !other) current = now;
                names = std::make_shared<QHash<quint32, QByteArray>>();
                break;
            }
            case 0x05C: if (u32(p + 20) == 1) current = ext(p); break;
            case 0x05D: if (u32(p + 20) == 1 && ext(p + 24) == none) current = ext(p); break;
            case 0x021: case 0x022: names = std::make_shared<QHash<quint32, QByteArray>>(); break;
            case 0x024: names->insert(u32(p), bytes(p + 4, 16)); break;
            case 0x059: revisions[now].roots.insert(u32(p + 4), full(u32(p), names)); break;
            case 0x05A: revisions[now].roots.insert(u32(p + 20), ext(p)); break;
            case 0x0B0: if (depth < 4) nodes(list(x.ref), revisions, now, current, std::make_shared<QHash<quint32, QByteArray>>(), depth + 1); break;
            case 0x0A4: case 0x0A5: case 0x0C4: case 0x0C5:
                revisions[now].objects.insert(full(u32(p), names), Declared{u32(p + 4), x.ref, names, {}, {}});
                break;
            case 0x072: case 0x073: {
                quint64 q = p + 8 + (x.id == 0x072 ? 1 : 4);
                auto words = [&] {
                    const quint64 size = u32(q) * 2ull;
                    need(q + 4, size);
                    QString s;
                    for (quint64 i = 0; i < size; i += 2) s += QChar(u16(q + 4 + i));
                    q += 4 + size;
                    return s;
                };
                Declared d{u32(p + 4), {}, names, {}, {}};
                d.file = words();
                d.ext = words();
                revisions[now].objects.insert(full(u32(p), names), d);
                break;
            }
            case 0x07C: throw Damaged("locked");
            default: break;
            }
        }
    }

    // ------------------------------------------------ properties

    struct Streams { QList<Id> objects, spaces, contexts; qsizetype o = 0, s = 0, c = 0; };

    Props objectProps(Ref r, const Names &names) const {
        quint64 p = r.at;
        const quint64 end = r.at + r.size;
        Streams st;
        auto stream = [&](QList<Id> *to) {
            const quint32 h = u32(p);
            p += 4;
            const quint64 count = h & 0xFFFFFF;
            if (count * 4 > end - std::min(end, p)) throw Damaged("an object is cut short");
            to->reserve(qsizetype(count));
            for (quint64 i = 0; i < count; ++i, p += 4) *to << full(u32(p), names);
            return h;
        };
        const quint32 first = stream(&st.objects);
        bool more = first & 0x40000000;
        if (!(first & 0x80000000)) more = stream(&st.spaces) & 0x40000000;
        if (more) stream(&st.contexts);
        return props(p, end, st, 0);
    }

    static QList<Id> taken(const QList<Id> &from, qsizetype &at, quint64 count) {
        if (count > quint64(from.size() - at)) throw Damaged("an object points nowhere");
        const QList<Id> out = from.mid(at, qsizetype(count));
        at += qsizetype(count);
        return out;
    }

    Props props(quint64 &p, quint64 end, Streams &st, int depth) const {
        if (depth > 12) throw Damaged("an object is nested too deep");
        Props out;
        const int count = u16(p);
        p += 2;
        quint64 ids = p;
        if (quint64(count) * 4 > end - std::min(end, p)) throw Damaged("an object is cut short");
        p += quint64(count) * 4;
        for (int i = 0; i < count; ++i, ids += 4) {
            const quint32 id = u32(ids);
            Value v;
            auto many = [&] { const quint64 c = u32(p); p += 4; return c; };
            switch ((id >> 26) & 31) {
            case 1: v.n = 1; break;
            case 2: v.n = id >> 31; break;
            case 3: v.n = u8(p); p += 1; break;
            case 4: v.n = u16(p); p += 2; break;
            case 5: v.n = u32(p); p += 4; break;
            case 6: v.n = u64(p); p += 8; break;
            case 7: { const quint64 size = many(); v.data = bytes(p, size); p += size; break; }
            case 8: v.ids = taken(st.objects, st.o, 1); break;
            case 9: v.ids = taken(st.objects, st.o, many()); break;
            case 10: v.ids = taken(st.spaces, st.s, 1); break;
            case 11: v.ids = taken(st.spaces, st.s, many()); break;
            case 12: v.ids = taken(st.contexts, st.c, 1); break;
            case 13: v.ids = taken(st.contexts, st.c, many()); break;
            case 16: {
                const quint64 c = many();
                if (c) p += 4;
                if (c * 2 > end - std::min(end, p)) throw Damaged("an object is cut short");
                for (quint64 k = 0; k < c; ++k) v.sets.push_back(props(p, end, st, depth + 1));
                break;
            }
            case 17: v.sets.push_back(props(p, end, st, depth + 1)); break;
            default: throw Damaged("it holds something unknown");
            }
            out.all[id & 0x3FFFFFF] = std::move(v);
        }
        return out;
    }
};

} // namespace

QByteArray Store::fileOf(const Object &o) const {
    const qsizetype a = o.file.indexOf('{'), z = o.file.indexOf('}');
    return a >= 0 && z > a ? files.value(o.file.mid(a + 1, z - a - 1).toLower()) : QByteArray();
}

bool open(const QByteArray &bytes, Store *store, QString *error) {
    static const QByteArray section = QByteArray::fromHex("e4525c7b8cd8a74daeb15378d02996d3"), toc = QByteArray::fromHex("a12fff43d9ef764c9ee210ea5722765f"),
                            plain = QByteArray::fromHex("3fdd9a101b91f549a5d01791edc8aed8"), cloud = QByteArray::fromHex("2fe98d63d4a6c14b9a36b3fc2511a5b7");
    auto no = [&](const QString &why) { if (error) *error = why; return false; };
    if (bytes.startsWith("MSCF")) return no("This is a whole notebook (.onepkg). In OneNote choose File, Export, then Page or Section, as .one");
    if (bytes.size() < 1024 || !bytes.startsWith(section))
        return no(bytes.startsWith(toc) ? "This is only a list of sections. Choose a .one file" : "This is not a OneNote file (.one)");
    if (bytes.mid(48, 16) == cloud) return no("This copy was downloaded from the web. Export it from OneNote on the computer: File, Export, Page");
    if (bytes.mid(48, 16) != plain) return no("This OneNote file is of a kind that cannot be read. Export it again from OneNote on the computer");
    try {
        Reader(bytes).read(store);
    } catch (const Damaged &e) {
        if (QLatin1String(e.what()) == QLatin1String("locked")) return no("This section has a password. Remove it in OneNote, then export again");
        return no(QString("The file could not be read: %1").arg(e.what()));
    }
    return store->spaces.isEmpty() ? no("There are no pages in this file") : true;
}

} // namespace sn::one
