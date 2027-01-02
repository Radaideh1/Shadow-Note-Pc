// The clipboard of the whole computer, for the checks: on Windows another program may hold it for a moment.
#pragma once
#include "canvas/clip.h"
#include <QTest>
#include <memory>

/// Wait until what the program copied is there.
inline QClipboard *copied() {
    QClipboard *c = QGuiApplication::clipboard();
#ifdef Q_OS_WIN
    for (int i = 0; i < 100 && !c->ownsClipboard(); ++i) QTest::qWait(10);
#endif
    return c;
}

/// Put this there, as another program would.
inline void give(QMimeData *data) {
    const std::shared_ptr<QMimeData> m(data);
    sn::toClipboard([m] {
        auto *d = new QMimeData;
        for (const QString &f : m->formats()) if (f != "application/x-qt-image") d->setData(f, m->data(f));
        if (m->hasImage()) d->setImageData(m->imageData());
        return d;
    });
    copied();
}
