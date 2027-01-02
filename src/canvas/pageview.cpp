// Building the page, its data, undo and the things you insert. Pointer input is in pageinput.cpp.
#include "pageview.h"
#include "core/parallel.h"
#include "clip.h"
#include "code.h"
#include "markdown.h"
#include "smallwindow.h"
#include "sysimage.h"
#include "tables.h"
#include "ui/equation.h"
#include "ui/pickers.h"
#include "ui/skin.h"
#include "ui/theme.h"
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QTextTable>
#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGraphicsScene>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStyleOptionGraphicsItem>
#include <QTextDocumentFragment>
#include <QTextList>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

namespace sn {

// ---------------------------------------------------------------- items

/// Ink drawn in tiles at the current sharpness, only where you look.
class InkLayer : public QGraphicsItem {
public:
    InkLayer(PageView *v, bool hl) : m_view(v), m_hl(hl) {
        setFlag(ItemUsesExtendedStyleOption);
        setAcceptedMouseButtons(Qt::NoButton);
    }
    QRectF boundingRect() const override { return {QPointF(0, 0), m_view->m_board}; }
    QPainterPath shape() const override { return {}; }
    void aboutToResize() { prepareGeometryChange(); }
    /// A new stroke lies on top of the others: it is drawn onto the tiles there are, nothing is drawn again.
    void add(const Stroke &s) {
        const QColor ink = m_view->inkColor();
        for (auto it = m_tiles.begin(); it != m_tiles.end(); ++it) {
            const QRectF r = rectOf(it.key());
            if (!s.box.intersects(r)) continue;
            if (it->isNull()) *it = blank();
            QPainter p(&*it);
            aim(p, r, m_scale);
            paintStroke(p, s, ink);
        }
        update(s.box);
    }
    void invalidate(const QRectF &area) {
        if (area.isNull()) { m_tiles.clear(); update(); return; }
        for (auto it = m_tiles.begin(); it != m_tiles.end();) {
            if (rectOf(it.key()).intersects(area)) it = m_tiles.erase(it);
            else ++it;
        }
        update(area);
    }
    void paint(QPainter *g, const QStyleOptionGraphicsItem *opt, QWidget *) override {
        if (m_view->m_forSmall) { // at another size: the tiles of the screen stay as they are
            g->setRenderHint(QPainter::Antialiasing);
            const QColor ink = m_view->inkColor();
            for (const Stroke &s : std::as_const(m_view->m_data.strokes))
                if (s.hl == m_hl && s.box.intersects(opt->exposedRect)) paintStroke(*g, s, ink);
            return;
        }
        // tiles are put exactly on whole screen pixels, or seams show between them
        const QTransform device = g->deviceTransform();
        const double scale = device.m11();
        const QPointF origin = device.map(QPointF(0, 0));
        if (scale != m_scale) { m_scale = scale; m_tiles.clear(); }
        const double t = tileSize();
        const QRectF area = opt->exposedRect.intersected(boundingRect());
        if (area.isEmpty()) return;
        QList<Key> wanted, missing;
        for (int i = int(area.left() / t); i * t < area.right(); ++i)
            for (int j = int(area.top() / t); j * t < area.bottom(); ++j) {
                wanted << Key{i, j};
                if (!m_tiles.contains({i, j})) missing << Key{i, j};
            }
        render(missing);
        g->save();
        g->translate((std::round(origin.x()) - origin.x()) / scale, (std::round(origin.y()) - origin.y()) / scale);
        g->setRenderHint(QPainter::SmoothPixmapTransform, false);
        g->setRenderHint(QPainter::Antialiasing, false);
        for (const Key &k : std::as_const(wanted)) {
            const QImage img = m_tiles.value(k);
            if (!img.isNull()) g->drawImage(rectOf(k), img);
        }
        g->restore();
        trim();
    }

private:
    using Key = QPair<int, int>;
    static constexpr int kTile = 512; // screen pixels, one megabyte each
    static constexpr int kKeep = 32;
    double tileSize() const { return kTile / m_scale; }
    QRectF rectOf(const Key &k) const {
        const double t = tileSize();
        return {k.first * t, k.second * t, t, t};
    }
    static QImage blank() {
        QImage img(kTile, kTile, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        return img;
    }
    static void aim(QPainter &p, const QRectF &r, double scale) {
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(scale, scale);
        p.translate(-r.topLeft());
    }
    // Missing tiles are drawn on the free cores at once: opening and zooming stay quick on a full page.
    // A tile with no ink in it stays an empty image.
    void render(const QList<Key> &keys) {
        if (keys.isEmpty()) return;
        const QList<Stroke> &strokes = std::as_const(m_view->m_data.strokes);
        const QSet<int> &picked = std::as_const(m_view->m_selStrokes);
        const QColor ink = m_view->inkColor();
        QList<QImage> out(keys.size());
        QImage *slot = out.data(); // taken once here, not from the threads
        parallelFor(keys.size(), [&](qsizetype n) {
            const QRectF r = rectOf(keys.at(n));
            QImage img;
            QPainter p;
            for (qsizetype k = 0; k < strokes.size(); ++k) {
                const Stroke &s = strokes.at(k);
                if (s.hl != m_hl || !s.box.intersects(r) || picked.contains(int(k))) continue;
                if (!p.isActive()) {
                    img = blank();
                    p.begin(&img);
                    aim(p, r, m_scale);
                }
                paintStroke(p, s, ink);
            }
            if (p.isActive()) p.end();
            slot[n] = img;
        });
        for (qsizetype n = 0; n < keys.size(); ++n) m_tiles.insert(keys.at(n), out.at(n));
    }
    // Only so many tiles are kept: the ones furthest from what is on screen go first.
    void trim() {
        int full = 0;
        for (const QImage &img : std::as_const(m_tiles)) full += !img.isNull();
        if (full <= kKeep) return;
        const QRectF seen = m_view->mapToScene(m_view->viewport()->rect()).boundingRect();
        QList<QPair<double, Key>> away;
        for (auto it = m_tiles.constBegin(); it != m_tiles.constEnd(); ++it)
            if (!it->isNull() && !rectOf(it.key()).intersects(seen))
                away << qMakePair(QLineF(rectOf(it.key()).center(), seen.center()).length(), it.key());
        std::sort(away.begin(), away.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        for (qsizetype i = 0; i < away.size() && full > kKeep; ++i, --full) m_tiles.remove(away.at(i).second);
    }
    PageView *m_view;
    bool m_hl;
    double m_scale = 1;
    QHash<Key, QImage> m_tiles;
};

class PictureItem : public QGraphicsItem {
public:
    PictureItem(PageView *view, const QJsonObject &o, bool light) : m_view(view), m_obj(o), m_light(light) {
        setAcceptedMouseButtons(Qt::NoButton);
    }
    QRectF boundingRect() const override { return imageRect(m_obj).adjusted(-2, -2, 2, 2); }
    void paint(QPainter *g, const QStyleOptionGraphicsItem *, QWidget *) override {
        // looked up once: the picture's data is long, and finding it by that data takes time
        if (!m_picture) m_picture = screenPicture(m_obj, m_light);
        // a photo is read about as large as it is on screen now, and again when zoomed into
        const QTransform t = g->deviceTransform();
        const int pixels = int(std::ceil(m_obj.value("w").toDouble() * std::hypot(t.m11(), t.m12())));
        sharpen(m_picture, m_obj, pixels, m_view, [view = m_view] {
            view->viewport()->update();
            if (view->smallWindow()) view->smallWindow()->refresh();
        });
        paintImage(*g, m_obj, m_picture.get());
    }
    void set(const QJsonObject &o, bool light) {
        if (light == m_light && o == m_obj) return;
        if (light != m_light || o.value("src") != m_obj.value("src") || o.value("tpl") != m_obj.value("tpl")
            || o.value("keep") != m_obj.value("keep"))
            m_picture.reset();
        prepareGeometryChange();
        m_obj = o;
        m_light = light;
        update();
    }
    void drop() { m_picture.reset(); }

private:
    PageView *m_view;
    QJsonObject m_obj;
    std::shared_ptr<Picture> m_picture;
    bool m_light;
};

class PdfItem : public QGraphicsItem {
public:
    explicit PdfItem(const PdfRect &r) : m_r(r) { setAcceptedMouseButtons(Qt::NoButton); }
    QRectF boundingRect() const override { return m_r.rect; }
    void paint(QPainter *g, const QStyleOptionGraphicsItem *, QWidget *) override {
        g->fillRect(m_r.rect, Qt::white);
        const double scale = g->worldTransform().m11() * g->device()->devicePixelRatioF();
        const QImage img = PdfStore::get().page(m_r.file, m_r.index, int(m_r.rect.width() * scale));
        g->setRenderHint(QPainter::SmoothPixmapTransform);
        if (!img.isNull()) g->drawImage(m_r.rect, img);
        else {
            g->setPen(QColor("#9a9aa0"));
            g->drawText(m_r.rect, Qt::AlignCenter, QString("Page %1").arg(m_r.index + 1));
        }
    }
    PdfRect m_r;
};

// ---------------------------------------------------------------- text box

void TextBox::paint(QPainter *g, const QStyleOptionGraphicsItem *option, QWidget *widget) {
    // the page draws its own frame round the box; the selection stays see-through so colours can be judged
    QStyleOptionGraphicsItem o = *option;
    o.state &= ~(QStyle::State_HasFocus | QStyle::State_Selected);
    QColor fill = Theme::get().accent();
    fill.setAlpha(80);
    o.palette.setColor(QPalette::Highlight, fill);
    o.palette.setColor(QPalette::HighlightedText, defaultTextColor());
    if (view && view->m_forSmall) { // only to be read: no caret, no selection, no buttons
        code::paintCards(g, document(), view->lightPage() || view->m_pdfPage, false);
        QAbstractTextDocumentLayout::PaintContext plain;
        plain.palette.setColor(QPalette::Text, defaultTextColor());
        document()->documentLayout()->draw(g, plain);
        return;
    }
    if (view) code::paintCards(g, document(), view->lightPage() || view->m_pdfPage, true, option->exposedRect);
    QGraphicsTextItem::paint(g, &o, widget);
}

void TextBox::focusInEvent(QFocusEvent *e) {
    QGraphicsTextItem::focusInEvent(e);
    if (!view) return;
    view->m_lastBox = this;
    view->m_selBlock.clear();
    emit view->stateChanged();
    view->viewport()->update();
}

void TextBox::focusOutEvent(QFocusEvent *e) {
    QGraphicsTextItem::focusOutEvent(e);
    // the window losing focus or a menu opening is not leaving the box
    if (e->reason() == Qt::ActiveWindowFocusReason || e->reason() == Qt::PopupFocusReason) return;
    if (view) {
        view->commitTexts();
        view->m_textUndoPending = false;
        view->updateBars();
        view->viewport()->update();
        emit view->stateChanged();
    }
}

static const QString kTextMime = "application/x-shadownote-text";
static const QString kPicturesMime = "application/x-shadownote-pictures"; // of that text: id and data

/// The selected text, without the invisible joiners.
static void copyWords(QTextCursor c, bool cut) {
    if (!c.hasSelection()) return;
    const QString html = rich::selected(c), words = rich::selectedText(c);
    QHash<QString, QString> pictures;
    QJsonArray records;
    for (const rich::TextPicture &p : rich::pictures(c.document()))
        if (const QJsonObject o = rich::pictureOf(c.document(), p.id); !o.isEmpty() && rich::namesPicture(html, p.id)) {
            pictures.insert(p.id, o.value("src").toString());
            records << o;
        }
    const QString given = rich::forClipboard(html, pictures);
    QImage img;
    if (records.size() == 1 && words.trimmed().isEmpty()) // a picture alone is one to other programs too
        img = QImage::fromData(dataUrlBytes(records.first().toObject().value("src").toString()));
    toClipboard([=] {
        auto *md = new QMimeData;
        md->setText(words);
        md->setHtml(given);
        md->setData(kTextMime, html.toUtf8()); // for our own pages: nothing is lost on the way
        if (!img.isNull()) md->setImageData(img);
        if (!records.isEmpty()) md->setData(kPicturesMime, QJsonDocument(records).toJson(QJsonDocument::Compact));
        return md;
    });
    if (cut) c.removeSelectedText();
}

void PageView::copyText(bool cut) {
    if (m_lastBox && m_lastBox->view) copyWords(m_lastBox->textCursor(), cut && !m_readOnly);
}

static bool joinerAt(const QTextDocument *doc, int pos) { return pos >= 0 && doc->characterAt(pos) == QChar(0x200D); }

bool TextBox::sceneEvent(QEvent *e) {
    // Qt would write a tab character before we are asked
    if (e->type() == QEvent::KeyPress)
        if (auto *k = static_cast<QKeyEvent *>(e); k->key() == Qt::Key_Tab || k->key() == Qt::Key_Backtab) {
            keyPressEvent(k);
            return true;
        }
    const bool key = e->type() == QEvent::KeyPress;
    const QPointer<PageView> page = view;
    const bool taken = QGraphicsTextItem::sceneEvent(e);
    if (key && page) page->updateBars(); // a picture may have been selected, or no longer be
    return taken;
}

void TextBox::keyPressEvent(QKeyEvent *e) {
    if (!view) return;
    QTextCursor c = textCursor();
    if (e->matches(QKeySequence::Copy)) { copyWords(c, false); return; }
    if (e->matches(QKeySequence::Cut)) { copyWords(c, true); return; }
    // the joiners between colours are not characters to the person typing: step over them
    if (!c.hasSelection() && (e->key() == Qt::Key_Backspace || e->key() == Qt::Key_Delete)) {
        const bool back = e->key() == Qt::Key_Backspace;
        while (joinerAt(document(), c.position() - (back ? 1 : 0))) {
            if (back) c.deletePreviousChar();
            else c.deleteChar();
        }
        setTextCursor(c);
    }
    if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right) {
        if (e->modifiers() == Qt::NoModifier && tbl::arrow(c, e->key() == Qt::Key_Right)) {
            setTextCursor(c);
            emit view->stateChanged();
            return;
        }
        for (int i = 0; i < 4; ++i) {
            const int was = textCursor().position();
            QGraphicsTextItem::keyPressEvent(e);
            const int now = textCursor().position();
            if (now == was || !joinerAt(document(), now > was ? now - 1 : now)) break;
        }
        emit view->stateChanged();
        return;
    }
    const Qt::KeyboardModifiers mods = e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier);
    const bool ctrl = mods == Qt::ControlModifier, ctrlAlt = mods == (Qt::ControlModifier | Qt::AltModifier),
               ctrlShift = mods == (Qt::ControlModifier | Qt::ShiftModifier);
    const int key = e->key();
    if (ctrlAlt && key == Qt::Key_C) { view->formatText("copystyle"); return; }
    if (ctrlAlt && key == Qt::Key_V) { view->formatText("pastestyle"); return; }
    if (ctrlAlt && key >= Qt::Key_1 && key <= Qt::Key_3) { view->formatText("style", QString("h%1").arg(key - Qt::Key_0)); return; }
    if (ctrlAlt && key == Qt::Key_0) { view->formatText("style", "div"); return; }
    if (ctrlShift && key == Qt::Key_V) { view->paste(true); return; }
    if (e->matches(QKeySequence::Paste)) { view->paste(); return; }
    const bool redoKey = e->matches(QKeySequence::Redo) || (key == Qt::Key_Y && ctrl) || (key == Qt::Key_Z && ctrlShift);
    if (redoKey && document()->isRedoAvailable()) { view->redoStep(); return; }
    if (!redoKey && e->matches(QKeySequence::Undo) && document()->isUndoAvailable()) { view->undoStep(); return; }
    static const QHash<int, QPair<QString, QString>> quick{
        {Qt::Key_B, {"bold", {}}}, {Qt::Key_I, {"italic", {}}}, {Qt::Key_U, {"underline", {}}}, {Qt::Key_Period, {"bullets", {}}},
        {Qt::Key_Slash, {"numbers", {}}}, {Qt::Key_1, {"todo", {}}}, {Qt::Key_L, {"align", "left"}}, {Qt::Key_E, {"align", "center"}},
        {Qt::Key_R, {"align", "right"}}};
    if (const auto q = quick.constFind(key); ctrl && q != quick.constEnd()) { view->formatText(q->first, q->second); return; }
    if (ctrlShift && (key == Qt::Key_Greater || key == Qt::Key_Period)) { view->formatText("grow", 1); return; }
    if (ctrlShift && (key == Qt::Key_Less || key == Qt::Key_Comma)) { view->formatText("grow", -1); return; }
    if (ctrlShift && key == Qt::Key_H) { view->formatText("highlight", "last"); return; }
    if (ctrlShift && key == Qt::Key_K) { view->formatText("code"); return; }
    if ((e->modifiers() & Qt::AltModifier) && !(e->modifiers() & Qt::ControlModifier) && (key == Qt::Key_Equal || key == Qt::Key_Plus)) {
        view->editFormula();
        return;
    }
    if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
        const int by = key == Qt::Key_Tab && !(mods & Qt::ShiftModifier) ? 1 : -1;
        if (c.currentTable()) {
            tbl::step(c, by, view->textStyle(this));
            setTextCursor(c);
            emit view->stateChanged();
        } else {
            view->formatText(by > 0 ? "indent" : "outdent");
        }
        return;
    }
    if (key == Qt::Key_Escape) { clearFocus(); return; }
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        if (ctrl && c.currentTable()) { view->formatText("row+"); return; } // as in OneNote
        if (c.hasSelection()) c.removeSelectedText();
        if (c.blockFormat().stringProperty(rich::TagProp) == "pre" && !ctrl) {
            const QString text = c.block().text();
            const int at = c.positionInBlock();
            if (at == text.size() && at > 0 && text.endsWith(QChar::LineSeparator) && !(mods & Qt::ShiftModifier)) {
                // Enter on an empty last line ends the code
                c.beginEditBlock();
                c.deletePreviousChar();
                QTextBlockFormat bf = c.blockFormat();
                bf.clearProperty(rich::IdProp);
                c.insertBlock(bf, c.charFormat());
                rich::setBlockTag(c, "div", view->textStyle(this));
                rich::setDirection(c, "auto");
                c.endEditBlock();
            } else { // the next line begins as far in as this one
                const int from = int(text.lastIndexOf(QChar::LineSeparator, at - 1)) + 1;
                int in = 0;
                while (from + in < at && (text[from + in] == ' ' || text[from + in] == '\t')) ++in;
                c.insertText(QChar(QChar::LineSeparator) + text.mid(from, in), c.charFormat());
            }
            setTextCursor(c);
            return;
        }
        if (mods & Qt::ShiftModifier) {
            c.insertText(QString(QChar::LineSeparator), rich::typing(c.charFormat()));
            setTextCursor(c);
            return;
        }
        // Enter on an empty list item leaves the list
        if (c.currentList() && c.block().text().isEmpty()) { setTextCursor(c); view->formatText("outdent"); return; }
        linkBehind(c);
        QTextBlockFormat bf = c.blockFormat();
        QTextCharFormat cf = rich::typing(c.charFormat());
        const QString tag = bf.stringProperty(rich::TagProp);
        bf.clearProperty(rich::IdProp);
        if (!bf.hasProperty(rich::AlignProp) && bf.alignment() == Qt::AlignHCenter) bf.setAlignment(Qt::AlignLeft); // after a formula
        for (int p : {int(rich::CodeProp), int(rich::MarkProp)}) cf.clearProperty(p);
        if (cf.isAnchor()) { cf = QTextCharFormat(); cf.setProperty(QTextFormat::FontPixelSize, view->textStyle(this).size); }
        const QString text = c.block().text();
        const bool wasTodo = text.startsWith(QChar(0x2610)) || text.startsWith(QChar(0x2611));
        if (wasTodo && text.mid(1).trimmed().isEmpty()) { setTextCursor(c); view->formatText("todo"); return; } // an empty one ends the list
        c.insertBlock(bf, cf);
        if (tag == "h1" || tag == "h2" || tag == "h3") rich::setBlockTag(c, "div", view->textStyle(this));
        setTextCursor(c);
        if (wasTodo) view->formatText("todo");
        return;
    }
    // Backspace before the first letter takes the bullet away first
    if (key == Qt::Key_Backspace && !c.hasSelection() && c.atBlockStart() && c.currentList()) { view->formatText("outdent"); return; }
    if (key == Qt::Key_Backspace && !c.hasSelection() && c.atBlockStart() && c.block().text().isEmpty() && c.blockFormat().stringProperty(rich::TagProp) == "pre") {
        view->formatText("code");
        return;
    }
    // what is typed after a formula, a link or a box is plain again
    const bool writes = !e->text().isEmpty() && e->text().at(0).isPrint() && !(ctrl || ctrlAlt || ctrlShift);
    if (writes && !c.hasSelection()) {
        const QTextCharFormat now = c.charFormat(), plain = rich::typing(now);
        if (plain != now) { c.setCharFormat(plain); setTextCursor(c); }
        if (e->text() == " " && autoFormat()) return;
    }
    QGraphicsTextItem::keyPressEvent(e);
    if (writes && (e->text() == ")" || e->text() == "]" || e->text() == "$")) formulaBehind();
    // the ribbon follows the cursor
    if (view && (key >= Qt::Key_Home && key <= Qt::Key_PageDown)) emit view->stateChanged();
}

