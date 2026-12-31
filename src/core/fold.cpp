#include "fold.h"

namespace sn {

QString foldText(const QString &text, QList<int> *at) {
    QString out;
    out.reserve(text.size());
    if (at) { at->clear(); at->reserve(text.size()); }
    for (qsizetype i = 0; i < text.size(); ++i) {
        QChar c = text.at(i);
        if (c.unicode() >= 0x80) {
            if (c.category() == QChar::Mark_NonSpacing || c.unicode() == 0x0640) continue; // vowel marks, tatweel
            // é is e with an accent, أ is ا with a hamza
            while (c.decompositionTag() == QChar::Canonical) {
                const QChar base = c.decomposition().at(0);
                if (base == c) break;
                c = base;
            }
            switch (c.unicode()) {
            case 0x0671: c = QChar(0x0627); break; // ٱ
            case 0x0649: case 0x06cc: c = QChar(0x064a); break; // ى ی
            case 0x0629: c = QChar(0x0647); break; // ة
            case 0x06a9: c = QChar(0x0643); break; // ک
            default: if (c.isDigit() && c.digitValue() >= 0) c = QChar('0' + c.digitValue());
            }
        }
        out += c.toLower();
        if (at) *at << int(i);
    }
    return out;
}

} // namespace sn
