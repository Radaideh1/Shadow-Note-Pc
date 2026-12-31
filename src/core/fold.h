// Text as search compares it.
#pragma once
#include <QList>
#include <QString>

namespace sn {

/// Without capitals, accents and Arabic vowel marks, and with one form for the Arabic letters that are often
/// written for each other (أ إ آ ا, ى ي, ة ه). `at`: where in `text` each letter of the result was.
QString foldText(const QString &text, QList<int> *at = nullptr);

} // namespace sn