/// Text that says how the line should look: "- ", "1. ", "[] ", "# ". True when it was taken as such.
bool TextBox::autoFormat() {
    QTextCursor c = textCursor();
    linkBehind(c);
    const QString before = c.block().text().left(c.positionInBlock());
    if (before.size() > 3 || before.isEmpty() || c.blockFormat().stringProperty(rich::TagProp) == "pre") return false;
    static const QHash<QString, QPair<QString, QString>> kinds{
        {"-", {"bullets", {}}}, {"*", {"bullets", {}}}, {"1.", {"numbers", {}}}, {"1)", {"numbers", {}}}, {"[]", {"todo", {}}}, {"[ ]", {"todo", {}}},
        {"#", {"style", "h1"}}, {"##", {"style", "h2"}}, {"###", {"style", "h3"}}};
    const auto k = kinds.constFind(before);
    if (k == kinds.constEnd() || c.currentList()) return false;
    c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
    c.removeSelectedText();
    setTextCursor(c);
    view->formatText(k->first, k->second);
    return true;
}

/// A web address just finished becomes a link.
void TextBox::linkBehind(QTextCursor c) {
    static const QRegularExpression url(R"((?:^|\s)(https?://[^\s<>"]+[^\s<>".,;:!?)\]'])$)");
    const auto m = url.match(c.block().text().left(c.positionInBlock()));
    if (!m.hasMatch()) return;
    c.setPosition(c.position() - int(m.capturedLength(1)), QTextCursor::KeepAnchor);
    if (c.charFormat().isAnchor()) return;
    QTextCharFormat f;
    f.setAnchor(true);
    f.setAnchorHref(m.captured(1));
    f.setFontUnderline(true);
    f.setForeground(view->textStyle(this).accent);
    const QTextCharFormat plain = c.charFormat();
    c.mergeCharFormat(f);
    c.setPosition(c.selectionEnd());
    c.setCharFormat(plain);
    setTextCursor(c);
}

/// LaTeX typed or finished by hand, \( … \), \[ … \] or $ … $, turns into the formula.
void TextBox::formulaBehind() {
    static const QRegularExpression re(R"((?:\\\((.+)\\\)|\\\[(.+)\\\]|\$([^$]*[\\^_][^$]*)\$)$)");
    QTextCursor c = textCursor();
    if (c.blockFormat().stringProperty(rich::TagProp) == "pre" || c.charFormat().boolProperty(rich::CodeProp)) return;
    const auto m = re.match(c.block().text().left(c.positionInBlock()));
    if (!m.hasMatch()) return;
    c.beginEditBlock();
    c.setPosition(c.position() - int(m.capturedLength()), QTextCursor::KeepAnchor);
    c.removeSelectedText();
    rich::insertFormula(c, m.captured(1) + m.captured(2) + m.captured(3), !m.captured(2).isEmpty(), view->textStyle(this));
    c.endEditBlock();
    setTextCursor(c);
}

// ---------------------------------------------------------------- the view

