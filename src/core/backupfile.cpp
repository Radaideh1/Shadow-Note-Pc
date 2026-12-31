#include "backupfile.h"
#include <QDate>
#include <QJsonDocument>
#include <algorithm>
#include <cstring>

namespace sn {

namespace {

/// Finds where the parts of a JSON text begin and end, without building them.
struct Scan {
    const char *p, *end;
    bool ok = true;

    void space() { while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p; }
    bool take(char c) {
        space();
        if (p < end && *p == c) { ++p; return true; }
        return false;
    }
    void need(char c) { if (!take(c)) ok = false; }
    QByteArray string() { // the raw text between the quotes
        need('"');
        const char *from = p;
        while (ok) {
            const char *q = p < end ? static_cast<const char *>(std::memchr(p, '"', size_t(end - p))) : nullptr;
            if (!q) { ok = false; break; }
            const char *b = q;
            while (b > from && b[-1] == '\\') --b;
            p = q + 1;
            if ((q - b) % 2 == 0) return QByteArray::fromRawData(from, q - from);
        }
        return {};
    }
    void value() {
        space();
        if (p >= end) { ok = false; return; }
        if (*p == '"') { string(); return; }
        if (*p != '{' && *p != '[') {
            const char *from = p;
            while (p < end && !std::strchr(",]} \n\r\t", *p)) ++p;
            ok = ok && p > from;
            return;
        }
        QByteArray open; // what is still to be closed
        while (ok && p < end) {
            const char c = *p;
            if (c == '"') { string(); continue; }
            ++p;
            if (c == '{' || c == '[') open += c;
            else if (c == '}' || c == ']') {
                if (open.isEmpty() || open.back() != (c == '}' ? '{' : '[')) { ok = false; return; }
                open.chop(1);
                if (open.isEmpty()) return;
            }
        }
        ok = false;
    }
};

} // namespace

bool BackupFile::open(const QString &path) {
    m_items.clear(); m_docs.clear(); m_files.clear();
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadOnly)) return false;
    m_size = m_file.size();
    m_data = reinterpret_cast<const char *>(m_file.map(0, m_size));
    if (!m_data) {
        m_bytes = m_file.readAll();
        m_data = m_bytes.constData();
        m_size = m_bytes.size();
    }
    Scan s{m_data, m_data + m_size};
    if (m_size >= 3 && !std::memcmp(m_data, "\xef\xbb\xbf", 3)) s.p += 3; // saved by a text editor
    QByteArray app;
    s.need('{');
    if (!s.take('}')) {
        do {
            const QByteArray key = s.string();
            s.need(':');
            QList<Slice> *into = key == "items" ? &m_items : key == "docs" ? &m_docs : key == "files" ? &m_files : nullptr;
            if (into && s.take('[')) {
                if (s.take(']')) continue;
                do {
                    s.space();
                    const char *from = s.p;
                    s.value();
                    if (s.ok) *into << Slice{from - m_data, s.p - from};
                } while (s.ok && s.take(','));
                s.need(']');
            } else {
                s.space();
                const char *from = s.p;
                s.value();
                if (key == "app") app = QByteArray(from, s.p - from);
            }
        } while (s.ok && s.take(','));
        s.need('}');
    }
    s.space();
    return s.ok && s.p == s.end && app == "\"satchel-notes\"";
}

QJsonObject BackupFile::object(Slice s) const { return QJsonDocument::fromJson(text(s)).object(); }

QStringList spareBackups(QStringList names) {
    static const QString before = "shadow-note-backup-";
    auto dateOf = [](const QString &n) { return QDate::fromString(n.mid(before.size()).chopped(5), "yyyy-MM-dd"); };
    names.removeIf([&](const QString &n) { return !n.startsWith(before) || !dateOf(n).isValid(); }); // not ours to delete
    std::sort(names.begin(), names.end(), std::greater<>());
    QStringList spare;
    // from new to old: weeks first, then months. The oldest of each stays, so it is still there when it grows older.
    bool months = false;
    int seen = 0;
    qint64 period = -1;
    QString held;
    for (const QString &n : names.mid(7)) {
        const QDate d = dateOf(n);
        auto periodOf = [&] { return months ? d.year() * 12 + d.month() : d.toJulianDay() / 7; };
        if (periodOf() == period) {
            spare << std::exchange(held, n);
            continue;
        }
        if (seen == (months ? 3 : 4)) {
            if (months) { spare << n; continue; }
            months = true;
            seen = 0;
        }
        ++seen;
        period = periodOf();
        held = n;
    }
    return spare;
}

} // namespace sn
