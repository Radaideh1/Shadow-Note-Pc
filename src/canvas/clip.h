// Putting something on the clipboard. On Windows another program (often Windows' own clipboard history, which is still
// asking for what was copied a moment ago) may hold it, and then nothing is copied, without a word: it is tried again.
// Not by waiting here: the other program may be waiting for an answer from us.
#pragma once
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QTimer>
#include <functional>

namespace sn {

/// `make` is called for every try, also after this has returned.
inline void toClipboard(const std::function<QMimeData *()> &make, int tries = 30) {
    static int turn = 0;
    const int mine = ++turn; // what is copied later wins
    QClipboard *c = QGuiApplication::clipboard();
    c->setMimeData(make());
#ifdef Q_OS_WIN
    if (!c->ownsClipboard() && tries > 1)
        QTimer::singleShot(20, c, [make, tries, mine] { if (mine == turn) toClipboard(make, tries - 1); });
#else
    Q_UNUSED(mine);
    Q_UNUSED(tries);
#endif
}

inline void toClipboard(const QString &text) {
    toClipboard([text] { auto *m = new QMimeData; m->setText(text); return m; });
}

} // namespace sn