PageView::PageView(Library *lib, ToolState *tools, QWidget *parent) : QGraphicsView(parent), m_lib(lib), m_tools(tools) {
    setScene(&m_scene);
    setFrameShape(QFrame::NoFrame);
    setAlignment(Qt::AlignLeft | Qt::AlignTop);
    setTransformationAnchor(QGraphicsView::NoAnchor);
    setResizeAnchor(QGraphicsView::NoAnchor);
    setViewportUpdateMode(QGraphicsView::BoundingRectViewportUpdate);
    setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    viewport()->setAttribute(Qt::WA_AcceptTouchEvents);
    viewport()->setMouseTracking(true);
    viewport()->setTabletTracking(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(700);
    connect(&m_saveTimer, &QTimer::timeout, this, &PageView::save);
    m_holdTimer.setSingleShot(true);
    m_holdTimer.setInterval(450);
    connect(&m_holdTimer, &QTimer::timeout, this, &PageView::onHold);
    m_titleTimer.setSingleShot(true);
    m_titleTimer.setInterval(600);
    connect(&m_titleTimer, &QTimer::timeout, this, [this] {
        if (m_title && !m_id.isEmpty()) m_lib->setField(m_id, "title", m_title->toPlainText().simplified().left(200));
    });
    m_flashTimer.setSingleShot(true);
    m_flashTimer.setInterval(1400);
    connect(&m_flashTimer, &QTimer::timeout, this, [this] { m_flash = {}; viewport()->update(); });
    connect(&PdfStore::get(), &PdfStore::ready, this, [this](const QString &file, int page) {
        for (QGraphicsItem *i : std::as_const(m_pdfItems)) {
            auto *p = static_cast<PdfItem *>(i);
            if (p->m_r.file == file && p->m_r.index == page) p->update();
        }
        if (m_small) m_small->refresh();
        fillThumbnails();
    });
    buildBars();
}

PageView::~PageView() {
    m_loading = true; // items going away must not save again
    for (TextBox *t : std::as_const(m_boxes)) t->view = nullptr;
    // The scene calls back into the view while it empties (scrolling, bars), so it is emptied
    // and let go here, while everything those calls read is still alive.
    setScene(nullptr);
    m_scene.clear();
    delete std::exchange(m_small, nullptr);
}

QColor PageView::paperColor() const {
    const QString bg = m_paper.value("bg").toString();
    if (m_pdfPage) return Theme::get().c(Theme::get().p().desk);
    if (!bg.isEmpty() && QColor(bg).isValid()) return QColor(bg);
    return Theme::get().c(Theme::get().p().paper);
}

QColor PageView::inkColor() const {
    return m_pdfPage || lightPage() ? QColor("#1d1d1f") : QColor("#f2f2f2");
}

rich::Style PageView::textStyle() const {
    const QColor a = Theme::get().accent();
    QColor accent = m_pdfPage || lightPage() ? a.darker(135) : a;
    // a light window can hold a dark page: its accent is then too dark for words on it
    if (const Skin *k = Theme::get().skin(); k && !m_pdfPage && !lightPage() && !Theme::get().p().dark && a.lightnessF() < 0.55f)
        accent = QColor::fromHslF(std::max(0.0f, a.hslHueF()), a.hslSaturationF(), 0.68f);
    return {inkColor(), accent, QColor(lightPage() || m_pdfPage ? "#6e6e73" : "#9a9aa2"), m_tools->textSize, kTextLine};
}

rich::Style ownStyle(const QJsonObject &block, rich::Style st) {
    if (const int size = block.value("fs").toInt(); size >= 6 && size <= 200) st.size = size;
    if (const QJsonValue lh = block.value("lh"); lh.isDouble()) st.lineHeight = std::clamp(lh.toDouble(), 0.0, 200.0);
    return st;
}

rich::Style PageView::textStyle(const TextBox *box) const {
    const int i = box ? blockIndex(box->id()) : -1;
    return i < 0 ? textStyle() : ownStyle(m_data.blocks[i], textStyle());
}

void PageView::open(const QString &id) {
    save();
    if (!m_id.isEmpty()) {
        const QPointF c = mapToScene(viewport()->rect().center());
        setProperty(("cam" + m_id).toUtf8(), QVariantList{zoom(), c.x(), c.y()});
    }
    m_id = id;
    m_undo.clear();
    m_redo.clear();
    m_redoKept.clear();
    m_textUndoPending = false;
    reload();
    const QVariantList cam = property(("cam" + id).toUtf8()).toList();
    if (cam.size() == 3) {
        resetTransform();
        scale(cam[0].toDouble(), cam[0].toDouble());
        centerOn(cam[1].toDouble(), cam[2].toDouble());
    } else {
        resetTransform();
        if (m_pdfPage) fitWidth();
        horizontalScrollBar()->setValue(horizontalScrollBar()->minimum());
        verticalScrollBar()->setValue(verticalScrollBar()->minimum());
    }
    updateBars();
    if (m_small) m_small->pageOpened();
    emit stateChanged();
}

void PageView::close() {
    save();
    m_id.clear();
    setSmallWindow(false);
    reload();
}

// whether two readings of a page hold the same things
static bool sameContents(const PageData &a, const PageData &b) {
    if (a.strokes.size() != b.strokes.size() || a.blocks != b.blocks || a.images != b.images || a.pdfs != b.pdfs) return false;
    for (qsizetype i = 0; i < a.strokes.size(); ++i) {
        const Stroke &x = a.strokes.at(i), &y = b.strokes.at(i);
        if (x.hl != y.hl || x.straight != y.straight || x.w != y.w || x.color != y.color || x.p != y.p) return false;
    }
    return true;
}

void PageView::reload() {
    // the same page read again (the other side of the split, or another device) stays where it was
    const int scrollX = horizontalScrollBar()->value(), scrollY = verticalScrollBar()->value();
    m_loading = true;
    m_caret.reset();
    m_hover = {};
    cancelInk();
    m_act = Act::None;
    m_selOffset = {};
    m_saveTimer.stop();
    m_dirty = false;
    m_edited.clear();
    const PageData had = std::exchange(m_data, {});
    const QJsonObject item = m_lib->item(m_id);
    m_pdfPage = item.value("kind").toString() == "pdf";
    m_docRaw = m_id.isEmpty() ? QJsonObject() : m_lib->doc(m_id);
    m_unread = !m_id.isEmpty() && m_lib->unreadable(m_id);
    m_readOnly = m_reading || m_unread;
    if (m_docRaw.isEmpty() && !m_id.isEmpty()) m_docRaw = {{"id", m_id}, {"paper", Theme::get().newPagePaper()}};
    m_paper = defaultPaper();
    const QJsonObject p = m_docRaw.value("paper").toObject();
    for (auto it = p.begin(); it != p.end(); ++it) m_paper.insert(it.key(), it.value());
    for (const QJsonValue &v : m_docRaw.value("strokes").toArray()) {
        Stroke s = Stroke::fromJson(v.toObject());
        if (s.count()) m_data.strokes << s;
    }
    for (const QJsonValue &v : m_docRaw.value("blocks").toArray()) {
        QJsonObject b = v.toObject();
        if (b.value("id").toString().isEmpty()) b.insert("id", newId());
        m_data.blocks << b;
    }
    QHash<QString, QString> texts;
    for (const QJsonObject &b : std::as_const(m_data.blocks)) texts.insert(b.value("id").toString(), b.value("html").toString());
    for (const QJsonValue &v : m_docRaw.value("images").toArray()) {
        QJsonObject o = v.toObject();
        // its words were rewritten elsewhere and no longer name it: it is a picture on the page again, not lost
        if (standsInText(o) && !rich::namesPicture(texts.value(o.value("in").toString()), o.value("id").toString())) o.remove("in");
        m_data.images << o;
    }
    for (const QJsonValue &v : m_docRaw.value("pdfs").toArray()) m_data.pdfs << v.toObject();
    // only what this version does not know is kept as it was read; the rest lives in m_data
    for (const char *k : {"strokes", "blocks", "images", "pdfs"}) m_docRaw.remove(QLatin1String(k));
    // if the page changed under us, the undo steps from before would take the other side's work away
    if (!sameContents(had, m_data)) {
        m_undo.clear();
        m_redo.clear();
        m_redoKept.clear();
        m_textUndoPending = false;
    }
    m_loading = false;
    rebuild();
    horizontalScrollBar()->setValue(scrollX);
    verticalScrollBar()->setValue(scrollY);
}

void PageView::trimMemory() {
    if (m_hl) m_hl->invalidate({});
    if (m_pen) m_pen->invalidate({});
    for (QGraphicsItem *i : std::as_const(m_pictureItems)) static_cast<PictureItem *>(i)->drop();
    for (const TextBox *t : std::as_const(m_boxes)) rich::dropPictures(t->document());
}

void PageView::restyle() {
    commitTexts();
    rebuild();
    if (m_small) m_small->restyle();
}

void PageView::rebuild() {
    m_loading = true;
    clearSelection();
    const QPointer<TextBox> focused = qgraphicsitem_cast<QGraphicsTextItem *>(m_scene.focusItem()) ? m_lastBox : nullptr;
    const QString focusedId = focused ? focused->id() : QString();
    for (TextBox *t : std::as_const(m_boxes)) t->view = nullptr;
    m_boxes.clear();
    m_pictureItems.clear();
    m_pdfItems.clear();
    m_title = nullptr;
    m_date = nullptr;
    m_hl = m_pen = nullptr;
    m_scene.clear();
    m_scene.setBackgroundBrush(Qt::NoBrush);
    setInteractive(!m_id.isEmpty());

    if (m_id.isEmpty()) {
        m_board = {1, 1};
        m_scene.setSceneRect(0, 0, 1, 1);
        m_pdfRects.clear();
    } else {
        layoutBoard();
        for (const PdfRect &r : std::as_const(m_pdfRects)) {
            auto *i = new PdfItem(r);
            i->setZValue(1);
            m_scene.addItem(i);
            m_pdfItems << i;
        }
        placeImages();
        m_hl = new InkLayer(this, true);
        m_hl->setZValue(3);
        m_hl->setOpacity(0.38);
        m_scene.addItem(m_hl);
        m_pen = new InkLayer(this, false);
        m_pen->setZValue(8);
        m_scene.addItem(m_pen);
        for (const QJsonObject &b : std::as_const(m_data.blocks)) addTextItem(b);
        layoutBoard(true); // now that the text boxes have their real heights

        if (!m_pdfPage) {
            m_title = m_scene.addText({});
            QFont f(qApp->font().family());
            f.setPixelSize(28);
            f.setWeight(QFont::DemiBold);
            m_title->setFont(f);
            m_title->document()->setDocumentMargin(0);
            m_title->setTextWidth(700);
            m_title->setDefaultTextColor(inkColor());
            m_title->setPlainText(m_lib->item(m_id).value("title").toString());
            m_title->setPos(64, 22);
            m_title->setZValue(6);
            m_title->setTextInteractionFlags(m_readOnly ? Qt::NoTextInteraction : Qt::TextEditorInteraction);
            connect(m_title->document(), &QTextDocument::contentsChanged, this, [this] {
                placeDate();
                if (!m_loading) m_titleTimer.start();
                if (m_small) m_small->refresh();
            });
            const double created = m_lib->item(m_id).value("createdAt").toDouble();
            const QDateTime dt = created > 0 ? QDateTime::fromMSecsSinceEpoch(qint64(created)) : QDateTime::currentDateTime();
            m_date = m_scene.addSimpleText(QLocale::system().toString(dt, "dddd, d MMMM yyyy   h:mm"));
            QFont df(qApp->font().family());
            df.setPixelSize(13);
            m_date->setFont(df);
            m_date->setBrush(textStyle().mute);
            placeDate();
            m_date->setZValue(6);
        }
        if (m_unread) {
            QFont f(qApp->font().family());
            f.setPixelSize(16);
            auto *t = m_scene.addText("This page is not empty: its file could not be read, so it is locked and nothing is saved over it.\n"
                                      "Quit SHIORI from the tray and open it again. If the file is damaged, the page is then taken "
                                      "from the last daily backup.", f);
            t->setTextWidth(420);
            t->setDefaultTextColor(inkColor());
            t->setPos(64, 130);
            t->setZValue(9);
        }
        if (!focusedId.isEmpty() && m_boxes.contains(focusedId)) m_boxes.value(focusedId)->setFocus();
    }
    m_loading = false;
    buildCard();
    updatePill();
    updateBars();
    if (m_small) m_small->refresh();
    viewport()->update();
    emit stateChanged();
}

// Under the title, however many lines that takes.
void PageView::placeDate() {
    if (!m_title || !m_date) return;
    const double more = m_title->document()->size().height() - QFontMetricsF(m_title->font()).height();
    const QPointF at = m_title->pos() + QPointF(0, 42 + std::max(0.0, std::floor(more)));
    if (m_date->pos() == at) return;
    m_date->setPos(at);
    if (m_loading) return;
    viewport()->update(); // the lines start lower now
    emit stateChanged();
}

// The title and the date: no rule lines there.
QRectF PageView::headArea() const {
    if (!m_date) return {};
    return {0, 0, 1e7, m_date->sceneBoundingRect().bottom() + 6};
}

void PageView::layoutBoard(bool onlyGrow) {
    m_pdfRects = pdfRects(m_data.pdfs, m_pdfPage);
    double mx = 0, my = 0;
    for (const QJsonObject &b : std::as_const(m_data.blocks)) {
        const QRectF r = blockRect(b, blockHeight(b.value("id").toString()));
        mx = std::max(mx, r.right());
        my = std::max(my, r.bottom());
    }
    for (const QJsonObject &o : std::as_const(m_data.images)) {
        if (standsInText(o)) continue;
        const QRectF r = imageRect(o);
        mx = std::max(mx, r.right());
        my = std::max(my, r.bottom());
    }
    for (const PdfRect &r : std::as_const(m_pdfRects)) {
        mx = std::max(mx, r.rect.right());
        my = std::max(my, r.rect.bottom());
    }
    for (const Stroke &s : std::as_const(m_data.strokes)) {
        mx = std::max(mx, s.box.right() - s.w);
        my = std::max(my, s.box.bottom() - s.w);
    }
    QSizeF board;
    if (m_pdfPage && !m_data.pdfs.isEmpty()) {
        const QJsonObject &o = m_data.pdfs.first();
        const double w = o.value("x").toDouble() * 2 + std::max(100.0, o.value("w").toDouble(794));
        board = QSizeF(std::ceil(std::max(w, mx + 24)), std::ceil(my + 40));
        setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    } else {
        const QSizeF cell = a4Cell(m_paper);
        board = QSizeF(std::max(6 * cell.width(), std::ceil((mx - 1) / cell.width()) * cell.width()),
                       std::max(4.0, 2 * std::ceil((my - 1) / cell.height() / 2)) * cell.height());
        setAlignment(Qt::AlignLeft | Qt::AlignTop);
    }
    if (onlyGrow) board = board.expandedTo(m_board); // never pulled from under the hand while working
    if (board != m_board) {
        // the ink layers are as large as the board: the scene must hear of it before it changes
        if (m_hl) m_hl->aboutToResize();
        if (m_pen) m_pen->aboutToResize();
        m_board = board;
        viewport()->update();
    }
    m_scene.setSceneRect(QRectF(QPointF(0, 0), m_board));
}

// Items are kept and given their new record: this runs on every step of a drag.
void PageView::placeImages() {
    const bool light = lightPage() || m_pdfPage;
    while (m_pictureItems.size() > m_data.images.size()) delete m_pictureItems.takeLast();
    for (qsizetype n = 0; n < m_data.images.size(); ++n) {
        const QJsonObject &o = m_data.images.at(n);
        PictureItem *item;
        if (n < m_pictureItems.size()) {
            item = static_cast<PictureItem *>(m_pictureItems.at(n));
            item->set(o, light);
        } else {
            item = new PictureItem(this, o, light);
            m_scene.addItem(item);
            m_pictureItems << item;
        }
        item->setZValue(o.value("back").toInt() || o.value("back").toBool() ? 2 : 4);
        item->setVisible(!standsInText(o)); // the text draws those
    }
}

TextBox *PageView::addTextItem(const QJsonObject &b) {
    const QString id = b.value("id").toString();
    auto *t = new TextBox(id);
    t->setZValue(6);
    t->setDefaultTextColor(inkColor());
    // written before it is shown: a document on show is laid out again at every step
    auto *doc = new QTextDocument(t);
    rich::load(doc, b.value("html").toString(), ownStyle(b, textStyle()));
    doc->setProperty("sized", b.contains("fs"));
    for (const QJsonObject &o : std::as_const(m_data.images))
        if (o.value("in").toString() == id) rich::givePicture(doc, o);
    lookPictures(t, doc);
    code::dress(doc, lightPage() || m_pdfPage);
    t->setDocument(doc);
    t->setTextWidth(std::max(60.0, b.value("w").toDouble(300)));
    t->setPos(b.value("x").toDouble(), b.value("y").toDouble());
    m_scene.addItem(t);
    t->view = this;
    styleTextBox(t);
    m_boxes.insert(id, t);
    connect(t->document(), &QTextDocument::contentsChanged, this, [this, id, doc = t->document(), had = t->document()->revision()]() mutable {
        // the colours of code are only laid over the words: nothing was written
        if (had == doc->revision()) return;
        had = doc->revision();
        if (m_loading) return;
        rejoinLater(id);
        if (!m_textUndoPending) {
            keepForUndo(); // the data still has every text as it was before this burst of typing
            m_textUndoPending = true;
            emit stateChanged();
        }
        m_edited.insert(id);
        markDirty();
        viewport()->update();
    });
    connect(t->document(), &QTextDocument::cursorPositionChanged, this, [this] { emit stateChanged(); });
    return t;
}

void PageView::lookPictures(TextBox *t, QTextDocument *doc) {
    rich::showPictures(doc, [t = QPointer<TextBox>(t)] {
        if (!t) return;
        t->update();
        if (t->view && t->view->m_small) t->view->m_small->refresh();
    });
}

TextBox *PageView::writingBox() const {
    return m_lastBox && m_lastBox->view && m_scene.focusItem() == m_lastBox ? m_lastBox.data() : nullptr;
}

// ---------------------------------------------------------------- pictures in the words of a box

PageView::InText PageView::pictureAt(TextBox *t, QPointF scene) const {
    const QPointF local = t->mapFromScene(scene);
    for (const rich::TextPicture &p : rich::pictures(t->document()))
        if (p.rect.contains(local) && !rich::pictureOf(t->document(), p.id).isEmpty()) return {t, p, p.rect.translated(t->pos())};
    return {};
}

PageView::InText PageView::pickedPicture() const {
    TextBox *t = writingBox();
    if (!t || m_readOnly) return {};
    const QTextCursor c = t->textCursor();
    if (c.selectionEnd() - c.selectionStart() != 1 || t->document()->characterAt(c.selectionStart()) != QChar::ObjectReplacementCharacter) return {};
    for (const rich::TextPicture &p : rich::pictures(t->document()))
        if (p.position == c.selectionStart() && !rich::pictureOf(t->document(), p.id).isEmpty()) return {t, p, p.rect.translated(t->pos())};
    return {};
}

void PageView::pickPicture(const InText &p) {
    if (!p) return;
    p.box->setFocus(Qt::MouseFocusReason);
    QTextCursor c(p.box->document());
    c.setPosition(p.picture.position);
    c.setPosition(p.picture.position + 1, QTextCursor::KeepAnchor);
    p.box->setTextCursor(c);
    emit stateChanged();
}

PageView::Drop PageView::dropAt(QPointF scene) const {
    for (TextBox *t : std::as_const(m_boxes)) {
        if (!t->sceneBoundingRect().adjusted(-6, -6, 6, 6).contains(scene)) continue;
        auto *layout = t->document()->documentLayout();
        const QPointF local = t->mapFromScene(scene);
        const QTextBlock b = t->document()->findBlock(std::max(0, layout->hitTest(local, Qt::FuzzyHit)));
        const QRectF r = layout->blockBoundingRect(b).translated(t->pos());
        const bool after = scene.y() > r.center().y();
        const double y = after ? r.bottom() : r.top();
        return {t, b.blockNumber(), after, QLineF(r.left(), y, r.right(), y)};
    }
    return {};
}

void PageView::oneStep(const QList<TextBox *> &boxes, const std::function<void()> &change) {
    pushUndo();
    m_textUndoPending = true; // the step is there already
    change();
    commitTexts();
    // undone in one of the boxes alone, a picture would be there twice or nowhere
    for (TextBox *t : boxes) t->document()->clearUndoRedoStacks();
    m_textUndoPending = false;
    placeImages();
    markDirty();
    updateBars();
    viewport()->update();
    emit stateChanged();
}

void PageView::movePicture(const InText &from, const Drop &to) {
    QTextDocument *doc = from.box->document(), *into = to.box->document();
    QTextCursor pic(doc);
    pic.setPosition(from.picture.position);
    const QTextBlock line = pic.block(), other = into->findBlockByNumber(to.line);
    const bool alone = rich::plain(line.text()).trimmed().size() == 1;
    if (!other.isValid() || (doc == into && alone && (other == line || (to.after ? other.next() == line : other.previous() == line)))) return; // it is there
    pic.setPosition(from.picture.position + 1, QTextCursor::KeepAnchor);
    const QTextCharFormat cf = pic.charFormat();
    const double w = cf.doubleProperty(rich::PictureWidthProp), h = cf.doubleProperty(rich::PictureHeightProp);
    const QString id = from.picture.id, align = alone ? line.blockFormat().stringProperty(rich::AlignProp) : QString();
    QTextCursor at(other);
    TextBox *box = to.box;
    auto put = [&] { rich::setPicture(at, to.after, id, w, h, align, textStyle(box)); };
    if (doc == into) {
        QTextCursor step(doc);
        step.beginEditBlock();
        put();
        rich::takePicture(pic);
        step.endEditBlock();
    } else {
        const QJsonObject o = rich::pictureOf(doc, id);
        oneStep({from.box, box}, [&] {
            rich::givePicture(into, o);
            lookPictures(box, into);
            put();
            rich::takePicture(pic);
        });
    }
    for (const rich::TextPicture &p : rich::pictures(into)) if (p.id == id) pickPicture({box, p, {}});
}

void PageView::takeOut(const InText &from, QPointF at) {
    QJsonObject o = rich::pictureOf(from.box->document(), from.picture.id);
    o.remove("in");
    o.insert("x", std::round(std::max(0.0, at.x())));
    o.insert("y", std::round(std::max(0.0, at.y())));
    o.insert("w", std::round(from.rect.width()));
    o.insert("h", std::round(from.rect.height()));
    oneStep({from.box}, [&] {
        QTextCursor c(from.box->document());
        c.setPosition(from.picture.position);
        c.setPosition(from.picture.position + 1, QTextCursor::KeepAnchor);
        rich::takePicture(c);
        m_scene.clearFocus(); // what was written is kept now, without the picture
        if (const int i = imageIndex(from.picture.id); i >= 0) m_data.images.removeAt(i);
        m_data.images << o;
    });
    m_selImage = from.picture.id;
    updateBars();
    viewport()->update();
}

void PageView::pictureOutOfText() {
    if (const InText p = pickedPicture()) takeOut(p, p.rect.topLeft());
}

void PageView::pictureIntoText() {
    const int i = imageIndex(m_selImage);
    if (i < 0 || m_readOnly || standsInText(m_data.images.at(i))) return;
    QJsonObject o = m_data.images.at(i);
    const QString id = o.value("id").toString();
    const QRectF r = imageRect(o);
    for (const char *k : {"lock", "back"}) o.remove(QLatin1String(k));
    o.insert("r", 0);
    TextBox *box = nullptr; // the one it covers most
    double most = 0;
    for (TextBox *t : std::as_const(m_boxes)) {
        const QRectF both = t->sceneBoundingRect().adjusted(-12, -12, 12, 12).intersected(r);
        if (both.width() * both.height() > most) { most = both.width() * both.height(); box = t; }
    }
    const double w = o.value("w").toDouble(), h = o.value("h").toDouble();
    if (box) {
        const Drop to = dropAt({std::clamp(r.center().x(), box->sceneBoundingRect().left() + 1, box->sceneBoundingRect().right() - 1),
                                std::clamp(r.top(), box->sceneBoundingRect().top() + 1, box->sceneBoundingRect().bottom() - 1)});
        if (!to.box) return;
        box = to.box;
        oneStep({box}, [&] {
            m_data.images.removeAt(i);
            rich::givePicture(box->document(), o);
            lookPictures(box, box->document());
            rich::setPicture(QTextCursor(box->document()->findBlockByNumber(to.line)), to.after, id, w, h, {}, textStyle(box));
        });
    } else {
        pushUndo();
        const QString in = newId();
        o.insert("in", in);
        m_data.images[i] = o;
        m_data.blocks << QJsonObject{{"id", in}, {"x", std::round(r.x())}, {"y", std::round(r.y())}, {"w", std::round(std::max(460.0, w))},
                                     {"html", "<div dir=\"ltr\">" + rich::pictureHtml(id, w, h) + "</div><div dir=\"auto\"><br></div>"}};
        box = addTextItem(m_data.blocks.last());
        m_edited.insert(in);
        placeImages();
        markDirty();
    }
    m_selImage.clear();
    for (const rich::TextPicture &p : rich::pictures(box->document())) if (p.id == id) pickPicture({box, p, {}});
    updateBars();
    viewport()->update();
}

void PageView::styleTextBox(TextBox *t) {
    t->setTextInteractionFlags(m_readOnly ? Qt::NoTextInteraction : Qt::TextEditorInteraction);
}

// Typing or recolouring moves where the joiners belong; put them right once the edit is done.
void PageView::rejoinLater(const QString &blockId) {
    QTimer::singleShot(0, this, [this, blockId] {
        TextBox *t = m_boxes.value(blockId);
        if (!t) return;
        rich::roomForCode(t->document());
        dressCode(t);
        QTextCursor c = t->textCursor();
        // the cursor is remembered as a count of real characters, the joiners not counted
        auto real = [t](int pos) {
            int n = 0;
            for (int i = 0; i < pos; ++i) n += t->document()->characterAt(i) != QChar(0x200D);
            return n;
        };
        auto place = [t](int n) {
            int pos = 0;
            while (n > 0 && pos < t->document()->characterCount() - 1) n -= t->document()->characterAt(pos++) != QChar(0x200D);
            return pos;
        };
        const int anchor = real(c.anchor()), position = real(c.position());
        const QTextCharFormat typing = c.charFormat();
        if (!rich::join(t->document())) return;
        c.setPosition(place(anchor));
        c.setPosition(place(position), QTextCursor::KeepAnchor);
        if (!c.hasSelection()) c.setCharFormat(typing);
        t->setTextCursor(c);
    });
}

// ---------------------------------------------------------------- data

void PageView::commitTexts() {
    if (m_edited.isEmpty()) return;
    const QSet<QString> ids = std::exchange(m_edited, {});
    const bool was = std::exchange(m_loading, true); // ids stamped while saving are not edits
    for (const QString &id : ids) {
        const int i = blockIndex(id);
        if (i < 0 || !m_boxes.contains(id)) continue;
        m_data.blocks[i].insert("html", rich::save(m_boxes.value(id)->document()));
        syncPictures(id);
    }
    m_loading = was;
}

void PageView::syncPictures(const QString &id) {
    const TextBox *t = m_boxes.value(id);
    if (!t) return;
    QSet<QString> there;
    for (const rich::TextPicture &p : rich::pictures(t->document())) {
        QJsonObject o = rich::pictureOf(t->document(), p.id);
        if (o.isEmpty()) continue;
        there.insert(p.id);
        // where it is, for a version that shows it on the page
        const QRectF r = p.rect.translated(t->pos());
        auto near = [](double v) { return std::round(v * 10) / 10; };
        for (const auto &[key, v] : {std::pair{"x", r.x()}, {"y", r.y()}, {"w", r.width()}, {"h", r.height()}}) o.insert(QLatin1String(key), near(v));
        o.insert("r", 0);
        o.insert("in", id);
        if (const int i = imageIndex(p.id); i >= 0) m_data.images[i] = o;
        else m_data.images << o;
    }
    m_data.images.removeIf([&](const QJsonObject &o) { return o.value("in").toString() == id && !there.contains(o.value("id").toString()); });
    placeImages();
}

void PageView::markDirty() {
    if (m_loading || m_id.isEmpty()) return;
    m_dirty = true;
    m_saveTimer.start();
    if (m_small) m_small->refresh();
    layoutBoard(true); // room for what now reaches past the edge
}

void PageView::save() {
    if (m_titleTimer.isActive()) {
        m_titleTimer.stop();
        if (m_title && !m_id.isEmpty()) m_lib->setField(m_id, "title", m_title->toPlainText().simplified().left(200));
    }
    if (!m_dirty || m_id.isEmpty()) return;
    m_saveTimer.stop();
    m_dirty = false;
    commitTexts();
    QSet<QString> holders;
    for (const QJsonObject &i : std::as_const(m_data.images)) if (standsInText(i)) holders.insert(i.value("in").toString());
    for (const QString &id : std::as_const(holders)) syncPictures(id); // the box may have been moved
    QJsonObject o = m_docRaw;
    o.insert("id", m_id);
    o.insert("paper", m_paper);
    QJsonArray strokes, blocks, images, pdfs;
    for (const Stroke &s : std::as_const(m_data.strokes)) strokes << s.toJson();
    for (const QJsonObject &b : std::as_const(m_data.blocks)) {
        // a box left empty (and no longer being typed in) is not kept
        TextBox *t = m_boxes.value(b.value("id").toString());
        if (rich::isEmpty(b.value("html").toString()) && !(t && t->hasFocus())) continue;
        blocks << b;
    }
    for (const QJsonObject &b : std::as_const(m_data.images)) images << b;
    for (const QJsonObject &b : std::as_const(m_data.pdfs)) pdfs << b;
    o.insert("strokes", strokes);
    o.insert("blocks", blocks);
    o.insert("images", images);
    o.insert("pdfs", pdfs);
    if (!m_lib->saveLocal(Kind::Doc, o)) {
        m_dirty = true;
        m_saveTimer.start();
        emit toast("Could not save the page — check the disk");
        return;
    }
    emit saved(m_id);
}

void PageView::pushUndo() {
    commitTexts();
    m_textUndoPending = false;
    keepForUndo();
    emit stateChanged();
}

void PageView::keepForUndo() {
    m_undo << m_data;
    while (m_undo.size() > 200) m_undo.removeFirst();
    m_redoKept = std::exchange(m_redo, {});
}

// A gesture turned out to change nothing: its undo step goes, and what could be redone still can.
void PageView::dropUndo() {
    if (!m_undo.isEmpty()) m_undo.removeLast();
    m_redo = std::exchange(m_redoKept, {});
    emit stateChanged();
}

void PageView::restoreData(const PageData &d) {
    m_data = d;
    m_textUndoPending = false;
    m_edited.clear();
    // a drag in progress was about things that are gone now
    if (m_act == Act::MoveSel || m_act == Act::MoveImage || m_act == Act::SizeImage || m_act == Act::TurnImage
        || m_act == Act::MoveBlock || m_act == Act::SizeBlock || m_act == Act::PressBlock || m_act == Act::PressPicture
        || m_act == Act::MovePicture || m_act == Act::SizePicture)
        m_act = Act::None;
    m_selOffset = {};
    m_erasedSomething = false;
    rebuild();
    markDirty();
}

void PageView::undo() {
    if (m_readOnly || m_undo.isEmpty()) { emit toast("Nothing to undo"); return; }
    commitTexts();
    m_redo << m_data;
    m_scene.clearFocus();
    restoreData(m_undo.takeLast());
}

/// One step in the text that can be seen: giving new lines their ids while saving is a step of its own to Qt.
static void stepIn(QTextDocument *doc, bool back) {
    auto look = [doc] {
        QList<std::pair<QString, QTextFormat>> out;
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            QTextBlockFormat bf = b.blockFormat();
            bf.clearProperty(rich::IdProp);
            out << std::pair<QString, QTextFormat>(QString(), bf);
            for (auto it = b.begin(); !it.atEnd(); ++it) out << std::pair<QString, QTextFormat>(it.fragment().text(), it.fragment().charFormat());
        }
        return out;
    };
    const auto was = look();
    do {
        if (back) doc->undo();
        else doc->redo();
    } while ((back ? doc->isUndoAvailable() : doc->isRedoAvailable()) && look() == was);
}

