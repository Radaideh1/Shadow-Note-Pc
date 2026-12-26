// Reads the objects in a OneNote section file (.one), as Microsoft describes it in [MS-ONESTORE].
// Nothing in the file is trusted: every offset and count is checked, and what does not fit is refused.
#pragma once
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <map>
#include <memory>
#include <vector>

namespace sn::one {

using Id = QByteArray; // 16 bytes of GUID and a number

struct Props;
struct Value {
    quint64 n = 0;          // a number, or a yes/no
    QByteArray data;        // bytes and text
    QList<Id> ids;          // other objects
    std::vector<Props> sets; // properties inside this one
};
struct Props {
    std::map<quint32, Value> all; // by the 26-bit number of the property
    bool has(quint32 id) const { return all.count(id) > 0; }
    const Value *get(quint32 id) const { const auto it = all.find(id); return it == all.end() ? nullptr : &it->second; }
    quint32 num(quint32 id, quint32 other = 0) const { const Value *v = get(id); return v ? quint32(v->n) : other; }
    double real(quint32 id, double other = 0) const;
    bool on(quint32 id) const { return num(id) != 0; }
    QByteArray data(quint32 id) const { const Value *v = get(id); return v ? v->data : QByteArray(); }
    QString text(quint32 id) const; // UTF-16, without the zero at its end
    QList<Id> ids(quint32 id) const { const Value *v = get(id); return v ? v->ids : QList<Id>(); }
};

struct Object {
    quint32 kind = 0; // JCID
    Props props;
    QString file, ext; // for file data: where its bytes are, and ".png" and the like
};

/// One page (or the section itself): its objects as they were last saved.
struct Space {
    QHash<Id, std::shared_ptr<Object>> objects;
    QHash<quint32, Id> roots; // 1: the content, 2: what is said about it
    const Object *at(const Id &id) const { const auto it = objects.constFind(id); return it == objects.constEnd() ? nullptr : it->get(); }
    const Object *root(quint32 role) const { return at(roots.value(role)); }
};

struct Store {
    Id root;
    QHash<Id, Space> spaces;
    QList<Id> order; // as they are in the file
    QHash<QString, QByteArray> files; // by GUID, in lower case
    /// The bytes an object of file data stands for.
    QByteArray fileOf(const Object &o) const;
};

/// False, with a reason to show, when it is not a section file or is damaged beyond use.
bool open(const QByteArray &bytes, Store *store, QString *error);

} // namespace sn::one
