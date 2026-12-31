// Reading a backup without holding it in memory: with its PDFs one can be hundreds of megabytes.
#pragma once
#include <QByteArray>
#include <QFile>
#include <QJsonObject>
#include <QStringList>

namespace sn {

class BackupFile {
public:
    /// Goes through the whole file once. False if it is not a complete backup.
    bool open(const QString &path);
    qsizetype items() const { return m_items.size(); }
    qsizetype docs() const { return m_docs.size(); }
    qsizetype files() const { return m_files.size(); }
    // One record at a time; empty if that one is damaged.
    QJsonObject item(qsizetype i) const { return object(m_items.at(i)); }
    QJsonObject doc(qsizetype i) const { return object(m_docs.at(i)); }
    QJsonObject file(qsizetype i) const { return object(m_files.at(i)); }
    /// Whether the text of a page names this id at all: far quicker than reading it.
    bool docMentions(qsizetype i, const QByteArray &id) const { return text(m_docs.at(i)).contains(id); }

private:
    struct Slice { qsizetype at, size; };
    QByteArray text(Slice s) const { return QByteArray::fromRawData(m_data + s.at, s.size); }
    QJsonObject object(Slice s) const;
    QFile m_file;
    QByteArray m_bytes; // only where the file can not be mapped
    const char *m_data = nullptr;
    qsizetype m_size = 0;
    QList<Slice> m_items, m_docs, m_files;
};

/// Which of these dated backups to delete. The newest 7 stay, then one a week for 4 weeks, then one a month
/// for 3 months, so a mistake noticed late can still be undone.
QStringList spareBackups(QStringList names);

} // namespace sn