void PageView::undoStep() {
    TextBox *t = writingBox();
    if (!t || m_readOnly || !t->document()->isUndoAvailable()) { undo(); return; }
    stepIn(t->document(), true);
    updateBars();
}

void PageView::redoStep() {
    TextBox *t = writingBox();
    if (!t || m_readOnly || !t->document()->isRedoAvailable()) { redo(); return; }
    stepIn(t->document(), false);
    updateBars();
}

void PageView::redo() {
    if (m_readOnly || m_redo.isEmpty()) { emit toast("Nothing to redo"); return; }
    commitTexts();
    m_undo << m_data;
    m_scene.clearFocus();
    restoreData(m_redo.takeLast());
}

int PageView::blockIndex(const QString &id) const {
    for (int i = 0; i < m_data.blocks.size(); ++i)
        if (m_data.blocks[i].value("id").toString() == id) return i;
    return -1;
}

int PageView::imageIndex(const QString &id) const {
    for (int i = 0; i < m_data.images.size(); ++i)
        if (m_data.images[i].value("id").toString() == id) return i;
    return -1;
}

double PageView::blockHeight(const QString &id) const {
    const TextBox *t = m_boxes.value(id);
    return t ? t->boundingRect().height() : 40;
}

void PageView::addInk(const Stroke &s) {
    (s.hl ? m_hl : m_pen)->add(s);
    if (m_small) m_small->refresh(true); // new ink is there at once
}

void PageView::inkChanged(const QRectF &area) {
    if (m_hl) m_hl->invalidate(area);
    if (m_pen) m_pen->invalidate(area);
    if (m_small) m_small->refresh();
}

void PageView::setPaper(const QString &key, const QJsonValue &v) {
    if (m_id.isEmpty() || m_readOnly) return;
    if (key == "a4") { // only a drawing laid on the page: nothing on it moves, is let go or stops being typed in
        m_paper.insert(key, v);
        markDirty();
        viewport()->update();
        emit stateChanged();
        return;
    }
    commitTexts();
    m_paper.insert(key, v);
    if (key == "rule") m_paper.remove("gap"); // ours, no longer the one that came with the page
    if (key == "color") m_paper.remove("line");
    markDirty();
    rebuild();
}

void PageView::setReadOnly(bool on) {
    m_reading = on;
    m_readOnly = on || m_unread;
    commitTexts();
    m_scene.clearFocus();
    rebuild();
}

// ---------------------------------------------------------------- zoom

void PageView::setZoom(double z, const QPoint &anchor) {
    z = std::clamp(z, m_pdfPage ? 0.15 : 0.25, 4.0);
    const QPoint at = anchor.x() < 0 ? viewport()->rect().center() : anchor;
    const QPointF before = mapToScene(at);
    resetTransform();
    scale(z, z);
    const QPointF after = mapFromScene(before);
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + int(std::round(after.x() - at.x())));
    verticalScrollBar()->setValue(verticalScrollBar()->value() + int(std::round(after.y() - at.y())));
    updateBars();
    if (m_small) m_small->followPage();
    emit stateChanged();
}

void PageView::fitWidth() {
    if (m_id.isEmpty()) return;
    const double w = m_pdfPage ? m_board.width() : a4Cell(m_paper).width();
    setZoom((viewport()->width() - 16) / w, QPoint(0, 0));
    horizontalScrollBar()->setValue(horizontalScrollBar()->minimum());
}

QPointF PageView::viewSpot() const {
    const QPointF p = mapToScene(QPoint(std::min(160, viewport()->width() / 4), viewport()->height() / 3));
    return {std::clamp(p.x(), 64.0, std::max(64.0, m_board.width() - 320)),
            std::clamp(p.y(), 100.0, std::max(100.0, m_board.height() - 100))};
}

// ---------------------------------------------------------------- text commands

QTextCursor PageView::textCursorNow() const { return m_lastBox && m_lastBox->view ? m_lastBox->textCursor() : QTextCursor(); }

/// Without a selection a command is for the word the cursor stands in.
static void takeWord(QTextCursor &c) {
    if (c.hasSelection()) return;
    const QTextDocument *doc = c.document();
    auto part = [&](int pos) {
        const QChar ch = doc->characterAt(pos);
        return ch.isLetterOrNumber() || ch.isMark() || ch == '_' || ch.unicode() == 0x200D;
    };
    int from = c.position(), to = from;
    if (from == 0 || !part(from - 1) || !part(from)) return;
    while (from > 0 && part(from - 1)) --from;
    while (part(to)) ++to;
    c.setPosition(from);
    c.setPosition(to, QTextCursor::KeepAnchor);
}

/// Whether everything selected already has it; the command then takes it off.
static bool allHave(const QTextCursor &c, const std::function<bool(const QTextCharFormat &)> &has) {
    if (!c.hasSelection()) return has(c.charFormat());
    bool any = false;
    for (const auto &[from, to] : rich::ranges(c))
        for (QTextBlock b = c.document()->findBlock(from); b.isValid() && b.position() <= to; b = b.next())
            for (auto it = b.begin(); !it.atEnd(); ++it) {
                const QTextFragment fr = it.fragment();
                if (fr.position() >= to || fr.position() + fr.length() <= from) continue;
                if (!has(fr.charFormat())) return false;
                any = true;
            }
    return any;
}

/// A line out of its list, a plain line again.
static void leaveList(const QTextBlock &b) {
    if (b.textList()) b.textList()->remove(b);
    QTextBlockFormat bf = b.blockFormat();
    bf.setIndent(0);
    if (const QString tag = bf.stringProperty(rich::TagProp); tag.isEmpty() || tag == "li") bf.setProperty(rich::TagProp, "div");
    QTextCursor(b).setBlockFormat(bf);
}

/// The style picked up by the format painter, for every page.
struct HeldStyle { bool held = false; QTextCharFormat text; QString tag, align; };
static HeldStyle &heldStyle() { static HeldStyle h; return h; }

