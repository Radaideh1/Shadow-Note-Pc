// OneNote pages (.one files) made into pages of ours, looking as they did there.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace sn::one {

struct Page {
    QString title;
    double created = 0; // milliseconds since 1970, 0 when not known
    QJsonObject paper;
    QJsonArray strokes, blocks, images;
    QStringList lost; // what has no place in a page of ours, in words
};

/// Every page in the file. Empty, with a reason to show, when it cannot be read.
QList<Page> read(const QByteArray &file, QString *error);

} // namespace sn::one
