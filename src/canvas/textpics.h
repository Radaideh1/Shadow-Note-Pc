// Pictures inside a text document.
#pragma once
#include "paint.h"
#include "richtext.h"
#include <QPainter>
#include <QTextObjectInterface>
#include <algorithm>

namespace sn::rich {

/// The pictures of one document, by their ids. The text only names them.
struct PictureStore : QObject {
    using QObject::QObject;
    QHash<QString, QJsonObject> all;
    QHash<QString, std::shared_ptr<Picture>> shown;
    std::function<void()> ready; // set for the screen: called when a picture read on the side has arrived
    static PictureStore *of(const QTextDocument *doc) { return static_cast<PictureStore *>(doc->property("pictures").value<QObject *>()); }
};

/// Draws the pictures where the text has them.
class TextPictures : public QObject, public QTextObjectInterface {
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)
public:
    static TextPictures *get() { static auto *one = new TextPictures; return one; }

    QSizeF intrinsicSize(QTextDocument *doc, int, const QTextFormat &format) override {
        const double w = std::max(1.0, format.doubleProperty(PictureWidthProp)), h = std::max(1.0, format.doubleProperty(PictureHeightProp));
        // one wider than the box is drawn smaller
        const double k = doc->textWidth() > 0 ? std::min(1.0, doc->textWidth() / w) : 1.0;
        return {w * k, h * k};
    }
    void drawObject(QPainter *g, const QRectF &rect, QTextDocument *doc, int, const QTextFormat &format) override {
        PictureStore *store = PictureStore::of(doc);
        const QString id = format.stringProperty(PictureProp);
        if (!store || !store->all.contains(id)) return; // only room kept for something else
        QJsonObject o = store->all.value(id);
        o.insert("x", rect.x());
        o.insert("y", rect.y());
        o.insert("w", rect.width());
        o.insert("h", rect.height());
        if (store->ready) {
            auto &p = store->shown[id];
            if (!p) p = screenPicture(o, true);
            const QTransform t = g->deviceTransform();
            sharpen(p, o, int(std::ceil(rect.width() * std::hypot(t.m11(), t.m12()))), store, store->ready);
            paintImage(*g, o, p.get());
        } else {
            paintImage(*g, o, true);
        }
        if (format.hasProperty(QTextFormat::BackgroundBrush)) { // selected
            QColor c = format.background().color();
            c.setAlpha(110);
            g->fillRect(rect, c);
        }
    }
};

} // namespace sn::rich