void PageView::formatText(const QString &what, const QVariant &value) {
    TextBox *t = m_lastBox;
    if (!t || !t->view || m_readOnly) { emit toast("Click inside a text box first"); return; }
    t->setFocus();
    QTextCursor c = t->textCursor();
    const rich::Style st = textStyle(t);
    // a word is changed, but the cursor stays where it was in it
    auto change = [&](const std::function<void(QTextCharFormat &)> &fn) {
        QTextCursor on = c;
        takeWord(on);
        const bool word = on.hasSelection() && !c.hasSelection();
        rich::reformat(on, fn);
        t->setTextCursor(word ? c : on);
    };
    auto toggle = [&](const std::function<bool(const QTextCharFormat &)> &has, const std::function<void(QTextCharFormat &, bool)> &set) {
        QTextCursor on = c;
        takeWord(on);
        const bool all = allHave(on, has);
        change([&](QTextCharFormat &f) { set(f, !all); });
    };
    if (what == "bold")
        toggle([](const QTextCharFormat &f) { return f.fontWeight() >= QFont::Bold; }, [](QTextCharFormat &f, bool on) { f.setFontWeight(on ? QFont::Bold : QFont::Normal); });
    else if (what == "italic")
        toggle([](const QTextCharFormat &f) { return f.fontItalic(); }, [](QTextCharFormat &f, bool on) { f.setFontItalic(on); });
    else if (what == "underline")
        toggle([](const QTextCharFormat &f) { return f.fontUnderline(); }, [](QTextCharFormat &f, bool on) { f.setFontUnderline(on); });
    else if (what == "strike")
        toggle([](const QTextCharFormat &f) { return f.fontStrikeOut(); }, [](QTextCharFormat &f, bool on) { f.setFontStrikeOut(on); });
    else if (what == "sub" || what == "sup") {
        const auto want = what == "sub" ? QTextCharFormat::AlignSubScript : QTextCharFormat::AlignSuperScript;
        toggle([want](const QTextCharFormat &f) { return f.verticalAlignment() == want; },
               [want](QTextCharFormat &f, bool on) { f.setVerticalAlignment(on ? want : QTextCharFormat::AlignNormal); });
    } else if (what == "font") change([&](QTextCharFormat &f) { f.setFontFamilies({value.toString()}); });
    else if (what == "size") change([&](QTextCharFormat &f) { f.setProperty(QTextFormat::FontPixelSize, std::clamp(value.toInt(), 6, 200)); });
    else if (what == "grow") {
        static const QList<int> steps{8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 24, 28, 32, 36, 40, 48, 60, 72, 96};
        change([&](QTextCharFormat &f) {
            const int px = f.intProperty(QTextFormat::FontPixelSize) ? f.intProperty(QTextFormat::FontPixelSize) : st.size;
            int to = px;
            if (value.toInt() > 0) { for (int s : steps) if (s > px) { to = s; break; } }
            else for (int s : steps) if (s < px) to = s;
            f.setProperty(QTextFormat::FontPixelSize, to);
        });
    } else if (what == "color") {
        const bool last = value.toString() == "last";
        const QColor col(last ? Theme::get().prefs().value("text/colour", "#e5534b").toString() : value.toString());
        if (!last && col.isValid()) Theme::get().prefs().setValue("text/colour", col.name());
        change([&](QTextCharFormat &f) {
            if (f.boolProperty(rich::AutoInkProp) && !col.isValid()) return;
            f.clearProperty(rich::AutoInkProp);
            // the page's own ink is no colour of its own: it follows the theme
            if (col.isValid()) f.setForeground(col);
            else f.clearForeground();
        });
    } else if (what == "highlight") {
        // "last": the colour chosen last, or none where it is already
        const bool last = value.toString() == "last";
        QColor col(last ? Theme::get().prefs().value("text/highlight", "#fff3a3").toString() : value.toString());
        const QColor dark("#1d1d1f");
        if (last) {
            QTextCursor on = c;
            takeWord(on);
            if (allHave(on, [&](const QTextCharFormat &f) { return f.background().style() != Qt::NoBrush && f.background().color() == col; })) col = QColor();
        } else if (col.isValid()) {
            Theme::get().prefs().setValue("text/highlight", col.name());
        }
        change([&](QTextCharFormat &f) {
            f.clearProperty(rich::MarkProp);
            if (col.isValid()) {
                f.setBackground(col);
                f.setForeground(dark);
                f.clearProperty(rich::AutoInkProp);
            } else {
                f.clearBackground();
                if (f.foreground().color() == dark) f.clearForeground(); // it was darkened for the highlight
            }
        });
    } else if (what == "dir") {
        rich::setDirection(c, value.toString());
        if (QTextTable *tb = c.currentTable()) tbl::dress(tb, st);
    } else if (what == "align") {
        rich::setAlign(c, value.toString());
        if (value.toString().isEmpty()) rich::centreFormulas(t->document());
        if (QTextTable *tb = c.currentTable()) tbl::dress(tb, st);
    } else if (what == "copystyle") {
        // of the first letter selected, or the one behind the cursor
        QTextCursor at = c;
        if (c.hasSelection()) { at.setPosition(c.selectionStart()); at.movePosition(QTextCursor::NextCharacter); }
        else if (c.atBlockStart() && !c.atBlockEnd()) at.movePosition(QTextCursor::NextCharacter);
        HeldStyle &h = heldStyle();
        h.text = rich::typing(at.charFormat());
        h.text.clearProperty(QTextFormat::IsAnchor);
        h.text.clearProperty(QTextFormat::AnchorHref);
        if (at.charFormat().isAnchor()) { h.text.clearForeground(); h.text.clearProperty(QTextFormat::TextUnderlineStyle); h.text.clearProperty(QTextFormat::FontUnderline); }
        h.tag = at.blockFormat().stringProperty(rich::TagProp);
        h.align = at.blockFormat().stringProperty(rich::AlignProp);
        h.held = true;
        emit toast("Text style copied");
        return;
    } else if (what == "pastestyle") {
        const HeldStyle &h = heldStyle();
        if (!h.held) { emit toast("Copy a text style first (Ctrl+Alt+C)"); return; }
        c.beginEditBlock();
        // whole lines take the kind of line too: a heading makes headings
        const auto lines = rich::blocks(c);
        const bool whole = c.hasSelection() ? c.selectionStart() <= lines.first().position()
                                                  && c.selectionEnd() >= lines.last().position() + lines.last().length() - 1
                                            : false;
        const bool heading = h.tag == "h1" || h.tag == "h2" || h.tag == "h3" || h.tag == "pre" || h.tag == "blockquote";
        const QString now = c.blockFormat().stringProperty(rich::TagProp);
        if (whole && (heading || now.startsWith('h') || now == "pre" || now == "blockquote")) rich::setBlockTag(c, heading ? h.tag : "div", st);
        if (whole && !h.align.isEmpty()) rich::setAlign(c, h.align);
        change([&](QTextCharFormat &f) {
            if (f.hasProperty(rich::TodoProp) || f.hasProperty(rich::LinkPProp)) return;
            QTextCharFormat n = h.text;
            if (f.isAnchor()) { n.setAnchor(true); n.setAnchorHref(f.anchorHref()); n.setForeground(f.foreground()); n.setFontUnderline(true); }
            for (int p : {int(QTextFormat::ObjectType), int(rich::TexProp), int(rich::TexLineProp), int(rich::TexInkProp)})
                if (f.hasProperty(p)) n.setProperty(p, f.property(p));
            // a heading's own colour, given to words that are no heading, is a colour like any other
            if (!whole && n.boolProperty(rich::AutoInkProp)) n.clearProperty(rich::AutoInkProp);
            if (!whole && n.fontWeight() == QFont::DemiBold) n.setFontWeight(QFont::Bold);
            f = n;
        });
        c.endEditBlock();
    } else if (what == "code" || (what == "style" && value.toString() == "pre")) {
        const bool already = c.blockFormat().stringProperty(rich::TagProp) == "pre";
        if (what == "code" || !already) t->setTextCursor(rich::toggleCode(c, st));
    } else if (what == "language") {
        rich::setLanguage(c, value.toString());
    } else if (what == "style") {
        rich::setBlockTag(c, value.toString(), st);
    } else if (what == "bullets" || what == "numbers") {
        const auto style = what == "bullets" ? QTextListFormat::ListDisc : QTextListFormat::ListDecimal;
        const auto lines = rich::blocks(c);
        const bool all = std::all_of(lines.begin(), lines.end(), [&](const QTextBlock &b) {
            return b.textList() && (b.textList()->format().style() == QTextListFormat::ListDecimal) == (what == "numbers");
        });
        if (all) {
            c.beginEditBlock();
            for (const QTextBlock &b : lines) leaveList(b);
            c.endEditBlock();
        } else {
            QTextListFormat lf;
            lf.setStyle(style);
            lf.setIndent(1);
            c.createList(lf);
        }
    } else if (what == "indent" || what == "outdent") {
        const int d = what == "indent" ? 1 : -1;
        if (QTextList *l = c.currentList()) {
            QTextListFormat lf = l->format();
            const int level = lf.indent() + d;
            if (level < 1) {
                c.beginEditBlock();
                for (const QTextBlock &b : rich::blocks(c)) leaveList(b);
                c.endEditBlock();
            } else {
                lf.setIndent(std::min(level, 6));
                c.createList(lf);
            }
        } else if (d > 0) {
            c.insertText("    ", rich::typing(c.charFormat()));
        } else { // up to four spaces in front go
            QTextCursor e(c.block());
            const QString text = c.block().text();
            int n = 0;
            while (n < 4 && n < text.size() && text[n] == ' ') ++n;
            e.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, n);
            if (n) e.removeSelectedText();
        }
    } else if (what == "todo") {
        QTextCursor line(c.block());
        line.movePosition(QTextCursor::StartOfBlock);
        const QString text = c.block().text();
        if (text.startsWith(QChar(0x2610)) || text.startsWith(QChar(0x2611))) {
            line.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, text.size() > 1 && text[1] == ' ' ? 2 : 1);
            line.removeSelectedText();
        } else {
            QTextCharFormat plain = rich::typing(line.charFormat());
            QTextCharFormat box = plain;
            box.setProperty(rich::TodoProp, 0);
            box.setForeground(st.mute);
            box.setFontFamilies({"Segoe UI Symbol"});
            box.setProperty(QTextFormat::FontPixelSize, st.size);
            const bool atStart = c.positionInBlock() == 0;
            line.insertText(QString(QChar(0x2610)), box);
            line.insertText(" ", plain);
            if (atStart) { c.setPosition(line.position()); t->setTextCursor(c); }
        }
    } else if (what == "clear") {
        if (!c.hasSelection()) {
            c.movePosition(QTextCursor::StartOfBlock);
            c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        }
        c.beginEditBlock();
        const auto lines = rich::blocks(c);
        if (c.selectionStart() <= lines.first().position() && c.selectionEnd() >= lines.last().position() + lines.last().length() - 1) {
            bool plain = true;
            for (const QTextBlock &b : lines) plain &= b.blockFormat().stringProperty(rich::TagProp) == "div" || b.textList();
            if (!plain) rich::setBlockTag(c, "div", st);
            rich::setAlign(c, {});
        }
        rich::reformat(c, [&](QTextCharFormat &f) {
            if (f.hasProperty(rich::TodoProp) || f.hasProperty(rich::LinkPProp)) return;
            QTextCharFormat n;
            n.setProperty(QTextFormat::FontPixelSize, st.size);
            for (int p : {int(QTextFormat::ObjectType), int(rich::TexProp), int(rich::TexLineProp), int(rich::TexInkProp)})
                if (f.hasProperty(p)) n.setProperty(p, f.property(p));
            if (f.boolProperty(rich::AutoInkProp)) { n.setForeground(f.foreground()); n.setFontWeight(f.fontWeight()); n.setProperty(rich::AutoInkProp, true); }
            f = n;
        });
        rich::centreFormulas(t->document());
        if (QTextTable *tb = c.currentTable()) tbl::dress(tb, st);
        c.endEditBlock();
        t->setTextCursor(c);
    } else if (what == "table") {
        const QSize size = value.toSize().isValid() && !value.toSize().isEmpty() ? value.toSize() : QSize(3, 3);
        const QString dir = c.blockFormat().stringProperty(rich::DirProp);
        const bool right = dir == "rtl" || (dir != "ltr" && (c.block().text().isEmpty() ? rich::mostlyArabic(t->toPlainText()) : c.block().textDirection() == Qt::RightToLeft));
        c.beginEditBlock();
        c.movePosition(QTextCursor::EndOfBlock);
        QTextTable *tb = tbl::create(c, size.height(), size.width(), right, st);
        c.endEditBlock();
        t->setTextCursor(tb->cellAt(0, right ? tb->columns() - 1 : 0).firstCursorPosition());
        widenFor(t);
    } else { // the Table tab
        if (!c.currentTable()) { emit toast("Put the cursor in a table first"); return; }
        if (!tbl::edit(c, what, value.toString(), st)) {
            emit toast(what == "merge" ? "Select the cells to join first: drag across them" : "That is not possible here");
            return;
        }
        t->setTextCursor(c);
        widenFor(t);
    }
    dressCode(t);
    emit stateChanged();
}

// ---------------------------------------------------------------- inserting

void PageView::insertHtml(const QString &html, QPointF at, double width) {
    if (m_id.isEmpty() || m_readOnly) return;
    if (at.x() < 0) at = viewSpot();
    m_caret.reset();
    pushUndo();
    if (width <= 0) width = std::min(520.0, std::max(200.0, viewport()->width() / zoom() - 80));
    const QJsonObject b{{"id", newId()}, {"x", std::round(at.x())}, {"y", std::round(at.y())},
                        {"w", std::round(width)}, {"html", html}};
    m_data.blocks << b;
    TextBox *t = addTextItem(b);
    m_edited.insert(b.value("id").toString());
    m_textUndoPending = false;
    if (html.isEmpty()) {
        t->setFocus();
        m_textUndoPending = true; // the undo step for the new box is already there
    } else {
        commitTexts(); // as it will be stored: an undo step taken next holds that, with the ids of its lines
    }
    markDirty();
}

void PageView::paintStyle(bool on) {
    if (on) {
        if (!inText()) { emit toast("Put the cursor in the text whose style you want"); emit stateChanged(); return; }
        formatText("copystyle");
    }
    m_painting = on;
    emit stateChanged();
}

void PageView::insertTextBox() { insertHtml({}, newSpot()); }

/// Code that has just come into a box gets its colours and its card.
void PageView::dressCode(TextBox *t) {
    if (t && t->view) code::dress(t->document(), lightPage() || m_pdfPage);
}

/// A table of many columns gets a box it can be read in.
void PageView::widenFor(TextBox *t) {
    const int i = blockIndex(t->id()), columns = tbl::widest(t->document());
    const double want = std::min(1100.0, columns * 95.0);
    if (i < 0 || t->textWidth() >= want) return;
    m_data.blocks[i].insert("w", std::round(want));
    t->setTextWidth(want);
    markDirty();
    viewport()->update();
}

void PageView::insertTable(int rows, int columns) {
    if (m_id.isEmpty() || m_readOnly) return;
    // where the cursor is; on empty paper, in a box of its own
    if (!(m_lastBox && m_lastBox->view && m_lastBox->hasFocus())) insertHtml({}, newSpot(), std::max(420.0, columns * 105.0));
    formatText("table", QSize(columns, rows));
}

/// The formula at the cursor (the selected one, or the one just before or after it).
static QTextCursor formulaAt(const QTextCursor &c) {
    for (int at : {c.selectionStart(), c.position() - 1}) {
        if (at < 0) continue;
        QTextCursor f(c.document());
        f.setPosition(at);
        if (!f.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor)) continue;
        if (f.charFormat().objectType() == rich::MathObject) return f;
    }
    return {};
}

bool PageView::onFormula() const {
    const QTextCursor c = textCursorNow();
    return !c.isNull() && !formulaAt(c).isNull();
}

void PageView::editFormula() {
    if (m_id.isEmpty() || m_readOnly) return;
    QPointer<TextBox> t = m_lastBox && m_lastBox->view && m_lastBox->hasFocus() ? m_lastBox.data() : nullptr;
    const QPointF spot = newSpot();
    QTextCursor on = t ? formulaAt(t->textCursor()) : QTextCursor();
    QString tex = on.isNull() ? QString() : on.charFormat().stringProperty(rich::TexProp);
    bool own = !on.isNull() && on.charFormat().boolProperty(rich::TexLineProp);
    if (on.isNull() && !t) own = true;
    if (!askFormula(this, &tex, &own) || tex.trimmed().isEmpty()) return;
    if (!t) { // a box of its own
        const QString in = tex.trimmed().toHtmlEscaped();
        insertHtml(own ? "<div dir=\"ltr\">\\[" + in + "\\]</div>" : "<div dir=\"auto\">\\(" + in + "\\)</div>", spot, 460);
        emit stateChanged();
        return;
    }
    if (!t->view) return; // its page was closed meanwhile
    t->setFocus();
    QTextCursor c = on.isNull() ? t->textCursor() : on;
    c.beginEditBlock();
    if (c.hasSelection()) c.removeSelectedText();
    if (own && on.isNull() && !c.block().text().trimmed().isEmpty() && !c.currentList()) {
        QTextBlockFormat bf = c.blockFormat();
        bf.clearProperty(rich::IdProp);
        c.insertBlock(bf, rich::typing(c.charFormat()));
    }
    rich::insertFormula(c, tex, own, textStyle(t));
    c.endEditBlock();
    t->setTextCursor(c);
    emit stateChanged();
}

/// The first key after a click on empty paper makes the text box there.
bool PageView::startTyping(QKeyEvent *e) {
    if (!m_caret || m_readOnly || m_tools->tool != Tool::Type) return false;
    const bool altGr = (e->modifiers() & Qt::ControlModifier) && (e->modifiers() & Qt::AltModifier);
    if ((e->modifiers() & Qt::ControlModifier) && !altGr) return false;
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        m_caret->ry() += textStyle().lineHeight;
        viewport()->update();
        return true;
    }
    if (e->text().isEmpty() || !e->text().at(0).isPrint()) return false;
    const QPointF at = *m_caret;
    const QString dir = std::exchange(m_nextDir, {});
    m_caret.reset();
    // written from the right, the words begin at the caret and go to its left
    insertHtml({}, dir == "rtl" ? QPointF(std::max(0.0, at.x() - 460), at.y()) : at, 460);
    if (!dir.isEmpty()) formatText("dir", dir);
    QGraphicsView::keyPressEvent(e); // the box has the focus now and takes the letter
    return true;
}

/// A picture as it is kept: not larger than needed, under a new id, without a place.
QJsonObject PageView::pictureRecord(const QImage &source) const {
    QImage img = source;
    if (std::max(img.width(), img.height()) > 1600)
        img = img.scaled(1600, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    // small pictures (and those with transparency) stay PNG
    const bool png = img.hasAlphaChannel() || img.width() * img.height() < 300000;
    img.save(&buf, png ? "PNG" : "JPG", png ? -1 : 86);
    const double w = std::min<double>(620, img.width()), h = std::max(1.0, w * img.height() / img.width());
    return {{"id", newId()}, {"w", std::round(w)}, {"h", std::round(h)}, {"r", 0},
            {"src", QString("data:image/%1;base64,").arg(png ? "png" : "jpeg") + QString::fromLatin1(bytes.toBase64())}};
}

void PageView::insertImage(const QImage &source, QPointF at, TextBox *writing) {
    if (m_id.isEmpty() || m_readOnly || source.isNull()) return;
    insertPicture(pictureRecord(source), at, writing);
}

void PageView::insertPicture(QJsonObject o, QPointF at, TextBox *writing) {
    const QString id = o.value("id").toString();
    double w = o.value("w").toDouble(), h = o.value("h").toDouble();
    Drop to;
    if (at.x() >= 0) to = dropAt(at);
    else if (!writing) writing = writingBox();
    if (at.x() < 0 && !writing && m_caret) { // where one was about to write: the box begins with it
        const QPointF spot = *m_caret;
        const QString dir = std::exchange(m_nextDir, {});
        const double wide = std::max(460.0, w);
        insertHtml({}, dir == "rtl" ? QPointF(std::max(0.0, spot.x() - wide), spot.y()) : spot, wide);
        if (!dir.isEmpty()) formatText("dir", dir);
        writing = m_lastBox;
    }
    if (TextBox *t = to.box ? to.box.data() : writing) {
        QTextDocument *doc = t->document();
        QTextCursor c = to.box ? QTextCursor(doc->findBlockByNumber(to.line)) : t->textCursor();
        // as wide as there is room for: in a table, that is its cell
        const double room = std::max(24.0, doc->documentLayout()->blockBoundingRect(c.block()).width());
        if (w > room) { h = h * room / w; w = room; }
        rich::givePicture(doc, o);
        lookPictures(t, doc);
        if (to.box) rich::setPicture(c, to.after, id, w, h, {}, textStyle(t));
        else rich::insertPicture(c, id, w, h, textStyle(t));
        t->setFocus();
        t->setTextCursor(c);
        updateBars();
        viewport()->update();
        emit stateChanged();
        return;
    }
    if (at.x() < 0) {
        const QPointF mid = mapToScene(viewport()->rect().center());
        at = {std::max(0.0, mid.x() - w / 2), std::max(0.0, mid.y() - h / 2)};
    }
    pushUndo();
    o.insert("x", std::round(at.x()));
    o.insert("y", std::round(at.y()));
    m_data.images << o;
    placeImages();
    markDirty();
    if (m_tools->tool == Tool::Type) m_selImage = id;
    updateBars();
    viewport()->update();
}

bool PageView::insertImageFile(const QString &path, TextBox *writing) {
    QImage img(path);
    if (img.isNull())
        if (QFile f(path); f.size() < 200'000'000 && f.open(QIODevice::ReadOnly)) img = systemImage(f.readAll());
    if (img.isNull()) { emit toast("That file is not a picture"); return false; }
    insertImage(img, {-1, -1}, writing);
    return true;
}

void PageView::insertTemplate(const QString &src, double w, double h, bool keep) {
    if (m_id.isEmpty() || m_readOnly || w <= 0 || h <= 0) return;
    const double k = std::min({1.0, viewport()->width() * 0.8 / zoom() / w, viewport()->height() * 0.8 / zoom() / h});
    w = std::round(w * k);
    h = std::round(h * k);
    const QPointF mid = mapToScene(viewport()->rect().center());
    double x = std::max(0.0, std::round(mid.x() - w / 2)), y = std::max(0.0, std::round(mid.y() - h / 2));
    for (int i = 0; i < 20; ++i) {
        bool taken = false;
        for (const QJsonObject &o : std::as_const(m_data.images))
            taken |= std::abs(o.value("x").toDouble() - x) < 10 && std::abs(o.value("y").toDouble() - y) < 10;
        if (!taken) break;
        x += 28;
        y += 28;
    }
    pushUndo();
    const QString id = newId();
    QJsonObject o{{"id", id}, {"x", x}, {"y", y}, {"w", w}, {"h", h}, {"src", src}, {"tpl", 1}};
    if (keep) o.insert("keep", 1);
    m_data.images << o;
    placeImages();
    markDirty();
    if (m_tools->tool == Tool::Type) m_selImage = id;
    updateBars();
    viewport()->update();
}

bool PageView::insertPdf(const QString &fileId, const QString &name, const QList<QSizeF> &sizes) {
    if (m_id.isEmpty() || m_readOnly || sizes.isEmpty()) return false;
    QJsonArray pages;
    for (const QSizeF &s : sizes) pages << QJsonArray{std::round(s.width() * 10) / 10, std::round(s.height() * 10) / 10};
    const QPointF at = viewSpot();
    pushUndo();
    m_data.pdfs << QJsonObject{{"id", newId()}, {"file", fileId}, {"name", name}, {"x", std::round(at.x())},
                               {"y", std::round(at.y())}, {"w", 794}, {"pages", pages}};
    markDirty();
    rebuild();
    return true;
}

void PageView::removePdfs() {
    if (m_data.pdfs.isEmpty() || m_pdfPage || m_readOnly) return;
    pushUndo();
    m_data.pdfs.clear();
    markDirty();
    rebuild();
    emit toast("PDF removed — Undo brings it back");
}

void PageView::insertDateTime() {
    const QString now = QLocale::system().toString(QDateTime::currentDateTime(), QLocale::ShortFormat);
    if (m_lastBox && m_lastBox->view && m_lastBox->hasFocus()) {
        QTextCursor c = m_lastBox->textCursor();
        c.insertText(now);
    } else {
        insertHtml("<div dir=\"auto\">" + now.toHtmlEscaped() + "</div>", newSpot(), 260);
    }
}

static QString clipboardLink() {
    const QString t = QApplication::clipboard()->text().trimmed();
    return t.startsWith("nlink:") ? t : QString();
}

void PageView::copyPageLink() {
    if (m_id.isEmpty()) return;
    toClipboard("nlink:" + m_id);
    emit toast("Page link copied — paste it anywhere with Ctrl+V");
}

void PageView::copyLineLink() {
    TextBox *t = m_lastBox;
    if (!t || !t->view) { emit toast("Put the cursor in a line first"); return; }
    QTextCursor c = t->textCursor();
    QString id = rich::storedId(c.blockFormat());
    if (id.isEmpty()) {
        id = newId();
        QTextBlockFormat f;
        f.setProperty(rich::IdProp, id);
        c.mergeBlockFormat(f);
        m_edited.insert(t->id());
        markDirty();
        save();
    }
    toClipboard("nlink:" + m_id + '/' + id);
    emit toast("Link to this line copied");
}

/// A link put into a line that is being typed.
void PageView::insertLink(TextBox *t, const QString &page, const QString &block, const QString &label) {
    QTextCursor c = t->textCursor();
    const QTextCharFormat before = c.charFormat();
    QTextCharFormat link = before;
    QColor fill = textStyle().accent;
    link.setForeground(fill);
    fill.setAlpha(46);
    link.setBackground(fill);
    link.setProperty(rich::LinkPProp, page);
    link.setProperty(rich::LinkBProp, block);
    c.beginEditBlock();
    if (!c.hasSelection() && !c.atBlockStart() && !c.document()->characterAt(c.position() - 1).isSpace()) c.insertText(" ", before);
    c.insertText(label, link);
    c.insertText(" ", before);
    c.endEditBlock();
    t->setTextCursor(c);
}

void PageView::pasteLink() {
    if (m_id.isEmpty() || m_readOnly) return;
    const QString link = clipboardLink();
    if (link.isEmpty()) { emit toast("Copy a link first (right-click a page › Copy link)"); return; }
    const QString rest = link.mid(6);
    const QString page = rest.section('/', 0, 0);
    QString block = rest.section('/', 1, 1);
    if (!isSafeId(page)) return;
    if (!isSafeId(block)) block.clear();
    QString label = m_lib->item(page).value("title").toString();
    if (label.isEmpty()) label = "Untitled page";
    if (m_lastBox && m_lastBox->view && m_lastBox->hasFocus()) {
        insertLink(m_lastBox, page, block, label);
        return;
    }
    const QString html = QString("<div dir=\"auto\" data-id=\"%1\"><a class=\"nlink\" contenteditable=\"false\" data-p=\"%2\" "
                                 "data-b=\"%3\" href=\"#\">%4</a></div>")
                             .arg(newId(), page, block, label.toHtmlEscaped());
    insertHtml(html, newSpot(), 260);
}

/// The pictures that came along with copied HTML: written into it, or as files that Word, OneNote and others leave in the
/// folder for passing things. Nothing is fetched from the network, and no other file is read.
static QString givenPictures(const QString &html, double room, const std::function<QJsonObject(const QImage &)> &record, QList<QJsonObject> *out) {
    static const QRegularExpression tag("<img\\b[^>]*>", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression source("\\bsrc\\s*=\\s*(\"([^\"]*)\"|'([^']*)')", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression width("\\bwidth\\s*=\\s*[\"']?([\\d.]+)(?![\\d.%])", QRegularExpression::CaseInsensitiveOption);
    const QString passing = QFileInfo(QDir::tempPath()).canonicalFilePath() + '/';
    QString made;
    qsizetype from = 0;
    for (auto it = tag.globalMatch(html); it.hasNext() && out->size() < 60;) {
        const auto m = it.next();
        const auto s = source.match(m.captured());
        QString src = s.captured(2) + s.captured(3);
        QImage img;
        if (src.startsWith("data:image/", Qt::CaseInsensitive)) {
            img = QImage::fromData(dataUrlBytes(src));
        } else if (src.startsWith("file:", Qt::CaseInsensitive)) {
            const QString path = QDir::fromNativeSeparators(QUrl(src.replace("&amp;", "&")).toLocalFile());
            if (path.startsWith("//")) continue; // on another computer: not even looked for
            const QFileInfo f(path);
            if (f.canonicalFilePath().startsWith(passing, Qt::CaseInsensitive)) img = QImage(f.canonicalFilePath());
        }
        if (img.isNull()) continue;
        QJsonObject o = record(img);
        double w = o.value("w").toDouble(), h = o.value("h").toDouble();
        if (const double said = width.match(m.captured()).captured(1).toDouble(); said >= 8) { h = h * said / w; w = said; }
        if (w > room) { h = h * room / w; w = room; }
        *out << o;
        made += QStringView(html).mid(from, m.capturedStart() - from);
        made += rich::pictureHtml(o.value("id").toString(), w, std::max(1.0, h));
        from = m.capturedEnd();
    }
    return made + html.mid(from);
}

/// Things copied on a page, put on this one. Without a place they go a little beside where they were, or into the
/// middle of the view when that is out of sight. `beside`: always beside.
void PageView::placeCopies(const QJsonObject &o, std::optional<QPointF> at, bool beside) {
    if (m_id.isEmpty() || m_readOnly) return;
    QRectF all;
    for (const QJsonValue &v : o.value("strokes").toArray()) { Stroke s = Stroke::fromJson(v.toObject()); s.updateBox(); all |= s.box; }
    for (const QJsonValue &v : o.value("images").toArray()) if (!standsInText(v.toObject())) all |= imageRect(v.toObject());
    for (const QJsonValue &v : o.value("blocks").toArray()) all |= blockRect(v.toObject());
    if (all.isNull()) return;
    QPointF d(24, 24);
    const QRectF seen = mapToScene(viewport()->rect()).boundingRect();
    if (at) d = *at - all.topLeft();
    else if (!beside && !seen.contains(all.translated(d).center())) d = seen.center() - all.center();
    d = {std::round(std::max(d.x(), -all.left())), std::round(std::max(d.y(), -all.top()))};
    pushUndo();
    m_caret.reset();
    clearSelection();
    for (const QJsonValue &v : o.value("strokes").toArray()) {
        Stroke s = Stroke::fromJson(v.toObject());
        s.raw.insert("id", newId());
        s.translate(d.x(), d.y());
        m_selStrokes.insert(int(m_data.strokes.size()));
        m_data.strokes << s;
    }
    QHash<QString, QString> boxes; // those with pictures in them: the old id and the new
    QHash<QString, QHash<QString, QString>> named;
    for (const QJsonValue &v : o.value("images").toArray())
        if (const QJsonObject i = v.toObject(); standsInText(i)) {
            boxes.insert(i.value("in").toString(), newId());
            named[i.value("in").toString()].insert(i.value("id").toString(), newId());
        }
    for (const char *key : {"images", "blocks"}) { // the text is given its pictures when it is made
        for (const QJsonValue &v : o.value(QLatin1String(key)).toArray()) {
            QJsonObject x = v.toObject();
            const QString was = x.value("id").toString(), in = x.value("in").toString();
            x.insert("id", !in.isEmpty() ? named.value(in).value(was) : boxes.value(was, newId()));
            if (!in.isEmpty()) x.insert("in", boxes.value(in));
            if (named.contains(was)) {
                QString html = x.value("html").toString();
                const auto ids = named.value(was);
                for (auto it = ids.begin(); it != ids.end(); ++it) html.replace("<img data-id=\"x-" + it.key() + '"', "<img data-id=\"x-" + it.value() + '"');
                x.insert("html", html);
            }
            x.insert("x", x.value("x").toDouble() + d.x());
            x.insert("y", x.value("y").toDouble() + d.y());
            if (QLatin1String(key) == QLatin1String("blocks")) {
                m_selBlocks.insert(x.value("id").toString());
                m_data.blocks << x;
                addTextItem(x);
            } else {
                if (in.isEmpty()) m_selImages.insert(x.value("id").toString());
                m_data.images << x;
            }
        }
    }
    placeImages();
    if (m_selImages.size() == 1 && m_selStrokes.isEmpty() && m_selBlocks.isEmpty() && m_tools->tool == Tool::Type) {
        m_selImage = *m_selImages.cbegin(); // one picture: with its handles
        m_selImages.clear();
    }
    inkChanged();
    markDirty();
    updateBars();
    viewport()->update();
}

void PageView::paste(bool plain) {
    if (m_id.isEmpty() || m_readOnly) return;
    const QMimeData *m = QApplication::clipboard()->mimeData();
    if (!m) return;
    TextBox *t = m_lastBox && m_lastBox->view && m_lastBox->hasFocus() ? m_lastBox.data() : nullptr;
    const std::optional<QPointF> spot = std::exchange(m_pasteAt, {});
    if (m->hasFormat("application/x-shadownote")) {
        const QJsonObject o = QJsonDocument::fromJson(m->data("application/x-shadownote")).object();
        const QJsonArray images = o.value("images").toArray();
        // a picture alone goes where one is writing
        if (t && images.size() == 1 && o.value("strokes").toArray().isEmpty() && o.value("blocks").toArray().isEmpty() && !images.first().toObject().contains("tpl")) {
            QJsonObject one = images.first().toObject();
            for (const char *k : {"lock", "back", "in"}) one.remove(QLatin1String(k));
            one.insert("id", newId());
            one.insert("r", 0);
            insertPicture(one, {-1, -1}, t);
            return;
        }
        placeCopies(o, spot ? spot : m_caret, false);
        return;
    }
    if (!t && m->hasImage()) { insertImage(qvariant_cast<QImage>(m->imageData()), spot.value_or(QPointF(-1, -1))); return; }
    if (!t && m->hasUrls()) {
        for (const QUrl &u : m->urls()) insertImageFile(u.toLocalFile());
        return;
    }
    if (!clipboardLink().isEmpty()) { pasteLink(); return; }
    const QString text = m->text();
    if (t && !plain && !m->hasFormat(kTextMime)) { // pictures without words go in as pictures
        if (m->hasImage() && text.trimmed().isEmpty()) { insertImage(qvariant_cast<QImage>(m->imageData()), {-1, -1}, t); return; }
        const QList<QUrl> files = m->urls();
        if (!files.isEmpty() && std::all_of(files.begin(), files.end(), [](const QUrl &u) { return u.isLocalFile() && !QImageReader::imageFormat(u.toLocalFile()).isEmpty(); })) {
            for (const QUrl &u : files) insertImageFile(u.toLocalFile(), t);
            return;
        }
    }
    QString html;
    QList<QJsonObject> pictures; // in the text, each under a new id
    if (plain) html = md::plainToHtml(text);
    else if (m->hasFormat(kTextMime)) {
        html = QString::fromUtf8(m->data(kTextMime));
        for (const QJsonValue &v : QJsonDocument::fromJson(m->data(kPicturesMime)).array()) {
            QJsonObject o = v.toObject();
            const QString id = newId();
            html.replace("<img data-id=\"x-" + o.value("id").toString() + '"', "<img data-id=\"x-" + id + '"');
            o.insert("id", id);
            pictures << o;
        }
    }
    else {
        // Markdown and LaTeX, as ChatGPT and others give them, unless the page they were copied from has them drawn already
        static const QRegularExpression drawn("<(h[1-6]|b|strong|li|table|math|blockquote|pre)[\\s>]|class=\"[^\"]*katex|data-math=", QRegularExpression::CaseInsensitiveOption);
        const bool written = md::looksLike(text);
        // from a code editor: words of one width whose spaces and lines count
        static const QRegularExpression editor("<(div|span|pre)[^>]*style=[\"'][^>]*(Consolas|Courier|Menlo|Monaco|monospace|Mono)[^>]*white-space:\\s*pre", QRegularExpression::CaseInsensitiveOption);
        if (m->hasHtml() && text.contains('\n') && m->html().left(3000).contains(editor)) {
            html = "<pre dir=\"ltr\">" + QString(text).remove('\r').toHtmlEscaped() + "</pre>";
            while (html.endsWith("\n</pre>")) html.remove(html.size() - 7, 1);
        } else if (m->hasHtml() && !(written && !m->html().contains(drawn))) {
            const QString own = givenPictures(m->html(), t ? t->textWidth() : 620, [this](const QImage &i) { return pictureRecord(i); }, &pictures);
            QStringList ids;
            for (const QJsonObject &o : std::as_const(pictures)) ids << o.value("id").toString();
            html = rich::cleanPaste(own, ids);
        }
        if (html.isEmpty()) html = written ? md::toHtml(text) : md::plainToHtml(text);
    }
    if (html.isEmpty()) return;
    if (t) {
        QTextCursor c = t->textCursor();
        if (c.blockFormat().stringProperty(rich::TagProp) == "pre") { // code takes only the letters
            c.insertText(QString(text).remove('\r').replace('\n', QChar::LineSeparator));
        } else if (static const QRegularExpression oneLine("^<div dir=\"\\w+\"( data-id=\"[^\"]*\")?>((?!<div).)*</div>$");
                   oneLine.match(html).hasMatch() && !html.contains("<table")) {
            // words into the middle of a line keep to that line and its look
            rich::insert(c, "<span>" + html.mid(html.indexOf('>') + 1).chopped(6) + "</span>", styleAt(c));
        } else {
            rich::insert(c, html, textStyle(t));
        }
        for (const QJsonObject &o : std::as_const(pictures)) rich::givePicture(t->document(), o);
        lookPictures(t, t->document());
        t->setTextCursor(c);
        widenFor(t);
        dressCode(t);
    } else {
        insertHtml(html, spot.value_or(newSpot()));
        if (TextBox *made = m_boxes.value(m_data.blocks.last().value("id").toString())) {
            for (const QJsonObject &o : std::as_const(pictures)) rich::givePicture(made->document(), o);
            lookPictures(made, made->document());
            m_edited.insert(made->id());
            commitTexts();
            widenFor(made);
        }
    }
    emit stateChanged();
}

/// The page's text, at the size the cursor writes in.
rich::Style PageView::styleAt(const QTextCursor &c) const {
    rich::Style st = textStyle(m_lastBox);
    if (const int px = c.charFormat().intProperty(QTextFormat::FontPixelSize)) st.size = px;
    return st;
}

void PageView::eraseAllInk() {
    if (m_data.strokes.isEmpty() || m_readOnly) return;
    pushUndo();
    clearSelection();
    m_data.strokes.clear();
    inkChanged();
    markDirty();
    emit toast("Ink erased — Undo brings it back");
}

void PageView::scrollToBlock(const QString &blockId) {
    for (auto it = m_boxes.constBegin(); it != m_boxes.constEnd(); ++it) {
        TextBox *t = it.value();
        for (QTextBlock b = t->document()->begin(); b.isValid(); b = b.next()) {
            if (b.blockFormat().stringProperty(rich::IdProp) != rich::bareId(blockId)) continue;
            const QRectF r = t->document()->documentLayout()->blockBoundingRect(b).translated(t->pos());
            centerOn(r.center());
            flashRect(r);
            return;
        }
    }
}

void PageView::flashRect(const QRectF &r) {
    m_flash = r.adjusted(-6, -3, 6, 3);
    m_flashTimer.start();
    viewport()->update();
}

// ---------------------------------------------------------------- floating bars

static QToolButton *barButton(QWidget *bar, const QString &text, const QString &tip, std::function<void()> fn) {
    auto *b = new QToolButton(bar);
    b->setText(text);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::NoFocus);
    b->setCursor(Qt::PointingHandCursor);
    bar->layout()->addWidget(b);
    QObject::connect(b, &QToolButton::clicked, bar, fn);
    return b;
}

static QFrame *makeBar(QWidget *parent) {
    auto *f = new QFrame(parent);
    f->setObjectName("floatBar");
    auto *l = new QHBoxLayout(f);
    l->setContentsMargins(4, 4, 4, 4);
    l->setSpacing(2);
    f->hide();
    return f;
}

void PageView::buildBars() {
    m_selBar = makeBar(viewport());
    barButton(m_selBar, "Colour", "Colour the selected ink", [this] {
        QMenu m(this);
        pick::heading(m, "Ink colour");
        pick::swatches(m, QList<pick::Choice>{{"auto", "Page ink", inkColor()}}
                              + pick::named({"#e5534b|Red", "#f08c3a|Orange", "#e8c547|Yellow", "#3fbf7f|Green", "#2fb5b5|Teal",
                                             "#4f8ff7|Blue", "#986ee2|Purple", "#e46fb4|Pink", "#8e8e94|Grey"}),
                       {}, 5, [this](const QString &col) {
                           if (m_selStrokes.isEmpty()) return;
                           pushUndo();
                           for (int i : std::as_const(m_selStrokes)) m_data.strokes[i].setColor(col);
                           markDirty();
                           inkChanged();
                           viewport()->update();
                       });
        m.exec(QCursor::pos());
    });
    barButton(m_selBar, "Cut", "Cut (Ctrl+X)", [this] { cutSelection(); });
    barButton(m_selBar, "Copy", "Copy (Ctrl+C)", [this] { copySelection(); });
    barButton(m_selBar, "Duplicate", "Duplicate (Ctrl+D)", [this] { duplicateSelection(); });
    barButton(m_selBar, "Template", "Keep as my template", [this] { newTemplateFromPage(); });
    barButton(m_selBar, "Delete", "Delete", [this] { deleteSelection(); });

    m_imgBar = makeBar(viewport());
    auto change = [this](std::function<void(QJsonObject &)> fn) {
        const int i = imageIndex(m_selImage);
        if (i < 0) return;
        QJsonObject o = m_data.images.at(i);
        fn(o);
        if (o == m_data.images.at(i)) return; // nothing to undo
        pushUndo();
        m_data.images[i] = o;
        placeImages();
        markDirty();
        updateBars();
        viewport()->update();
    };
    auto turn = [change](double d) {
        change([d](QJsonObject &o) { o.insert("r", std::fmod(o.value("r").toDouble() + d + 360, 360)); });
    };
    barButton(m_imgBar, "Cut", "Cut (Ctrl+X)", [this] { cutSelection(); });
    barButton(m_imgBar, "Copy", "Copy (Ctrl+C)", [this] { copySelection(); emit toast("Picture copied"); });
    barButton(m_imgBar, "Duplicate", "Duplicate (Ctrl+D)", [this] { duplicateSelection(); });
    barButton(m_imgBar, "−90°", "Rotate left", [turn] { turn(-90); });
    barButton(m_imgBar, "+90°", "Rotate right", [turn] { turn(90); });
    barButton(m_imgBar, "0°", "Straighten", [change] { change([](QJsonObject &o) { o.insert("r", 0); }); });
    barButton(m_imgBar, "Behind / front", "Behind or in front of text", [change] {
        change([](QJsonObject &o) { o.insert("back", o.value("back").toInt() ? 0 : 1); });
    });
    m_lockBtn = barButton(m_imgBar, "Lock", "Lock in place", [change] {
        change([](QJsonObject &o) { o.insert("lock", o.value("lock").toInt() ? 0 : 1); });
    });
    barButton(m_imgBar, "Into the text", "Make it part of the text box under it, or of a new one", [this] { pictureIntoText(); });
    barButton(m_imgBar, "Delete", "Delete (Del)", [this] { deleteSelection(); });

    m_txtBar = makeBar(viewport());
    barButton(m_txtBar, "Cut", "Cut (Ctrl+X)", [this] { copyText(true); updateBars(); });
    barButton(m_txtBar, "Copy", "Copy (Ctrl+C)", [this] { copyText(false); emit toast("Picture copied"); });
    for (const auto &[text, side] : {std::pair{"Left", "left"}, {"Middle", "center"}, {"Right", "right"}})
        barButton(m_txtBar, text, "Where it stands on its line", [this, side = QString(side)] { formatText("align", side); updateBars(); viewport()->update(); });
    barButton(m_txtBar, "Out of the text", "Put it on the page by itself", [this] { pictureOutOfText(); });
    barButton(m_txtBar, "Delete", "Delete (Del)", [this] {
        if (const InText p = pickedPicture()) { rich::takePicture(p.box->textCursor()); updateBars(); }
    });

    m_blkBar = makeBar(viewport());
    barButton(m_blkBar, "Cut", "Cut (Ctrl+X)", [this] { cutSelection(); });
    barButton(m_blkBar, "Copy", "Copy (Ctrl+C)", [this] { copySelection(); });
    barButton(m_blkBar, "Delete box", "Delete (Del)", [this] { deleteSelection(); });

    m_pdfBar = makeBar(viewport());
    barButton(m_pdfBar, "Copy", "Copy the selected words (Ctrl+C)", [this] { copySelection(); });

    m_pill = new QToolButton(viewport());
    m_pill->setObjectName("toast");
    m_pill->setFocusPolicy(Qt::NoFocus);
    m_pill->setCursor(Qt::PointingHandCursor);
    m_pill->hide();
    connect(m_pill, &QToolButton::clicked, this, [this] {
        QMenu m(this);
        m.addAction("Go to page…", this, [this] {
            bool ok = false;
            const int n = QInputDialog::getInt(this, "Go to page", "Page number", 1, 1, int(m_pdfRects.size()), 1, &ok);
            if (ok) gotoPdfPage(n - 1);
        });
        m.addAction("First page", this, [this] { gotoPdfPage(0); });
        m.addAction("Last page", this, [this] { gotoPdfPage(int(m_pdfRects.size()) - 1); });
        m.addAction("Pages panel", this, [this] { togglePagesPanel(); });
        m.exec(QCursor::pos());
    });
}

void PageView::updateBars() {
    if (!m_selBar) return;
    auto place = [this](QFrame *bar, const QRectF &scene) {
        bar->adjustSize();
        const QRect r = mapFromScene(scene).boundingRect();
        int x = r.center().x() - bar->width() / 2, y = r.top() - bar->height() - 34;
        if (y < 4) y = r.bottom() + 12;
        bar->move(std::clamp(x, 4, std::max(4, viewport()->width() - bar->width() - 4)),
                  std::clamp(y, 4, std::max(4, viewport()->height() - bar->height() - 4)));
        bar->show();
        bar->raise();
    };
    const bool any = !m_selStrokes.isEmpty() || !m_selBlocks.isEmpty() || !m_selImages.isEmpty();
    if (any && m_act != Act::MoveSel) place(m_selBar, selectionRect());
    else m_selBar->hide();
    const int i = imageIndex(m_selImage);
    if (i >= 0 && m_act == Act::None) {
        m_lockBtn->setText(m_data.images[i].value("lock").toInt() ? "Unlock" : "Lock");
        place(m_imgBar, imageRect(m_data.images[i]));
    } else {
        m_imgBar->hide();
    }
    if (const InText p = m_act == Act::None ? pickedPicture() : InText()) place(m_txtBar, p.rect);
    else m_txtBar->hide();
    if (m_boxes.contains(m_selBlock) && m_act == Act::None) place(m_blkBar, m_boxes.value(m_selBlock)->sceneBoundingRect());
    else m_blkBar->hide();
    if (!m_pdfPicked.isEmpty() && m_act == Act::None) {
        QRectF r;
        for (const PdfPick &p : std::as_const(m_pdfPicked)) for (const QRectF &l : p.lines) r |= l;
        place(m_pdfBar, r);
    } else {
        m_pdfBar->hide();
    }
    updatePill();
}

void PageView::updatePill() {
    if (!m_pill) return;
    if (m_pdfRects.isEmpty() || m_id.isEmpty()) {
        m_pill->hide();
        if (m_pages) m_pages->hide();
        return;
    }
    const double mid = mapToScene(viewport()->rect().center()).y();
    int cur = 0;
    for (int i = 0; i < m_pdfRects.size(); ++i)
        if (m_pdfRects[i].rect.top() <= mid) cur = i;
    m_pill->setText(QString("%1 / %2").arg(cur + 1).arg(m_pdfRects.size()));
    m_pill->adjustSize();
    m_pill->move(viewport()->width() - m_pill->width() - 14, viewport()->height() - m_pill->height() - 14);
    m_pill->show();
}

void PageView::gotoPdfPage(int index) {
    if (index < 0 || index >= m_pdfRects.size()) return;
    const QRectF r = m_pdfRects[index].rect;
    const double top = mapFromScene(QPointF(0, r.top() - 8)).y();
    verticalScrollBar()->setValue(verticalScrollBar()->value() + int(top));
}

void PageView::togglePagesPanel() {
    if (m_pages && m_pages->isVisible()) { m_pages->hide(); return; }
    delete m_pages;
    m_pages = new QFrame(viewport());
    m_pages->setObjectName("card");
    auto *l = new QVBoxLayout(m_pages);
    auto *list = new QListWidget(m_pages);
    list->setViewMode(QListView::IconMode);
    list->setMovement(QListView::Static);
    list->setIconSize(QSize(140, 190));
    list->setSpacing(6);
    list->setFocusPolicy(Qt::NoFocus);
    l->addWidget(list);
    for (int i = 0; i < m_pdfRects.size(); ++i) {
        auto *it = new QListWidgetItem(QString::number(i + 1), list);
        it->setSizeHint(QSize(156, 214));
    }
    connect(list, &QListWidget::itemClicked, this, [this, list](QListWidgetItem *it) { gotoPdfPage(list->row(it)); });
    connect(list->verticalScrollBar(), &QScrollBar::valueChanged, this, &PageView::fillThumbnails);
    m_pages->setGeometry(viewport()->width() - 196, 8, 188, viewport()->height() - 60);
    m_pages->show();
    QTimer::singleShot(0, this, &PageView::fillThumbnails); // once the list has laid its rows out
}

// Only the pages in sight in the panel are drawn small: a long document would fill the memory otherwise.
void PageView::fillThumbnails() {
    auto *list = m_pages && m_pages->isVisible() ? m_pages->findChild<QListWidget *>() : nullptr;
    if (!list) return;
    const QRect seen = list->viewport()->rect().adjusted(0, -220, 0, 220);
    for (int i = 0; i < list->count() && i < m_pdfRects.size(); ++i) {
        QListWidgetItem *it = list->item(i);
        if (!it->icon().isNull() || !list->visualItemRect(it).intersects(seen)) continue;
        const QImage img = PdfStore::get().page(m_pdfRects[i].file, m_pdfRects[i].index, 200);
        if (!img.isNull()) it->setIcon(QIcon(QPixmap::fromImage(img.scaledToWidth(140, Qt::SmoothTransformation))));
    }
}

// ---------------------------------------------------------------- section summary

void PageView::buildCard() {
    delete m_card;
    m_card = nullptr;
    const QJsonObject item = m_lib->item(m_id);
    if (item.value("type").toString() != "section") return;
    m_card = new QFrame(viewport());
    m_card->setObjectName("card");
    auto *l = new QVBoxLayout(m_card);
    auto *head = new QToolButton(m_card);
    head->setText("Section summary");
    head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    head->setIconSize(QSize(12, 12));
    head->setIcon(Theme::get().icon("down"));
    head->setFocusPolicy(Qt::NoFocus);
    auto *top = new QHBoxLayout;
    top->addWidget(head);
    top->addStretch();
    auto *shut = new QToolButton(m_card);
    shut->setIcon(Theme::get().icon("close"));
    shut->setIconSize(QSize(14, 14));
    shut->setToolTip("Close the summary");
    shut->setFocusPolicy(Qt::NoFocus);
    shut->setCursor(Qt::PointingHandCursor);
    connect(shut, &QToolButton::clicked, m_card, &QWidget::hide);
    top->addWidget(shut);
    l->addLayout(top);
    auto *body = new QWidget(m_card);
    auto *bl = new QVBoxLayout(body);
    bl->setContentsMargins(0, 0, 0, 0);
    l->addWidget(body);
    auto button = [&](QLayout *to, const QString &text, std::function<void()> fn) {
        auto *b = new QToolButton;
        b->setText(text);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QToolButton::clicked, this, fn);
        to->addWidget(b);
        return b;
    };
    auto caption = [&](const QString &text) {
        auto *c = new QLabel(text, body);
        c->setObjectName("mute");
        bl->addWidget(c);
    };
    caption("Pages");
    for (const QJsonObject &p : m_lib->children(m_id, {"page"})) {
        const QString pid = p.value("id").toString(), title = p.value("title").toString();
        button(bl, title.isEmpty() ? "Untitled page" : title, [this, pid] { emit linkActivated(pid, {}); });
    }
    caption("Pinned links");
    const QJsonArray links = item.value("links").toArray();
    for (const QJsonValue &v : links) {
        const QJsonObject link = v.toObject();
        const QString lid = link.value("id").toString();
        auto *row = new QHBoxLayout;
        bl->addLayout(row);
        auto *pinned = button(row, link.value("label").toString(), [this, link] {
            emit linkActivated(link.value("p").toString(), link.value("b").toString());
        });
        pinned->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        pinned->setIconSize(QSize(14, 14));
        pinned->setIcon(Theme::get().icon("link"));
        row->addStretch();
        button(row, "Rename", [this, lid] {
            QJsonArray a = m_lib->item(m_id).value("links").toArray();
            for (int i = 0; i < a.size(); ++i) {
                QJsonObject o = a[i].toObject();
                if (o.value("id").toString() != lid) continue;
                bool ok = false;
                const QString n = QInputDialog::getText(this, "Rename link", "Label", QLineEdit::Normal, o.value("label").toString(), &ok);
                if (!ok) return;
                o.insert("label", n.left(120));
                a[i] = o;
            }
            m_lib->setField(m_id, "links", a);
            QTimer::singleShot(0, this, [this] { buildCard(); });
        });
        auto *unpin = button(row, {}, [this, lid] {
            QJsonArray a = m_lib->item(m_id).value("links").toArray(), keep;
            for (const QJsonValue &x : std::as_const(a))
                if (x.toObject().value("id").toString() != lid) keep << x;
            m_lib->setField(m_id, "links", keep);
            QTimer::singleShot(0, this, [this] { buildCard(); });
        });
        unpin->setToolTip("Unpin this link");
        unpin->setIconSize(QSize(14, 14));
        unpin->setIcon(Theme::get().icon("close"));
    }
    button(bl, "Paste (pin the copied link)", [this] {
        const QString link = clipboardLink();
        QJsonArray a = m_lib->item(m_id).value("links").toArray();
        if (link.isEmpty() || a.size() >= 200) { emit toast("Copy a link first"); return; }
        const QString p = link.mid(6).section('/', 0, 0), b = link.mid(6).section('/', 1, 1);
        const QString title = m_lib->item(p).value("title").toString();
        a << QJsonObject{{"id", newId()}, {"p", p}, {"b", b}, {"label", title.isEmpty() ? "Link" : title.left(120)}};
        m_lib->setField(m_id, "links", a);
        QTimer::singleShot(0, this, [this] { buildCard(); });
    });
    connect(head, &QToolButton::clicked, this, [this, body, head] {
        body->setVisible(!body->isVisible());
        head->setIcon(Theme::get().icon(body->isVisible() ? "down" : "right"));
        m_card->adjustSize();
        m_card->move(viewport()->width() - m_card->width() - 16, 14);
    });
    m_card->show();
    m_card->adjustSize();
    m_card->move(viewport()->width() - m_card->width() - 16, 14);
}

void PageView::resizeEvent(QResizeEvent *e) {
    QGraphicsView::resizeEvent(e);
    if (m_card) m_card->move(viewport()->width() - m_card->width() - 16, 14);
    if (m_pages) m_pages->setGeometry(viewport()->width() - 196, 8, 188, viewport()->height() - 60);
    if (m_small) m_small->settle();
    updateBars();
}

void PageView::scrollContentsBy(int dx, int dy) {
    // the floating widgets are children of the viewport: they must not scroll with the page
    QGraphicsView::scrollContentsBy(dx, dy);
    // the drawing in the corner stays where it is: put back there, and taken away where it was moved to
    if (const QRect at = corner(); !at.isEmpty()) {
        viewport()->update(at);
        viewport()->update(at.translated(dx, dy));
    }
    if (m_card) m_card->move(viewport()->width() - m_card->width() - 16, 14);
    if (m_pages) m_pages->setGeometry(viewport()->width() - 196, 8, 188, viewport()->height() - 60);
    if (m_small) m_small->settle(); // and the frame goes along with the page
    updateBars();
}

void PageView::setSmallWindow(bool on) {
    if (on == (m_small != nullptr)) return;
    if (on) {
        if (m_id.isEmpty()) return;
        m_small = new SmallWindow(this);
        m_small->pageOpened();
    } else {
        // it may have asked for this itself
        SmallWindow *gone = std::exchange(m_small, nullptr);
        gone->hide();
        gone->handle()->hide();
        gone->deleteLater();
    }
    viewport()->update();
    emit stateChanged();
}

// ---------------------------------------------------------------- painting

void PageView::drawBackground(QPainter *g, const QRectF &exposed) {
    const Theme &th = Theme::get();
    // At a scaling like 125 % the edge of what is painted anew falls within a pixel: a fill that ends there covers only
    // part of it, and the dark of the window behind shows as a thin line. The fills reach past it (the clip holds them).
    const double past = 2 / zoom();
    const QRectF rect = exposed.adjusted(-past, -past, past, past);
    g->fillRect(rect, th.c(th.p().desk));
    if (m_id.isEmpty() || m_pdfPage) return;
    const QRectF area = rect.intersected(QRectF(QPointF(0, 0), m_board));
    if (area.isEmpty()) return;
    const bool dressed = th.skin() && th.skin()->paper;
    paintSheet(g, area, [&] {
        if (!dressed) return;
        g->save();
        g->resetTransform();
        paintPaper(g, viewportTransform().mapRect(area).intersected(QRectF(viewport()->rect())), viewportTransform().map(QPointF(0, 0)), zoom());
        g->restore();
    });
    if (dressed) {
        g->save();
        g->resetTransform();
        g->setRenderHint(QPainter::Antialiasing, false);
        paintCorner(g);
        g->restore();
    }
}

void PageView::paintArea(QPainter &g, const QRectF &target, const QRectF &area) {
    const Theme &th = Theme::get();
    g.fillRect(target, th.c(th.p().desk));
    const QRectF sheet = area.intersected(QRectF(QPointF(0, 0), m_board));
    if (sheet.isEmpty()) return;
    const double k = target.width() / area.width();
    const QPointF origin = target.topLeft() - area.topLeft() * k;
    if (!m_pdfPage) {
        g.save();
        g.translate(origin);
        g.scale(k, k);
        paintSheet(&g, sheet, [&] {
            if (!th.skin() || !th.skin()->paper) return;
            g.save();
            g.resetTransform();
            paintPaper(&g, QRectF(origin + sheet.topLeft() * k, sheet.size() * k), origin, k);
            g.restore();
        });
        g.restore();
    }
    m_forSmall = true;
    g.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    m_scene.render(&g, target, area, Qt::IgnoreAspectRatio);
    m_forSmall = false;
}

/// The paper, its lines and the A4 guides. `dressing`: what the look puts between paper and lines.
void PageView::paintSheet(QPainter *g, const QRectF &area, const std::function<void()> &dressing) {
    const Theme &th = Theme::get();
    g->fillRect(area, paperColor());
    dressing();
    g->setRenderHint(QPainter::Antialiasing, false);
    paintRules(*g, area, m_paper, paperColor(), false, th.skin() ? th.skin()->rule : QColor(), headArea());
    if (m_paper.value("a4").toBool()) {
        const QSizeF cell = a4Cell(m_paper);
        const int columns = std::max(1, int(std::round(m_board.width() / cell.width())));
        QPen pen(QColor(140, 140, 150, 130), 1, Qt::DashLine);
        pen.setCosmetic(true);
        g->setPen(pen);
        for (double x = cell.width(); x < m_board.width(); x += cell.width()) g->drawLine(QLineF(x, area.top(), x, area.bottom()));
        for (double y = cell.height(); y < m_board.height(); y += cell.height()) g->drawLine(QLineF(area.left(), y, area.right(), y));
        QFont f(qApp->font().family());
        f.setPixelSize(22);
        g->setFont(f);
        g->setPen(QColor(140, 140, 150, 150));
        for (int c = int(area.left() / cell.width()); c * cell.width() < area.right(); ++c)
            for (int r = int(area.top() / cell.height()); r * cell.height() < area.bottom(); ++r)
                g->drawText(QRectF((c + 1) * cell.width() - 90, (r + 1) * cell.height() - 44, 78, 34),
                            Qt::AlignRight | Qt::AlignBottom, QString::number(sheetNumber(c, r, columns)));
    }
    g->setRenderHint(QPainter::Antialiasing, true);
}

void PageView::paintPaper(QPainter *g, const QRectF &r, const QPointF &top, double zoom) const {
    const Skin *k = Theme::get().skin();
    if (!k || !k->paper || m_id.isEmpty() || m_pdfPage || !m_paper.value("bg").toString().isEmpty() || r.isEmpty()) return;
    if (k->wash) {
        QColor from = QColor::fromRgb(k->wash), to = from;
        to.setAlpha(0);
        QLinearGradient down(0, top.y(), 0, top.y() + 900 * zoom);
        down.setColorAt(0, from);
        down.setColorAt(1, to);
        g->fillRect(r.intersected(QRectF(r.left(), top.y() - 100, r.width(), 900 * zoom + 100)), down);
    }
    skin::grain(*g, r.toAlignedRect(), top.toPoint());
}

QRect PageView::corner() const {
    if (m_id.isEmpty() || m_pdfPage || !m_paper.value("bg").toString().isEmpty()) return {};
    const QSize size = skin::cornerSize();
    // a small page is for writing
    if (size.isEmpty() || viewport()->width() < size.width() * 4 / 3 || viewport()->height() < size.height() * 5 / 2) return {};
    return QRect(QPoint(viewport()->width(), viewport()->height()) + m_beyond - QPoint(size.width(), size.height()), size);
}

void PageView::paintCorner(QPainter *g) const {
    const QRect at = corner();
    if (at.isEmpty()) return;
    g->setRenderHint(QPainter::SmoothPixmapTransform);
    g->drawPixmap(at.topLeft(), skin::drawing(Theme::get().skin()->picture("Corner"), at.size(), viewport()->devicePixelRatioF()));
}

void PageView::setBeyond(const QPoint &p) {
    if (p == m_beyond) return;
    m_beyond = p;
    viewport()->update();
}

void PageView::paintBeyond(QPainter *g, const QRectF &r) const {
    if (m_id.isEmpty() || m_pdfPage) return;
    const Skin *k = Theme::get().skin();
    g->save();
    g->setRenderHint(QPainter::Antialiasing, false);
    g->setTransform(viewportTransform(), true);
    paintRules(*g, viewportTransform().inverted().mapRect(r), m_paper, paperColor(), false, k ? k->rule : QColor(), headArea());
    g->restore();
}

} // namespace sn
