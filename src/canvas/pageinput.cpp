// Pen, mouse, touch and keys on the page: drawing, erasing, lasso, shapes, the ruler and the tool wheel.
#include "pageview.h"
#include "clip.h"
#include "smallwindow.h"
#include "tables.h"
#include "ui/theme.h"
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QTextTable>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileDialog>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QMimeData>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTabletEvent>
#include <QTextDocumentFragment>
#include <QTextLayout>
#include <QTextBlock>
#include <QTextList>
#include <QToolButton>
#include <QTouchEvent>
#include <QUrl>
#include <cmath>

namespace sn {

static constexpr double kRulerLen = 520, kRulerH = 64;

static Pen heldPen(const ToolState &t) {
    const auto pens = Theme::get().pens();
    return pens.value(std::clamp(t.pen, 0, int(pens.size()) - 1));
}

// ---------------------------------------------------------------- events from the devices

bool PageView::viewportEvent(QEvent *e) {
    switch (e->type()) {
    case QEvent::TabletPress:
    case QEvent::TabletMove:
    case QEvent::TabletRelease: {
        auto *t = static_cast<QTabletEvent *>(e);
        const bool eraser = t->pointerType() == QPointingDevice::PointerType::Eraser;
        m_penPos = t->position();
        m_penClock.start();
        if (e->type() == QEvent::TabletPress) {
            emit activated(this);
            // pen on a button bar: let it work as a mouse
            if (QWidget *w = viewport()->childAt(t->position().toPoint()); w) { t->ignore(); return true; }
            m_penDown = true;
            press(t->position(), t->pressure(), eraser ? Src::PenEraser : Src::Pen, t->button(), t->modifiers());
        } else if (e->type() == QEvent::TabletMove) {
            if (!m_penDown) { t->accept(); return true; }
            move(t->position(), t->pressure());
        } else {
            if (!m_penDown) { t->ignore(); return true; }
            m_penDown = false;
            release(t->position());
        }
        t->accept(); // no mouse event is made up from it
        return true;
    }
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
        return touch(static_cast<QTouchEvent *>(e));
    default:
        break;
    }
    return QGraphicsView::viewportEvent(e);
}

bool PageView::isPalm(QPointF p) const {
    if (!m_tools->palmRejection || !m_penClock.isValid()) return false;
    if (!m_penDown && m_penClock.elapsed() > 1200) return false;
    const bool right = !m_tools->hand.startsWith('l');
    const QChar pos = m_tools->hand.size() > 1 ? m_tools->hand[1] : QChar('b');
    double dx = p.x() - m_penPos.x();
    const double dy = p.y() - m_penPos.y();
    if (!right) dx = -dx;
    const double top = pos == 'a' ? -420 : pos == 's' ? -200 : -60;
    return dx > -90 && dx < 620 && dy > top && dy < 620;
}

bool PageView::touch(QTouchEvent *e) {
    e->accept();
    QList<QPointF> pts;
    for (const QEventPoint &p : e->points())
        if (p.state() != QEventPoint::Released && !isPalm(p.position())) pts << p.position();
    if (e->type() == QEvent::TouchEnd || e->type() == QEvent::TouchCancel) {
        if (m_fingers == 1 && m_src == Src::Finger && m_act != Act::None) release(m_lastVp);
        m_fingers = 0;
        return true;
    }
    if (pts.size() >= 2) {
        const QPointF mid = (pts[0] + pts[1]) / 2;
        const double dist = QLineF(pts[0], pts[1]).length();
        if (m_fingers != 2) {
            cancelInk();
            m_fingers = 2;
        } else if (m_pinchDist > 1) {
            setZoom(zoom() * dist / m_pinchDist, mid.toPoint());
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - int(mid.x() - m_pinchMid.x()));
            verticalScrollBar()->setValue(verticalScrollBar()->value() - int(mid.y() - m_pinchMid.y()));
        }
        m_pinchDist = dist;
        m_pinchMid = mid;
    } else if (pts.size() == 1 && m_fingers < 2) {
        if (m_fingers == 0) {
            m_fingers = 1;
            emit activated(this);
            press(pts[0], 0.5, Src::Finger, Qt::LeftButton, {});
        } else {
            move(pts[0], 0.5);
        }
    }
    return true;
}

void PageView::mousePressEvent(QMouseEvent *e) {
    emit activated(this);
    if (e->source() != Qt::MouseEventNotSynthesized) { e->accept(); return; }
    if (e->button() == Qt::MiddleButton) {
        m_act = Act::Pan;
        m_lastVp = e->position();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (e->button() == Qt::RightButton) {
        // right button: the tool wheel while drawing, a menu while typing
        if (m_tools->tool != Tool::Type && !m_readOnly && !m_id.isEmpty()) openWheel(e->position());
        return;
    }
    press(e->position(), 0.5, Src::Mouse, e->button(), e->modifiers());
    if (m_act == Act::TextPass) QGraphicsView::mousePressEvent(e);
}

void PageView::mouseMoveEvent(QMouseEvent *e) {
    if (e->source() != Qt::MouseEventNotSynthesized) return;
    if (m_act == Act::TextPass || (m_act == Act::None && !m_wheelOpen)) {
        QGraphicsView::mouseMoveEvent(e);
        // the pointer says what a press would do
        const QPointF s = toScene(e->position());
        Qt::CursorShape shape = m_tools->tool == Tool::Type && !m_readOnly ? Qt::IBeamCursor : Qt::CrossCursor;
        if (m_readOnly) shape = Qt::OpenHandCursor;
        if (m_tools->tool == Tool::Type && pdfWordsAt(s) >= 0) shape = Qt::IBeamCursor;
        QRectF hover;
        if (m_tools->tool == Tool::Type && !m_readOnly && m_act == Act::None) {
            for (const QJsonObject &o : std::as_const(m_data.images))
                if (!standsInText(o) && imageRect(o).contains(s) && !o.value("lock").toInt()) { hover = imageRect(o); shape = Qt::SizeAllCursor; }
            const double ring = 10 / zoom();
            for (TextBox *t : std::as_const(m_boxes)) {
                const QRectF r = t->sceneBoundingRect();
                if (!r.adjusted(-ring, -ring - 8, ring + 6, ring).contains(s)) continue;
                hover = r;
                if (const InText p = r.contains(s) ? pictureAt(t, s) : InText()) {
                    hover = p.rect;
                    shape = Qt::SizeAllCursor;
                    continue;
                }
                if (QTextTable *tb = nullptr; r.contains(s) && tbl::edgeAt(t->document(), t->mapFromScene(s), 4 / zoom(), &tb) > 0) {
                    shape = Qt::SplitHCursor;
                    continue;
                }
                if (TextBox *in = nullptr; true) {
                    QTextBlock line;
                    if (codeAt(s, &in, &line) != code::Part::None) { shape = Qt::PointingHandCursor; continue; }
                }
                if (s.x() > r.right() - 2 / zoom()) shape = Qt::SizeHorCursor;
                else if (r.contains(s) && t->hasFocus()) shape = Qt::IBeamCursor;
                else shape = Qt::SizeAllCursor;
            }
        }
        if (hover != m_hover) { m_hover = hover; viewport()->update(); }
        if (m_act == Act::None) viewport()->setCursor(shape);
        return;
    }
    move(e->position(), 0.5);
}

void PageView::mouseReleaseEvent(QMouseEvent *e) {
    if (e->source() != Qt::MouseEventNotSynthesized) return;
    if (e->button() == Qt::RightButton) {
        if (m_wheelOpen) {
            const int i = wheelAt(e->position());
            if (i >= 0) pickWheel(i);
        }
        return;
    }
    if (m_act == Act::TextPass) {
        QGraphicsView::mouseReleaseEvent(e);
        m_act = Act::None;
        if (m_painting && inText() && textCursorNow().hasSelection()) {
            formatText("pastestyle");
            paintStyle(false);
        }
        updateBars();
        emit stateChanged(); // the ribbon shows what is under the cursor
        return;
    }
    release(e->position());
}

void PageView::leaveEvent(QEvent *e) {
    if (!m_hover.isNull()) { m_hover = {}; viewport()->update(); }
    QGraphicsView::leaveEvent(e);
}

QString PageView::linkUnder(TextBox *t, QPointF local, QString *block) const {
    for (QTextBlock b = t->document()->begin(); b.isValid(); b = b.next()) {
        const QTextLayout *layout = b.layout();
        const QPointF p = local - layout->position();
        for (auto it = b.begin(); !it.atEnd(); ++it) {
            const QTextFragment fr = it.fragment();
            const QTextCharFormat cf = fr.charFormat();
            if (!cf.hasProperty(rich::LinkPProp)) continue;
            const int from = fr.position() - b.position(), to = from + fr.length();
            for (int i = 0; i < layout->lineCount(); ++i) {
                const QTextLine line = layout->lineAt(i);
                const int a = std::max(from, line.textStart()), z = std::min(to, line.textStart() + line.textLength());
                if (a >= z) continue;
                const double x1 = line.cursorToX(a), x2 = line.cursorToX(z);
                if (!QRectF(std::min(x1, x2), line.y(), std::abs(x2 - x1), line.height()).contains(p)) continue;
                *block = cf.stringProperty(rich::LinkBProp);
                return cf.stringProperty(rich::LinkPProp);
            }
        }
    }
    return {};
}

void PageView::mouseDoubleClickEvent(QMouseEvent *e) {
    if (m_tools->tool == Tool::Type && e->button() == Qt::LeftButton) { // a word of a PDF
        const QPointF s = toScene(e->position());
        const bool covered = std::any_of(m_boxes.cbegin(), m_boxes.cend(), [&](const TextBox *t) { return t->sceneBoundingRect().contains(s); });
        if (const int page = covered ? -1 : pdfWordsAt(s); page >= 0) {
            const PdfRect &r = m_pdfRects[page];
            if (const auto word = PdfStore::get().wordAt(r.file, r.index, onPdf(page, s)); !word.text.isEmpty()) {
                m_caret.reset();
                m_scene.clearFocus();
                clearSelection();
                m_pdfPicked = {pdfPick(page, word)};
                m_act = Act::None;
                updateBars();
                viewport()->update();
                return;
            }
        }
    }
    if (m_tools->tool == Tool::Type && !m_readOnly && e->button() == Qt::LeftButton) {
        for (TextBox *t : std::as_const(m_boxes))
            if (pictureAt(t, toScene(e->position()))) { press(e->position(), 0.5, Src::Mouse, e->button(), e->modifiers()); return; }
        // on a formula: change it
        if (TextBox *t = m_lastBox; t && inText()) {
            QTextDocument *doc = t->document();
            const int pos = doc->documentLayout()->hitTest(t->mapFromScene(toScene(e->position())), Qt::ExactHit);
            for (int at : {pos, pos - 1}) {
                if (at < 0) continue;
                QTextCursor c(doc);
                c.setPosition(at);
                if (!c.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor) || c.charFormat().objectType() != rich::MathObject) continue;
                t->setTextCursor(c);
                m_act = Act::None;
                QTimer::singleShot(0, this, [this] { editFormula(); }); // once the click is over
                return;
            }
        }
        QGraphicsView::mouseDoubleClickEvent(e);
        emit stateChanged();
    } else mousePressEvent(e);
}

// ---------------------------------------------------------------- one pointer: press, move, release

void PageView::press(QPointF vp, double pressure, Src src, Qt::MouseButton button, Qt::KeyboardModifiers mods) {
    if (m_id.isEmpty()) return;
    const QPointF s = toScene(vp);
    const double z = zoom();
    m_src = src;
    m_start = m_last = s;
    m_startVp = m_lastVp = vp;
    m_act = Act::None;
    m_hover = {};
    if (m_caret) { m_caret.reset(); viewport()->update(); }
    m_nextDir.clear();

    if (m_wheelOpen) { // a tap on the open wheel picks, a tap outside closes
        const int i = wheelAt(vp);
        if (i >= 0) pickWheel(i);
        else { m_wheelOpen = false; viewport()->update(); }
        return;
    }
    if (src == Src::Pen && button == Qt::RightButton) { openWheel(vp); m_act = Act::Wheel; return; }
    if (m_readOnly) {
        if (codeClick(s)) return;
        clearSelection();
        m_act = src == Src::Mouse && pdfWordsAt(s) >= 0 ? Act::PdfText : Act::Pan; // the words of a PDF can be copied here too
        return;
    }
    if (src == Src::Finger && !m_tools->fingerDraws) { m_act = Act::Pan; return; }

    // the ruler sits on top of everything
    if (m_tools->ruler) {
        const QPointF r = rulerTransform().inverted().map(s);
        if (QLineF(r, QPointF(kRulerLen / 2, 0)).length() <= 18) { m_act = Act::TurnRuler; return; }
        if (QRectF(-kRulerLen / 2, -kRulerH / 2 + 8, kRulerLen, kRulerH - 16).contains(r)) {
            for (int i = 0; i < 4; ++i) {
                if (QLineF(r, QPointF(-78 + i * 52, 0)).length() > 18) continue;
                if (i == 0) m_rulerAngle -= 15;
                else if (i == 1) m_rulerAngle += 15;
                else if (i == 2) m_rulerAngle = 0;
                else { m_tools->ruler = false; emit toolPicked(); }
                viewport()->update();
                return;
            }
            m_act = Act::MoveRuler;
            return;
        }
    }

    Tool tool = m_tools->tool;
    if (src == Src::PenEraser) tool = Tool::Eraser;
    // the pen draws even while typing
    if (src == Src::Pen && tool == Tool::Type && m_tools->penAlwaysDraws) tool = Tool::Pen;
    if (src == Src::Finger && tool == Tool::Type) { m_act = Act::Pan; return; }

    if (tool == Tool::Type) {
        if (codeClick(s)) return;
        const double h = 16 / z;
        // picture handles first
        const int sel = imageIndex(m_selImage);
        if (sel >= 0 && !m_data.images[sel].value("lock").toInt()) {
            const QJsonObject &o = m_data.images[sel];
            const QRectF r(o.value("x").toDouble(), o.value("y").toDouble(), o.value("w").toDouble(), o.value("h").toDouble());
            QTransform t;
            t.translate(r.center().x(), r.center().y());
            t.rotate(o.value("r").toDouble());
            const QPointF local = t.inverted().map(s);
            const QPointF corners[4]{{-r.width() / 2, -r.height() / 2}, {r.width() / 2, -r.height() / 2},
                                     {r.width() / 2, r.height() / 2}, {-r.width() / 2, r.height() / 2}};
            if (QLineF(local, QPointF(0, -r.height() / 2 - 26 / z)).length() <= h) m_act = Act::TurnImage;
            for (int i = 0; i < 4; ++i)
                if (QLineF(local, corners[i]).length() <= h) { m_act = Act::SizeImage; m_corner = i; }
            if (m_act != Act::None) {
                pushUndo();
                m_imageBefore = o;
                updateBars();
                return;
            }
        }
        if (const InText p = pickedPicture()) {
            const QPointF corners[4]{p.rect.topLeft(), p.rect.topRight(), p.rect.bottomRight(), p.rect.bottomLeft()};
            for (int i = 0; i < 4; ++i) {
                if (QLineF(s, corners[i]).length() > h) continue;
                m_act = Act::SizePicture;
                m_corner = i;
                m_imageBefore = {{"x", p.rect.x()}, {"y", p.rect.y()}, {"w", p.rect.width()}, {"h", p.rect.height()}};
                m_boxWidth = p.box->textWidth();
                m_resized = false;
                updateBars();
                return;
            }
        }
        // a text box: inside it, or in the band around it, which moves it (its right side sets the width)
        const double ring = 10 / z;
        for (TextBox *t : std::as_const(m_boxes)) {
            const QRectF r = t->sceneBoundingRect();
            const bool inside = r.contains(s);
            if (!inside && !r.adjusted(-ring, -ring - 8, ring + 6, ring).contains(s)) continue;
            const bool edge = s.x() > r.right() - 2 / z && s.y() >= r.top() && s.y() <= r.bottom();
            if (!inside || edge) {
                pushUndo();
                m_scene.clearFocus();
                clearSelection();
                m_selBlock = t->id();
                m_act = edge ? Act::SizeBlock : Act::MoveBlock;
                updateBars();
                viewport()->update();
                return;
            }
            clearSelection();
            if (const InText p = mods == Qt::NoModifier ? pictureAt(t, s) : InText()) {
                pickPicture(p);
                m_act = Act::PressPicture;
                updateBars();
                viewport()->update();
                return;
            }
            const QPointF local = t->mapFromScene(s);
            if (QTextTable *tb = nullptr; (m_sizeColumn = tbl::edgeAt(t->document(), local, 4 / z, &tb)) > 0) {
                m_sizeTable = tb;
                m_sizeEdges = tbl::edges(tb);
                m_sized = false;
                m_lastBox = t;
                m_act = Act::SizeColumn;
                return;
            }
            QString line;
            const QString page = linkUnder(t, local, &line);
            if (!page.isEmpty()) { emit linkActivated(page, line); return; }
            QTextDocument *doc = t->document();
            const int pos = doc->documentLayout()->hitTest(local, Qt::ExactHit);
            if (pos >= 0) {
                QTextCursor c(doc);
                c.setPosition(pos);
                c.movePosition(QTextCursor::Right);
                const QTextCharFormat cf = c.charFormat();
                if (cf.hasProperty(rich::TodoProp)) {
                    t->setFocus();
                    c.setPosition(pos);
                    c.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor);
                    const bool on = cf.intProperty(rich::TodoProp) != 1;
                    QTextCharFormat box = cf;
                    box.setProperty(rich::TodoProp, on ? 1 : 0);
                    box.setForeground(on ? textStyle().accent : textStyle().mute);
                    c.insertText(QString(QChar(on ? 0x2611 : 0x2610)), box);
                    return;
                }
                if (!cf.anchorHref().isEmpty() && (mods & Qt::ControlModifier)) {
                    QDesktopServices::openUrl(QUrl(cf.anchorHref()));
                    return;
                }
            }
            if (t->hasFocus()) { m_act = Act::TextPass; return; }
            // not being typed in: dragging takes the whole box, a plain click starts typing
            m_selBlock = t->id();
            m_act = Act::PressBlock;
            return;
        }
        if (m_title && m_title->sceneBoundingRect().contains(s)) { m_act = Act::TextPass; return; }
        // pictures, topmost first
        for (int i = int(m_data.images.size()) - 1; i >= 0; --i) {
            const QJsonObject &o = m_data.images[i];
            if (standsInText(o) || !imageRect(o).contains(s)) continue;
            clearSelection();
            m_scene.clearFocus();
            m_selImage = o.value("id").toString();
            if (!o.value("lock").toInt()) {
                pushUndo();
                m_imageBefore = o;
                m_act = Act::MoveImage;
            }
            updateBars();
            viewport()->update();
            return;
        }
        // an existing lasso selection can be dragged
        if (selectionRect().contains(s)) { m_act = Act::MoveSel; pushUndo(); updateBars(); return; }
        m_scene.clearFocus();
        clearSelection();
        if (src == Src::Mouse && pdfWordsAt(s) >= 0) { m_act = Act::PdfText; return; }
        m_act = Act::Marquee;
        m_marquee = QRectF(s, s);
        return;
    }

    m_scene.clearFocus();
    if (tool == Tool::Lasso) {
        if (selectionRect().contains(s)) { pushUndo(); m_act = Act::MoveSel; updateBars(); return; }
        clearSelection();
        m_act = Act::Lasso;
        m_path = QPolygonF{s};
        return;
    }
    clearSelection();
    if (tool == Tool::Eraser) {
        m_act = Act::Erase;
        m_erasedSomething = false;
        eraseAt(s);
        viewport()->update();
        return;
    }
    if (tool == Tool::Shape) {
        m_act = Act::Shape;
        m_shape.clear();
        return;
    }
    startInk(s, pressure, src);
}

void PageView::startInk(QPointF s, double pressure, Src src) {
    const Pen pen = heldPen(*m_tools);
    m_live = Stroke::make(pen.highlighter, pen.color, pen.width);
    m_live.noPressure = src != Src::Pen;
    m_live.add(s.x(), s.y(), m_live.noPressure ? 0.5 : pressure);
    m_path = QPolygonF{s};
    m_straightened = false;
    m_hasLive = true;
    m_act = Act::Draw;
    // near the ruler's edge: a straight line along it
    if (m_tools->ruler) {
        const QTransform t = rulerTransform();
        const double y = t.inverted().map(s).y(), x = t.inverted().map(s).x();
        const double half = kRulerH / 2;
        if (std::abs(x) <= kRulerLen / 2 + 20 && std::abs(y) > half - 6 && std::abs(y) < half + 22) {
            const double edge = y < 0 ? -half - pen.width / 2 : half + pen.width / 2;
            const QPointF p = t.map(QPointF(x, edge));
            m_live.p = {p.x(), p.y(), 0.5};
            m_live.straight = true;
            m_path = QPolygonF{p};
            m_straightened = true;
        }
    }
    m_holdTimer.start();
    viewport()->update();
}

void PageView::move(QPointF vp, double pressure) {
    if (m_act == Act::Wheel || (m_wheelOpen && m_act == Act::None)) {
        const int i = wheelAt(vp);
        if (i != m_wheelHover) { m_wheelHover = i; viewport()->update(); }
        return;
    }
    if (m_act == Act::None) return;
    if (m_act == Act::PressBlock) {
        if (QLineF(m_startVp, vp).length() < QApplication::startDragDistance()) return;
        pushUndo();
        m_scene.clearFocus();
        m_act = Act::MoveBlock;
    }
    if (m_act == Act::PressPicture) {
        if (QLineF(m_startVp, vp).length() < QApplication::startDragDistance()) return;
        m_act = Act::MovePicture;
        setCursor(Qt::ClosedHandCursor);
    }
    const QPointF s = toScene(vp);
    const double z = zoom();
    const QPointF d = s - m_last;
    switch (m_act) {
    case Act::Pan:
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - int(std::round(vp.x() - m_lastVp.x())));
        verticalScrollBar()->setValue(verticalScrollBar()->value() - int(std::round(vp.y() - m_lastVp.y())));
        break;
    case Act::Draw: {
        const QPointF prev = m_path.last();
        const double moved = QLineF(prev, s).length();
        if (moved < 0.6 / z) break;
        if (moved > 1.2 && !m_straightened) m_holdTimer.start();
        // only the part of the line that changed is painted again
        const double edge = m_live.w + 4;
        QRectF changed;
        auto include = [&](const QPointF &p) { changed |= QRectF(p.x() - edge, p.y() - edge, 2 * edge, 2 * edge); };
        if (m_straightened) {
            include(m_live.pt(0));
            include(m_live.pt(m_live.count() - 1));
            QPointF end = s;
            const QPointF a = m_live.pt(0);
            if (m_tools->ruler) { // stay on the ruler's edge
                const QTransform t = rulerTransform();
                const QPointF la = t.inverted().map(a);
                if (std::abs(std::abs(la.y()) - kRulerH / 2) < m_live.w) end = t.map(QPointF(t.inverted().map(s).x(), la.y()));
            }
            m_live.p = {a.x(), a.y(), 0.5, end.x(), end.y(), 0.5};
            m_path << s;
            include(end);
        } else {
            m_live.add(s.x(), s.y(), m_live.noPressure ? 0.5 : pressure);
            m_path << s;
            // the curve bends on its neighbours: the last few points cover all that moved
            for (int i = std::max(0, m_live.count() - 4); i < m_live.count(); ++i) include(m_live.pt(i));
        }
        repaintScene(changed);
        if (m_small) m_small->liveInk();
        break;
    }
    case Act::Erase: {
        // erase along the whole way, not only where the pen reported
        for (int i = 1, n = std::max(1, int(QLineF(m_last, s).length() * z / 6)); i <= n; ++i)
            eraseAt(m_last + d * (double(i) / n));
        const double ring = 14 / z; // the circle that shows the eraser, where it was and where it is
        repaintScene(QRectF(m_last, s).normalized().adjusted(-ring, -ring, ring, ring));
        break;
    }
    case Act::Shape:
        m_shape = shapes::make(m_tools->shape, m_start, s, heldPen(*m_tools).width);
        viewport()->update();
        break;
    case Act::Lasso:
        m_path << s;
        viewport()->update();
        break;
    case Act::PdfText:
        if (QLineF(m_startVp, vp).length() >= 4 || !m_pdfPicked.isEmpty()) pickPdfWords(m_start, s);
        break;
    case Act::Marquee:
        m_marquee = QRectF(m_start, s).normalized();
        viewport()->update();
        break;
    case Act::MoveSel:
        m_selOffset += d;
        for (const QString &id : std::as_const(m_selBlocks))
            if (TextBox *t = m_boxes.value(id)) t->moveBy(d.x(), d.y());
        for (int i = 0; i < m_data.images.size(); ++i) {
            if (!m_selImages.contains(m_data.images[i].value("id").toString())) continue;
            QJsonObject &o = m_data.images[i];
            o.insert("x", o.value("x").toDouble() + d.x());
            o.insert("y", o.value("y").toDouble() + d.y());
        }
        if (!m_selImages.isEmpty()) placeImages();
        viewport()->update();
        break;
    case Act::MoveImage:
    case Act::SizeImage:
    case Act::TurnImage: {
        const int i = imageIndex(m_selImage);
        if (i < 0) break;
        const QJsonObject &b = m_imageBefore;
        const QRectF r(b.value("x").toDouble(), b.value("y").toDouble(), b.value("w").toDouble(), b.value("h").toDouble());
        QJsonObject o = m_data.images[i];
        if (m_act == Act::MoveImage) {
            o.insert("x", std::round(std::max(0.0, r.x() + s.x() - m_start.x())));
            o.insert("y", std::round(std::max(0.0, r.y() + s.y() - m_start.y())));
        } else if (m_act == Act::TurnImage) {
            const QPointF v = s - r.center();
            double a = std::fmod(std::atan2(v.x(), -v.y()) * 180 / M_PI + 360, 360);
            const double snap = std::round(a / 15) * 15;
            if (std::abs(a - snap) < 4) a = std::fmod(snap, 360);
            o.insert("r", std::round(a * 10) / 10);
        } else {
            // the opposite corner stays where it is, the shape is kept
            const double sx = m_corner == 1 || m_corner == 2 ? 1 : -1, sy = m_corner >= 2 ? 1 : -1;
            QTransform rot;
            rot.rotate(b.value("r").toDouble());
            const QPointF anchor = r.center() + rot.map(QPointF(-sx * r.width() / 2, -sy * r.height() / 2));
            const QPointF diag = rot.map(QPointF(sx * r.width(), sy * r.height()));
            const double len2 = QPointF::dotProduct(diag, diag);
            const double k = std::max(24 / std::max(1.0, r.width()), QPointF::dotProduct(s - anchor, diag) / std::max(1.0, len2));
            const QPointF centre = anchor + diag * k / 2;
            o.insert("w", std::round(r.width() * k));
            o.insert("h", std::round(r.height() * k));
            o.insert("x", std::round(centre.x() - r.width() * k / 2));
            o.insert("y", std::round(centre.y() - r.height() * k / 2));
        }
        m_data.images[i] = o;
        placeImages();
        viewport()->update();
        break;
    }
    case Act::MoveBlock:
    case Act::SizeBlock:
        if (TextBox *t = m_boxes.value(m_selBlock)) {
            if (m_act == Act::MoveBlock) t->setPos(std::max(0.0, t->x() + d.x()), std::max(0.0, t->y() + d.y()));
            else t->setTextWidth(std::max(60.0, s.x() - t->x()));
            viewport()->update();
        }
        break;
    case Act::MovePicture:
        m_drop = dropAt(s);
        viewport()->update();
        break;
    case Act::SizePicture:
        if (const InText p = pickedPicture()) {
            const QRectF r(m_imageBefore.value("x").toDouble(), m_imageBefore.value("y").toDouble(), m_imageBefore.value("w").toDouble(), m_imageBefore.value("h").toDouble());
            const QPointF diag((m_corner == 1 || m_corner == 2 ? 1 : -1) * r.width(), (m_corner >= 2 ? 1 : -1) * r.height());
            const double k = 1 + QPointF::dotProduct(s - m_start, diag) / std::max(1.0, QPointF::dotProduct(diag, diag));
            QTextCursor c = p.box->textCursor();
            // a box grows with a picture larger than itself; a cell of a table does not
            const double most = c.currentTable() ? std::max(24.0, p.box->document()->documentLayout()->blockBoundingRect(c.block()).width()) : 2400;
            const double w = std::round(std::clamp(r.width() * k, 24.0, most));
            const auto look = c.charFormat();
            if (w == look.doubleProperty(rich::PictureWidthProp)) break;
            QTextCharFormat size;
            size.setProperty(rich::PictureWidthProp, w);
            size.setProperty(rich::PictureHeightProp, std::max(1.0, std::round(w * r.height() / std::max(1.0, r.width()))));
            // one undo step, however long the drag
            if (std::exchange(m_resized, true)) {
                c.joinPreviousEditBlock();
            } else {
                pushUndo();
                m_textUndoPending = true;
                c.beginEditBlock();
            }
            c.mergeCharFormat(size);
            c.endEditBlock();
            if (!c.currentTable()) p.box->setTextWidth(std::max(m_boxWidth, w));
            viewport()->update();
        }
        break;
    case Act::SizeColumn:
        if (TextBox *t = m_lastBox; t && t->view && m_sizeTable && m_sizeColumn + 1 < m_sizeEdges.size()) {
            const double x = std::clamp(t->mapFromScene(s).x(), m_sizeEdges[m_sizeColumn - 1] + 24, std::max(m_sizeEdges[m_sizeColumn - 1] + 24, m_sizeEdges[m_sizeColumn + 1] - 24));
            QList<double> now = m_sizeEdges;
            now[m_sizeColumn] = x;
            // one undo step, however long the drag
            QTextCursor c(t->document());
            if (std::exchange(m_sized, true)) c.joinPreviousEditBlock();
            else c.beginEditBlock();
            tbl::setEdges(m_sizeTable, now);
            c.endEditBlock();
            viewport()->update();
        }
        break;
    case Act::MoveRuler:
        m_rulerPos += d;
        viewport()->update();
        break;
    case Act::TurnRuler: {
        const QPointF v = s - m_rulerPos;
        double a = std::atan2(v.y(), v.x()) * 180 / M_PI;
        const double snap = std::round(a / 15) * 15;
        if (std::abs(a - snap) < 3) a = snap;
        m_rulerAngle = a;
        viewport()->update();
        break;
    }
    default:
        break;
    }
    m_last = s;
    m_lastVp = vp;
}

/// A plain click on empty paper puts the caret there; the box comes with the first letter.
void PageView::clickPaper(QPointF s) {
    const rich::Style st = textStyle();
    double y = s.y() - st.lineHeight / 2;
    if (ruleKind(m_paper.value("rule").toString()) == "lines") y = std::round(y / st.lineHeight) * st.lineHeight;
    if (!m_pdfPage || std::any_of(m_pdfRects.begin(), m_pdfRects.end(), [&](const PdfRect &r) { return r.rect.contains(s); }))
        m_caret = QPointF(std::max(0.0, s.x() - 2), std::max(0.0, y));
}

void PageView::release(QPointF vp) {
    m_holdTimer.stop();
    const QPointF s = toScene(vp);
    const Act act = std::exchange(m_act, Act::None);
    unsetCursor();
    switch (act) {
    case Act::Wheel: {
        const int i = wheelAt(vp);
        if (i >= 0) pickWheel(i); // otherwise it stays open for a tap
        break;
    }
    case Act::Draw: {
        m_act = act;
        const QRectF drawn = finishInk();
        m_act = Act::None;
        if (drawn.isNull()) break;
        // only where the new line is: painting the whole page again takes a moment on a full one
        updateBars();
        repaintScene(drawn);
        emit stateChanged();
        return;
    }
    case Act::Erase:
        if (m_erasedSomething) markDirty();
        break;
    case Act::Shape: {
        if (QLineF(m_start, s).length() > 4) {
            const Pen pen = heldPen(*m_tools);
            pushUndo();
            for (const QPolygonF &line : std::as_const(m_shape)) {
                Stroke st = Stroke::make(false, pen.highlighter ? "auto" : pen.color, pen.highlighter ? 3.5 : pen.width);
                st.noPressure = true;
                st.straight = line.size() == 2;
                for (const QPointF &p : line) st.add(p.x(), p.y(), 0.5);
                st.updateBox();
                m_data.strokes << st;
                addInk(st);
            }
            markDirty();
        }
        m_shape.clear();
        break;
    }
    case Act::Lasso:
        finishLasso();
        break;
    case Act::PressBlock:
        if (TextBox *t = m_boxes.value(m_selBlock)) {
            m_selBlock.clear();
            t->setFocus(Qt::MouseFocusReason);
            const int pos = t->document()->documentLayout()->hitTest(t->mapFromScene(s), Qt::FuzzyHit);
            QTextCursor c = t->textCursor();
            if (pos >= 0) c.setPosition(pos);
            t->setTextCursor(c);
            emit stateChanged();
        }
        break;
    case Act::Marquee:
        if (m_marquee.width() < 4 / zoom() && m_marquee.height() < 4 / zoom()) {
            clickPaper(s);
        } else {
            selectInside(QPolygonF(m_marquee), true);
        }
        m_marquee = {};
        break;
    case Act::PdfText:
        if (m_pdfPicked.isEmpty() && !m_readOnly) clickPaper(s); // a plain click: writing on the PDF starts there
        break;
    case Act::MoveSel: {
        const QPointF off = std::exchange(m_selOffset, {});
        for (int i : std::as_const(m_selStrokes)) m_data.strokes[i].translate(off.x(), off.y());
        for (const QString &id : std::as_const(m_selBlocks)) {
            const int i = blockIndex(id);
            if (i < 0 || !m_boxes.contains(id)) continue;
            m_data.blocks[i].insert("x", std::round(m_boxes.value(id)->x()));
            m_data.blocks[i].insert("y", std::round(m_boxes.value(id)->y()));
        }
        if (off.isNull()) dropUndo();
        else markDirty();
        inkChanged();
        break;
    }
    case Act::MoveImage:
    case Act::SizeImage:
    case Act::TurnImage: {
        const int i = imageIndex(m_selImage);
        if (i >= 0 && m_data.images.at(i) == m_imageBefore) dropUndo();
        else markDirty();
        break;
    }
    case Act::MovePicture: {
        const Drop to = std::exchange(m_drop, {});
        if (const InText p = pickedPicture()) {
            if (to.box) movePicture(p, to);
            else takeOut(p, p.rect.topLeft() + s - m_start);
        }
        break;
    }
    case Act::SizePicture:
        if (const InText p = pickedPicture())
            if (const int i = blockIndex(p.box->id()); i >= 0 && p.box->textWidth() != m_boxWidth) {
                m_data.blocks[i].insert("w", std::round(p.box->textWidth()));
                commitTexts();
                p.box->document()->clearUndoRedoStacks(); // the width belongs to the step, which the text alone does not know
                markDirty();
            }
        if (m_resized) m_textUndoPending = false;
        break;
    case Act::MoveBlock:
    case Act::SizeBlock: {
        const int i = blockIndex(m_selBlock);
        TextBox *t = m_boxes.value(m_selBlock);
        if (i >= 0 && t) {
            const QJsonObject before = m_data.blocks[i];
            m_data.blocks[i].insert("x", std::round(t->x()));
            m_data.blocks[i].insert("y", std::round(t->y()));
            m_data.blocks[i].insert("w", std::round(t->textWidth()));
            if (before == m_data.blocks[i]) dropUndo();
            else markDirty();
        }
        break;
    }
    default:
        break;
    }
    updateBars();
    viewport()->update();
    emit stateChanged();
}

// ---------------------------------------------------------------- ink

void PageView::onHold() {
    if (m_act != Act::Draw) return;
    const double len = shapes::length(m_path);
    if (len < 4) { // held still from the start: the tool wheel
        m_hasLive = false;
        openWheel(m_lastVp);
        m_act = Act::Wheel;
    } else if (len >= 28 && !m_straightened) { // held still at the end: straighten
        const QPointF a = m_live.pt(0), b = m_live.pt(m_live.count() - 1);
        if (QLineF(a, b).length() < len * 0.6) return;
        m_live.p = {a.x(), a.y(), 0.5, b.x(), b.y(), 0.5};
        m_live.straight = true;
        m_straightened = true;
    }
    viewport()->update();
}

QRectF PageView::finishInk() {
    if (!m_hasLive) return {};
    m_hasLive = false;
    Stroke s = m_live;
    // a quick scribble over writing erases it
    if (m_tools->scribbleErase && !s.hl && !s.straight && shapes::isScribble(m_path)) {
        const QRectF b = m_path.boundingRect().adjusted(-4, -4, 4, 4);
        QList<int> hit;
        for (int i = 0; i < m_data.strokes.size(); ++i) {
            const Stroke &o = m_data.strokes[i];
            if (!o.box.intersects(b)) continue;
            int inside = 0;
            for (int k = 0; k < o.count(); ++k) inside += b.contains(o.pt(k));
            if (inside >= 0.4 * o.count()) hit << i;
        }
        if (!hit.isEmpty()) {
            pushUndo();
            QRectF area = b;
            for (auto i = hit.crbegin(); i != hit.crend(); ++i) {
                const Stroke o = m_data.strokes.takeAt(*i);
                area |= o.box.adjusted(-o.w - 2, -o.w - 2, o.w + 2, o.w + 2);
            }
            inkChanged(area);
            markDirty();
            return area;
        }
    }
    s.updateBox();
    pushUndo();
    m_data.strokes << s;
    addInk(s);
    markDirty();
    return s.box.adjusted(-s.w - 2, -s.w - 2, s.w + 2, s.w + 2);
}

void PageView::cancelInk() {
    m_holdTimer.stop();
    m_hasLive = false;
    m_shape.clear();
    m_path.clear();
    if (m_act == Act::Draw || m_act == Act::Shape || m_act == Act::Lasso || m_act == Act::Marquee) m_act = Act::None;
    m_marquee = {};
    viewport()->update();
}

void PageView::eraseAt(QPointF s) {
    const bool part = m_tools->eraser == "part";
    const double r = (part ? 10 : 6) / zoom() + (m_src == Src::Finger ? 6 / zoom() : 0);
    for (int i = int(m_data.strokes.size()) - 1; i >= 0; --i) {
        if (!m_data.strokes[i].box.adjusted(-r, -r, r, r).contains(s)) continue;
        QList<Stroke> parts;
        const bool hit = part ? m_data.strokes[i].split(s, r, &parts) : m_data.strokes[i].near(s, r);
        if (!hit) continue;
        if (!m_erasedSomething) { pushUndo(); m_erasedSomething = true; }
        const QRectF box = m_data.strokes[i].box;
        m_data.strokes.removeAt(i);
        for (int k = 0; k < parts.size(); ++k) m_data.strokes.insert(i + k, parts[k]);
        inkChanged(box);
    }
}

// ---------------------------------------------------------------- selection

void PageView::finishLasso() {
    if (m_path.size() >= 4) selectInside(m_path, false);
    m_path.clear();
}

void PageView::selectInside(const QPolygonF &poly, bool rect) {
    clearSelection();
    const QRectF bounds = poly.boundingRect();
    auto inside = [&](const QPointF &p) { return rect ? bounds.contains(p) : poly.containsPoint(p, Qt::OddEvenFill); };
    for (int i = 0; i < m_data.strokes.size(); ++i) {
        const Stroke &s = m_data.strokes[i];
        if (!s.box.intersects(bounds)) continue;
        int n = 0;
        for (int k = 0; k < s.count(); ++k) n += inside(s.pt(k));
        if (n * 2 >= s.count()) m_selStrokes.insert(i);
    }
    for (auto it = m_boxes.constBegin(); it != m_boxes.constEnd(); ++it)
        if (inside(it.value()->sceneBoundingRect().center())) m_selBlocks.insert(it.key());
    for (const QJsonObject &o : std::as_const(m_data.images))
        if (!standsInText(o) && !o.value("lock").toInt() && inside(imageRect(o).center())) m_selImages.insert(o.value("id").toString());
    if (!m_selStrokes.isEmpty()) inkChanged();
    updateBars();
    viewport()->update();
}

void PageView::clearSelection() {
    m_pdfPicked.clear();
    const bool ink = !m_selStrokes.isEmpty();
    m_selStrokes.clear();
    m_selBlocks.clear();
    m_selImages.clear();
    m_selImage.clear();
    m_selBlock.clear();
    m_selOffset = {};
    if (ink) inkChanged();
    if (m_selBar) updateBars();
    viewport()->update();
}

QRectF PageView::selectionRect() const {
    QRectF r;
    for (int i : m_selStrokes)
        if (i < m_data.strokes.size()) r |= m_data.strokes[i].box.translated(m_selOffset);
    for (const QString &id : m_selBlocks)
        if (const TextBox *t = m_boxes.value(id)) r |= t->sceneBoundingRect();
    for (const QJsonObject &o : m_data.images)
        if (m_selImages.contains(o.value("id").toString())) r |= imageRect(o);
    return r;
}

QJsonObject PageView::selected() {
    commitTexts();
    QJsonArray strokes, blocks, images;
    QSet<QString> taken; // with the pictures in their words
    for (int i : std::as_const(m_selStrokes)) strokes << m_data.strokes[i].toJson();
    for (const QJsonObject &b : std::as_const(m_data.blocks))
        if (m_selBlocks.contains(b.value("id").toString()) || m_selBlock == b.value("id").toString()) {
            blocks << b;
            taken.insert(b.value("id").toString());
        }
    for (const QJsonObject &o : std::as_const(m_data.images))
        if (m_selImages.contains(o.value("id").toString()) || m_selImage == o.value("id").toString() || taken.contains(o.value("in").toString())) images << o;
    if (strokes.isEmpty() && blocks.isEmpty() && images.isEmpty()) return {};
    return {{"strokes", strokes}, {"blocks", blocks}, {"images", images}};
}

void PageView::copySelection() {
    if (pickedPicture()) { copyText(false); return; }
    const QJsonObject o = selected();
    if (o.isEmpty()) {
        if (const QString words = pdfSelection(); !words.isEmpty()) {
            toClipboard(words);
            emit toast("Copied");
        }
        return;
    }
    const QByteArray own = QJsonDocument(o).toJson(QJsonDocument::Compact);
    // for other programs: a picture as a picture, boxes as their words
    const QJsonArray images = o.value("images").toArray();
    QImage img;
    if (images.size() == 1 && o.value("blocks").toArray().isEmpty() && o.value("strokes").toArray().isEmpty())
        img = QImage::fromData(dataUrlBytes(images.first().toObject().value("src").toString()));
    QStringList words;
    for (const QJsonValue &b : o.value("blocks").toArray())
        if (const TextBox *t = m_boxes.value(b.toObject().value("id").toString())) {
            QTextCursor all(t->document());
            all.select(QTextCursor::Document);
            words << rich::selectedText(all);
        }
    toClipboard([=] {
        auto *m = new QMimeData;
        m->setData("application/x-shadownote", own);
        if (!img.isNull()) m->setImageData(img);
        if (!words.isEmpty()) m->setText(words.join("\n\n"));
        return m;
    });
}

void PageView::cutSelection() {
    if (pickedPicture()) { copyText(true); updateBars(); return; }
    if (const int i = imageIndex(m_selImage); i >= 0 && m_data.images[i].value("lock").toInt()) {
        emit toast("This picture is locked: unlock it first");
        return;
    }
    copySelection();
    deleteSelection(true);
}

/// What is on the clipboard stays there.
void PageView::duplicateSelection() { placeCopies(selected(), {}, true); }

// ---------------------------------------------------------------- the words of a PDF

QPointF PageView::onPdf(int page, QPointF s) const {
    const PdfRect &r = m_pdfRects[page];
    return (s - r.rect.topLeft()) * (r.points.width() / std::max(1.0, r.rect.width()));
}

int PageView::pdfWordsAt(QPointF s) const {
    for (int i = 0; i < m_pdfRects.size(); ++i) {
        const PdfRect &r = m_pdfRects[i];
        if (!r.rect.contains(s)) continue;
        const QPointF p = onPdf(i, s);
        for (const QRectF &l : PdfStore::get().words(r.file, r.index).lines)
            if (l.adjusted(-12, -3, 12, 3).contains(p)) return i; // also from a little beside the line
        return -1;
    }
    return -1;
}

PageView::PdfPick PageView::pdfPick(int page, const PdfStore::Words &w) const {
    const PdfRect &r = m_pdfRects[page];
    const double k = r.rect.width() / std::max(1.0, r.points.width());
    PdfPick p{page, {}, w.text};
    for (const QRectF &l : w.lines) {
        const double room = l.height() * 0.12;
        p.lines << QRectF(r.rect.topLeft() + QPointF(l.left(), l.top() - room) * k, QSizeF(l.width(), l.height() + 2 * room) * k);
    }
    return p;
}

void PageView::pickPdfWords(QPointF from, QPointF to) {
    auto nearest = [this](QPointF s) {
        int best = -1;
        double least = 1e18;
        for (int i = 0; i < m_pdfRects.size(); ++i) {
            const QRectF &r = m_pdfRects[i].rect;
            const QPointF q(std::clamp(s.x(), r.left(), r.right()), std::clamp(s.y(), r.top(), r.bottom()));
            if (const double d = QLineF(s, q).length(); d < least) { least = d; best = i; }
        }
        return best;
    };
    int a = nearest(from), z = nearest(to);
    if (a < 0 || z < 0) return;
    if (a > z) { std::swap(a, z); std::swap(from, to); }
    m_pdfPicked.clear();
    using Reach = PdfStore::Reach;
    for (int i = a; i <= z; ++i) {
        const Reach reach = a == z ? Reach::Between : i == a ? Reach::ToEnd : i == z ? Reach::FromStart : Reach::All;
        const auto w = PdfStore::get().wordsBetween(m_pdfRects[i].file, m_pdfRects[i].index, onPdf(i, from), onPdf(i, to), reach);
        if (!w.text.isEmpty()) m_pdfPicked << pdfPick(i, w);
    }
    viewport()->update();
}

QString PageView::pdfSelection() const {
    QStringList pages;
    for (const PdfPick &p : m_pdfPicked) {
        QString t = p.text;
        t.replace("\r\n", "\n").replace('\r', '\n');
        // a word parted at the end of a line is one word
        static const QRegularExpression parted("[\\x{2}\\x{FFFE}]\\n?");
        t.remove(parted).remove(QChar(0));
        QString out; // Arabic letters as they are typed, not in the shapes they are drawn with
        for (const QChar c : std::as_const(t))
            out += (c.unicode() >= 0xFB50 && c.unicode() <= 0xFDFF) || (c.unicode() >= 0xFE70 && c.unicode() <= 0xFEFC) ? QString(c).normalized(QString::NormalizationForm_KC) : QString(c);
        pages << out.trimmed();
    }
    return pages.join('\n');
}

// ---------------------------------------------------------------- code

code::Part PageView::codeAt(QPointF s, TextBox **box, QTextBlock *block) const {
    for (TextBox *t : std::as_const(m_boxes)) {
        if (!t->sceneBoundingRect().contains(s)) continue;
        *box = t;
        return code::partAt(t->document(), t->mapFromScene(s), block);
    }
    return code::Part::None;
}

bool PageView::codeClick(QPointF s) {
    TextBox *t = nullptr;
    QTextBlock line;
    const code::Part part = codeAt(s, &t, &line);
    if (part == code::Part::Copy) {
        toClipboard(code::textOf(line));
        code::setCopied(t->document(), line);
        t->update();
        QTimer::singleShot(1500, t, [t] { code::setCopied(t->document(), {}); t->update(); });
        return true;
    }
    if (part != code::Part::Language || m_readOnly) return false;
    // once the click is over
    QTimer::singleShot(0, t, [this, at = QPointer<TextBox>(t), c = QTextCursor(line)] {
        if (!at || !at->view || c.isNull()) return;
        QMenu m(this);
        const QString now = c.blockFormat().stringProperty(rich::LangProp);
        auto item = [&](const QString &text, const QString &id) {
            QAction *a = m.addAction(text, this, [this, at, c, id] {
                if (!at) return;
                at->setFocus();
                at->setTextCursor(c);
                formatText("language", id);
            });
            a->setCheckable(true);
            a->setChecked(now == id);
        };
        item("Recognise by itself", {});
        m.addSeparator();
        for (const QString &id : code::languages()) item(code::label(id), id);
        m.exec(QCursor::pos());
    });
    return true;
}

void PageView::nudge(QPointF by) {
    if (m_readOnly) return;
    // a locked picture stays where it is, and then there is nothing to do
    const bool anything = !m_selStrokes.isEmpty() || !m_selBlocks.isEmpty() || !m_selBlock.isEmpty()
        || std::any_of(m_data.images.cbegin(), m_data.images.cend(), [&](const QJsonObject &o) {
               const QString id = o.value("id").toString();
               return (id == m_selImage || m_selImages.contains(id)) && !o.value("lock").toInt();
           });
    if (!anything) return;
    pushUndo();
    for (int i : std::as_const(m_selStrokes)) m_data.strokes[i].translate(by.x(), by.y());
    auto shift = [by](QJsonObject &o) {
        o.insert("x", o.value("x").toDouble() + by.x());
        o.insert("y", o.value("y").toDouble() + by.y());
    };
    for (QJsonObject &o : m_data.blocks) {
        const QString id = o.value("id").toString();
        if (id != m_selBlock && !m_selBlocks.contains(id)) continue;
        shift(o);
        if (TextBox *t = m_boxes.value(id)) t->setPos(o.value("x").toDouble(), o.value("y").toDouble());
    }
    for (QJsonObject &o : m_data.images) {
        const QString id = o.value("id").toString();
        if ((id == m_selImage || m_selImages.contains(id)) && !o.value("lock").toInt()) shift(o);
    }
    placeImages();
    inkChanged();
    markDirty();
    updateBars();
    viewport()->update();
}

void PageView::deleteSelection(bool quiet) {
    if (m_readOnly) return;
    QSet<QString> blocks = m_selBlocks, images = m_selImages;
    if (!m_selBlock.isEmpty()) blocks.insert(m_selBlock);
    const int si = imageIndex(m_selImage);
    if (si >= 0 && !m_data.images[si].value("lock").toInt()) images.insert(m_selImage);
    if (m_selStrokes.isEmpty() && blocks.isEmpty() && images.isEmpty()) return;
    pushUndo();
    QList<int> strokes(m_selStrokes.begin(), m_selStrokes.end());
    std::sort(strokes.begin(), strokes.end(), std::greater<int>());
    for (int i : strokes) m_data.strokes.removeAt(i);
    m_data.blocks.removeIf([&](const QJsonObject &o) { return blocks.contains(o.value("id").toString()); });
    m_data.images.removeIf([&](const QJsonObject &o) { return images.contains(o.value("id").toString()) || blocks.contains(o.value("in").toString()); });
    m_selStrokes.clear();
    markDirty();
    rebuild();
    if (!quiet) emit toast("Deleted — Undo brings it back");
}

// The selection (or the whole page's ink) kept as one of the owner's templates, in the "tpl-lib" page.
void PageView::newTemplateFromPage() {
    QList<Stroke> strokes;
    for (int i : std::as_const(m_selStrokes)) strokes << m_data.strokes[i];
    if (strokes.isEmpty()) {
        emit toast("Select the writing with the lasso first, then press Template");
        return;
    }
    QRectF box;
    for (const Stroke &s : std::as_const(strokes)) box |= s.box;
    bool ok = false;
    const QString name = QInputDialog::getText(this, "New template", "Name", QLineEdit::Normal, "My template", &ok);
    if (!ok) return;
    const int w = int(std::ceil(box.width())), h = int(std::ceil(box.height()));
    QString svg = QString("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1\" height=\"%2\" viewBox=\"0 0 %1 %2\">").arg(w).arg(h);
    for (const Stroke &s : std::as_const(strokes)) {
        QString d;
        for (int i = 0; i < s.count(); ++i)
            d += QString("%1%2,%3").arg(i ? "L" : "M").arg(s.pt(i).x() - box.left(), 0, 'f', 1).arg(s.pt(i).y() - box.top(), 0, 'f', 1);
        if (s.count() == 1) d += "h0.1";
        svg += QString("<path d=\"%1\" fill=\"none\" stroke=\"%2\" stroke-width=\"%3\" stroke-linecap=\"round\" stroke-linejoin=\"round\"%4/>")
                   .arg(d, s.color == "auto" ? QString("#e9e9ec") : s.color)
                   .arg(s.w)
                   .arg(s.hl ? " stroke-opacity=\"0.38\"" : "");
    }
    svg += "</svg>";
    QJsonObject lib = m_lib->doc("tpl-lib");
    if (lib.isEmpty()) lib = {{"id", "tpl-lib"}, {"images", QJsonArray()}};
    QJsonArray images = lib.value("images").toArray();
    images << QJsonObject{{"id", newId()}, {"name", name.left(80)}, {"tpl", 1}, {"w", w}, {"h", h}, {"x", 0}, {"y", 0},
                          {"src", "data:image/svg+xml;base64," + QString::fromLatin1(svg.toUtf8().toBase64())}};
    lib.insert("images", images);
    const bool saved = m_lib->saveLocal(Kind::Doc, lib);
    emit toast(saved ? "Saved to My templates" : "Could not save the template");
}

// ---------------------------------------------------------------- keys, wheel, drop

void PageView::wheelEvent(QWheelEvent *e) {
    if (e->modifiers() & Qt::ControlModifier) {
        setZoom(zoom() * std::pow(1.0015, e->angleDelta().y()), e->position().toPoint());
        e->accept();
        return;
    }
    if (m_tools->ruler && rulerTransform().inverted().map(toScene(e->position())).y() < kRulerH / 2
        && QRectF(-kRulerLen / 2, -kRulerH / 2, kRulerLen, kRulerH).contains(rulerTransform().inverted().map(toScene(e->position())))) {
        m_rulerAngle += e->angleDelta().y() / 120.0 * 2;
        viewport()->update();
        e->accept();
        return;
    }
    if (e->modifiers() & Qt::ShiftModifier) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - e->angleDelta().y());
        e->accept();
        return;
    }
    QGraphicsView::wheelEvent(e);
}

/// The Latin letter of the key pressed with Ctrl, whatever language the keyboard is in.
static int latinKey(const QKeyEvent *e) {
    if (!(e->modifiers() & Qt::ControlModifier) || e->key() < 0x80 || e->key() >= Qt::Key_Escape) return e->key();
    const quint32 vk = e->nativeVirtualKey();
#ifdef Q_OS_WIN
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return int(vk);
    if (vk == 0xBE) return Qt::Key_Period;
    if (vk == 0xBC) return Qt::Key_Comma;
    if (vk == 0xBF) return Qt::Key_Slash;
#else
    Q_UNUSED(vk);
    static const char *rows[]{"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
    static const quint32 from[]{24, 38, 52};
    for (int i = 0; i < 3; ++i)
        if (const quint32 k = e->nativeScanCode(); k >= from[i] && k < from[i] + strlen(rows[i])) return rows[i][k - from[i]];
#endif
    return e->key();
}

static bool rightSide(const QKeyEvent *e) {
    const quint32 code = e->nativeScanCode();
    if (e->key() == Qt::Key_Control) return code == 0x11D || code == 105 || e->nativeVirtualKey() == 0xA3;
    return code == 0x36 || code == 0x136 || code == 62 || e->nativeVirtualKey() == 0xA1;
}

/// Write from this side: the lines at the cursor, or what will be typed at the caret.
void PageView::writeFrom(const QString &dir) {
    if (m_readOnly) return;
    if (inText()) { formatText("dir", dir); return; }
    if (m_title && m_scene.focusItem() == m_title) {
        QTextBlockFormat f;
        f.setLayoutDirection(dir == "rtl" ? Qt::RightToLeft : Qt::LeftToRight);
        const bool was = std::exchange(m_loading, true); // only how it is shown
        m_title->textCursor().mergeBlockFormat(f);
        m_loading = was;
        return;
    }
    if (m_caret) {
        m_nextDir = dir;
        emit toast(dir == "rtl" ? "Writing from the right" : "Writing from the left");
        viewport()->update();
    }
}

void PageView::keyPressEvent(QKeyEvent *e) {
    // with an Arabic keyboard a shortcut arrives as the Arabic letter on that key: it is the key that counts
    if (const int latin = latinKey(e); latin != e->key()) {
        QKeyEvent same(e->type(), latin, e->modifiers(), e->nativeScanCode(), e->nativeVirtualKey(), e->nativeModifiers(), e->text(), e->isAutoRepeat(), quint16(e->count()));
        keyPressEvent(&same);
        e->setAccepted(same.isAccepted());
        return;
    }
    // Ctrl + Shift at the right of the keyboard: right to left; at the left: left to right.
    // Where an Arabic keyboard is installed Windows' own signal for it comes as a key of its own.
    if (e->key() == Qt::Key_Direction_R || e->key() == Qt::Key_Direction_L) {
        m_dirChord = false;
        writeFrom(e->key() == Qt::Key_Direction_R ? "rtl" : "ltr");
        return;
    }
    if (e->key() == Qt::Key_Control || e->key() == Qt::Key_Shift) {
        if (!e->isAutoRepeat()) {
            const bool shift = e->key() == Qt::Key_Shift;
            const bool both = e->modifiers() & (shift ? Qt::ControlModifier : Qt::ShiftModifier);
            (shift ? m_shiftRight : m_ctrlRight) = rightSide(e);
            if (!both) (shift ? m_ctrlRight : m_shiftRight) = false; // the first of the two
            m_dirChord = both && !(e->modifiers() & Qt::AltModifier);
            m_ctrlSide = m_shiftRight || m_ctrlRight ? "rtl" : "ltr"; // either one from the right side will do
        }
    } else {
        m_dirChord = false;
    }
    auto *focus = m_scene.focusItem();
    if (e->key() == Qt::Key_Escape && focus && focus == m_title) { m_scene.clearFocus(); return; }
    if (focus) { QGraphicsView::keyPressEvent(e); return; }
    if (startTyping(e)) return;
    if (e->key() == Qt::Key_Escape && m_caret) { m_caret.reset(); viewport()->update(); return; }
    if (e->key() >= Qt::Key_Left && e->key() <= Qt::Key_Down
        && (!m_selStrokes.isEmpty() || !m_selBlocks.isEmpty() || !m_selImages.isEmpty() || !m_selImage.isEmpty() || !m_selBlock.isEmpty())) {
        const double d = e->modifiers() & Qt::ShiftModifier ? 10 : 1;
        nudge({e->key() == Qt::Key_Left ? -d : e->key() == Qt::Key_Right ? d : 0,
               e->key() == Qt::Key_Up ? -d : e->key() == Qt::Key_Down ? d : 0});
        return;
    }
    const bool shiftZ = e->key() == Qt::Key_Z && e->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier);
    if (shiftZ || e->matches(QKeySequence::Redo) || (e->key() == Qt::Key_Y && e->modifiers() == Qt::ControlModifier)) redo();
    else if (e->matches(QKeySequence::Undo)) undo();
    else if (e->matches(QKeySequence::Copy)) copySelection();
    else if (e->matches(QKeySequence::Cut)) cutSelection();
    else if (e->key() == Qt::Key_V && e->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)) paste(true);
    else if (e->matches(QKeySequence::Paste)) paste();
    else if (e->key() == Qt::Key_D && e->modifiers() == Qt::ControlModifier) duplicateSelection();
    else if (e->matches(QKeySequence::SelectAll)) selectInside(QPolygonF(QRectF(QPointF(0, 0), m_board)), true);
    else if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) deleteSelection();
    else if (e->key() == Qt::Key_Escape) {
        if (m_wheelOpen) m_wheelOpen = false;
        else if (m_pages && m_pages->isVisible()) m_pages->hide();
        else if (!m_selStrokes.isEmpty() || !m_selBlocks.isEmpty() || !m_selImages.isEmpty() || !m_selImage.isEmpty() || !m_selBlock.isEmpty() || !m_pdfPicked.isEmpty())
            clearSelection();
        else { m_tools->tool = Tool::Type; emit toolPicked(); }
        viewport()->update();
    } else {
        QGraphicsView::keyPressEvent(e);
    }
}

void PageView::keyReleaseEvent(QKeyEvent *e) {
    if (m_dirChord && !e->isAutoRepeat() && (e->key() == Qt::Key_Control || e->key() == Qt::Key_Shift)) {
        m_dirChord = false;
        writeFrom(m_ctrlSide);
    }
    QGraphicsView::keyReleaseEvent(e);
}

void PageView::contextMenuEvent(QContextMenuEvent *e) {
    if (m_id.isEmpty() || m_readOnly || m_tools->tool != Tool::Type) { e->accept(); return; }
    const QPointF at = toScene(e->pos());
    TextBox *under = nullptr;
    for (TextBox *t : std::as_const(m_boxes)) if (t->sceneBoundingRect().contains(at)) under = t;
    if (const InText p = under ? pictureAt(under, at) : InText()) {
        clearSelection();
        pickPicture(p);
        updateBars();
    } else if (under && !under->hasFocus() && !m_selBlocks.contains(under->id())) { // the menu is about the box it was opened in
        clearSelection();
        under->setFocus();
        const int pos = under->document()->documentLayout()->hitTest(under->mapFromScene(at), Qt::FuzzyHit);
        QTextCursor c = under->textCursor();
        if (pos >= 0) { c.setPosition(pos); under->setTextCursor(c); }
    } else if (!under && !(m_title && m_title->sceneBoundingRect().contains(at))) {
        m_scene.clearFocus();
        if (!selectionRect().contains(at)) { // the picture under the pointer, locked or not
            QString id;
            for (const QJsonObject &o : std::as_const(m_data.images))
                if (!standsInText(o) && imageRect(o).contains(at)) id = o.value("id").toString();
            const auto words = m_pdfPicked;
            if (id != m_selImage || id.isEmpty()) clearSelection();
            if (id.isEmpty()) m_pdfPicked = words;
            m_selImage = id;
            updateBars();
            viewport()->update();
        }
    }
    QMenu m(this);
    const bool inText = m_scene.focusItem() && m_lastBox && m_lastBox->hasFocus();
    const int picture = imageIndex(m_selImage);
    if (inText) {
        m.addAction("Cut", this, [this] { copyText(true); updateBars(); });
        m.addAction("Copy", this, [this] { copyText(false); });
    } else if (!m_pdfPicked.isEmpty()) {
        m.addAction("Copy", this, [this] { copySelection(); });
    } else if (picture >= 0 || !selectionRect().isNull()) {
        if (picture < 0 || !m_data.images[picture].value("lock").toInt()) m.addAction("Cut", this, [this] { cutSelection(); });
        m.addAction("Copy", this, [this] { copySelection(); });
        m.addAction("Duplicate", this, [this] { duplicateSelection(); });
        if (picture < 0 || !m_data.images[picture].value("lock").toInt()) m.addAction("Delete", this, [this] { deleteSelection(); });
        else m.addAction("Unlock", this, [this] { m_lockBtn->click(); });
        m.addSeparator();
    }
    m.addAction("Paste", this, [this, at, inText] { if (!inText) m_pasteAt = at; paste(); });
    m.addAction("Paste text only", this, [this, at, inText] { if (!inText) m_pasteAt = at; paste(true); });
    if (pickedPicture()) m.addAction("Out of the text", this, [this] { pictureOutOfText(); });
    m.addSeparator();
    if (inText) {
        m.addAction("Copy link to this line", this, [this] { copyLineLink(); });
        if (textCursorNow().currentTable()) {
            QMenu *tb = m.addMenu("Table");
            auto item = [&](const char *text, const char *what) { tb->addAction(text, this, [this, what] { formatText(what); }); };
            item("Insert row above", "row-above");
            item("Insert row below", "row+");
            item("Insert column on the left", "col-left");
            item("Insert column on the right", "col+");
            tb->addSeparator();
            item("Merge cells", "merge");
            item("Split cell", "split");
            tb->addSeparator();
            item("Delete row", "row-");
            item("Delete column", "col-");
            item("Delete table", "table-");
        }
        if (onFormula()) {
            m.addAction("Edit equation…", this, [this] { editFormula(); });
        }
    }
    m.addAction("Copy page link", this, [this] { copyPageLink(); });
    m.addAction("Paste link", this, [this] { pasteLink(); });
    if (!m_data.pdfs.isEmpty() && !m_pdfPage) m.addAction("Remove the PDF from this page", this, [this] { removePdfs(); });
    m.exec(e->globalPos());
}

void PageView::dragEnterEvent(QDragEnterEvent *e) {
    if (e->mimeData()->hasUrls() || e->mimeData()->hasImage()) e->acceptProposedAction();
    else QGraphicsView::dragEnterEvent(e);
}

void PageView::dragMoveEvent(QDragMoveEvent *e) {
    if (e->mimeData()->hasUrls() || e->mimeData()->hasImage()) e->acceptProposedAction();
    else QGraphicsView::dragMoveEvent(e);
}

void PageView::dropEvent(QDropEvent *e) {
    emit activated(this); // what is dropped is added to this side
    if (e->mimeData()->hasUrls()) {
        for (const QUrl &u : e->mimeData()->urls()) {
            const QString path = u.toLocalFile();
            if (path.endsWith(".pdf", Qt::CaseInsensitive) || path.endsWith(".one", Qt::CaseInsensitive)) {
                // the window owns the library of files
                emit linkActivated("file:" + path, {});
            } else {
                const QImage img(path);
                if (!img.isNull()) insertImage(img, toScene(e->position()));
            }
        }
        e->acceptProposedAction();
    } else if (e->mimeData()->hasImage()) {
        insertImage(qvariant_cast<QImage>(e->mimeData()->imageData()), toScene(e->position()));
        e->acceptProposedAction();
    } else {
        QGraphicsView::dropEvent(e);
    }
}

// ---------------------------------------------------------------- overlay: selection, live ink, ruler, wheel

void PageView::drawForeground(QPainter *g, const QRectF &) {
    if (m_id.isEmpty()) return;
    const double z = zoom();
    const QColor acc = Theme::get().accent();
    g->save();
    g->setRenderHint(QPainter::Antialiasing);

    if (m_hasLive) {
        g->save();
        if (m_live.hl) g->setOpacity(0.38);
        paintStroke(*g, m_live, inkColor());
        g->restore();
    }
    for (const QPolygonF &line : std::as_const(m_shape)) {
        g->setPen(QPen(acc, heldPen(*m_tools).width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        g->setBrush(Qt::NoBrush);
        g->drawPolyline(line);
    }
    // selected ink is drawn here while it is selected
    for (int i : std::as_const(m_selStrokes)) {
        if (i >= m_data.strokes.size()) continue;
        g->save();
        g->translate(m_selOffset);
        if (m_data.strokes[i].hl) g->setOpacity(0.38);
        paintStroke(*g, m_data.strokes[i], inkColor());
        g->restore();
    }
    QPen dash(acc, 1.4, Qt::DashLine);
    dash.setCosmetic(true);
    QPen solid(acc, 1.6);
    solid.setCosmetic(true);
    g->setBrush(Qt::NoBrush);
    if (m_act == Act::Lasso && m_path.size() > 1) { g->setPen(dash); g->drawPolyline(m_path); }
    if (m_act == Act::Marquee) { g->setPen(dash); QColor f = acc; f.setAlpha(28); g->setBrush(f); g->drawRect(m_marquee); g->setBrush(Qt::NoBrush); }
    if (!m_selStrokes.isEmpty() || !m_selBlocks.isEmpty() || !m_selImages.isEmpty()) {
        g->setPen(dash);
        g->drawRect(selectionRect().adjusted(-4, -4, 4, 4));
    }
    if (m_caret) {
        const double lh = textStyle().lineHeight;
        g->setPen(QPen(acc, 2 / z, Qt::SolidLine, Qt::RoundCap));
        g->drawLine(QLineF(m_caret->x() + 2, m_caret->y() + lh * 0.14, m_caret->x() + 2, m_caret->y() + lh * 0.86));
    }
    if (!m_hover.isNull() && m_act == Act::None) {
        QColor soft = acc;
        soft.setAlpha(150);
        QPen p(soft, 1.2, Qt::DashLine);
        p.setCosmetic(true);
        g->setPen(p);
        g->drawRoundedRect(m_hover.adjusted(-5, -4, 5, 4), 5, 5);
    }
    if (!m_pdfPicked.isEmpty()) {
        QColor f = acc;
        f.setAlpha(85);
        g->setPen(Qt::NoPen);
        g->setBrush(f);
        for (const PdfPick &p : std::as_const(m_pdfPicked)) for (const QRectF &l : p.lines) g->drawRect(l);
        g->setBrush(Qt::NoBrush);
    }
    if (m_small) { // the part of the page the small window shows
        QPen p(acc, 2);
        p.setCosmetic(true);
        p.setDashPattern({3.5, 2.5}); // in widths of the line: 7 and 5
        g->setPen(p);
        g->drawRoundedRect(m_small->area(), 6 / z, 6 / z);
    }
    // text boxes: the grip above and the width handle
    for (auto it = m_boxes.constBegin(); it != m_boxes.constEnd(); ++it) {
        TextBox *t = it.value();
        const bool focus = t->hasFocus(), picked = m_selBlock == it.key();
        if (!focus && !picked) continue;
        const QRectF r = t->sceneBoundingRect();
        g->setPen(solid);
        g->drawRoundedRect(r.adjusted(-4, -2, 4, 2), 4, 4);
        g->setPen(Qt::NoPen);
        g->setBrush(acc);
        // a small handle above, so the line over the box stays readable
        g->drawRoundedRect(QRectF(r.center().x() - 24, r.top() - 10, 48, 6), 3, 3);
        g->drawRoundedRect(QRectF(r.right() + 5, r.center().y() - 11, 4, 22), 2, 2);
        g->setBrush(Qt::NoBrush);
    }
    if (const InText p = pickedPicture()) {
        g->setPen(solid);
        g->drawRect(p.rect);
        if (m_act == Act::MovePicture) {
            if (m_drop.box) {
                g->setPen(QPen(acc, 3 / z, Qt::SolidLine, Qt::RoundCap));
                g->drawLine(m_drop.mark);
            } else {
                g->setPen(dash);
                g->drawRect(p.rect.translated(m_last - m_start));
            }
        } else {
            g->setBrush(Qt::white);
            for (const QPointF &c : {p.rect.topLeft(), p.rect.topRight(), p.rect.bottomRight(), p.rect.bottomLeft()}) g->drawEllipse(c, 7 / z, 7 / z);
            g->setBrush(Qt::NoBrush);
        }
    }
    const int si = imageIndex(m_selImage);
    if (si >= 0) {
        const QJsonObject &o = m_data.images[si];
        const QRectF r(o.value("x").toDouble(), o.value("y").toDouble(), o.value("w").toDouble(), o.value("h").toDouble());
        g->save();
        g->translate(r.center());
        g->rotate(o.value("r").toDouble());
        const QRectF l(-r.width() / 2, -r.height() / 2, r.width(), r.height());
        g->setPen(solid);
        g->drawRect(l);
        if (!o.value("lock").toInt()) {
            g->drawLine(QLineF(0, l.top(), 0, l.top() - 26 / z));
            g->setBrush(Qt::white);
            for (const QPointF &p : {l.topLeft(), l.topRight(), l.bottomRight(), l.bottomLeft(), QPointF(0, l.top() - 26 / z)})
                g->drawEllipse(p, 8 / z, 8 / z);
        }
        g->restore();
    }
    if (!m_flash.isNull()) {
        QColor f = acc;
        f.setAlpha(70);
        g->setPen(Qt::NoPen);
        g->setBrush(f);
        g->drawRoundedRect(m_flash, 6, 6);
    }
    if (m_act == Act::Erase) {
        const double r = (m_tools->eraser == "part" ? 10 : 6) / z;
        g->setPen(solid);
        g->setBrush(Qt::NoBrush);
        g->drawEllipse(m_last, r, r);
    }
    if (m_tools->ruler) paintRuler(*g);
    if (m_wheelOpen) paintWheel(*g);
    g->restore();
}

void PageView::repaintScene(const QRectF &r) { viewport()->update(mapFromScene(r).boundingRect().adjusted(-3, -3, 3, 3)); }

QTransform PageView::rulerTransform() const {
    QTransform t;
    t.translate(m_rulerPos.x(), m_rulerPos.y());
    t.rotate(m_rulerAngle);
    return t;
}

void PageView::paintRuler(QPainter &g) {
    // never lost off screen
    const QRectF seen = mapToScene(viewport()->rect()).boundingRect();
    if (!m_rulerPlaced || !seen.adjusted(-200, -200, 200, 200).contains(m_rulerPos)) {
        m_rulerPos = seen.center();
        m_rulerPlaced = true;
    }
    g.save();
    g.setTransform(rulerTransform(), true);
    const QRectF r(-kRulerLen / 2, -kRulerH / 2, kRulerLen, kRulerH);
    QColor fill = Theme::get().c(Theme::get().p().selb);
    fill.setAlpha(225);
    const QColor ink = Theme::get().c(Theme::get().p().ink);
    g.setPen(QPen(ink, 1));
    g.setBrush(fill);
    g.drawRoundedRect(r, 6, 6);
    for (int x = 0; x <= int(kRulerLen) - 20; x += 10) {
        const double px = r.left() + 10 + x;
        const double len = x % 50 == 0 ? 11 : 6;
        g.drawLine(QLineF(px, r.top(), px, r.top() + len));
        g.drawLine(QLineF(px, r.bottom(), px, r.bottom() - len));
    }
    const QStringList labels{"−15", "+15", "0°", ""}; // the last one closes: a cross is drawn
    QFont f = qApp->font();
    f.setPixelSize(12);
    g.setFont(f);
    for (int i = 0; i < 4; ++i) {
        const QRectF b(-78 + i * 52 - 17, -13, 34, 26);
        g.setBrush(Theme::get().c(Theme::get().p().pane2));
        g.drawRoundedRect(b, 8, 8);
        if (i < 3) {
            g.drawText(b, Qt::AlignCenter, labels[i]);
        } else {
            const QPointF c = b.center();
            g.drawLine(c + QPointF(-4, -4), c + QPointF(4, 4));
            g.drawLine(c + QPointF(-4, 4), c + QPointF(4, -4));
        }
    }
    g.setBrush(Theme::get().accent());
    g.drawEllipse(QPointF(kRulerLen / 2, 0), 11, 11);
    g.drawText(QRectF(-kRulerLen / 2 + 14, -10, 80, 20), Qt::AlignVCenter,
               QString("%1°").arg(int(std::round(std::fmod(std::fmod(m_rulerAngle, 180) + 180, 180)))));
    g.restore();
}

static constexpr double kWheelR = 74;

void PageView::openWheel(QPointF vp) {
    m_wheelOpen = true;
    const double m = kWheelR + 26;
    m_wheelPos = {std::clamp(vp.x(), m, std::max(m, viewport()->width() - m)),
                  std::clamp(vp.y(), m, std::max(m, viewport()->height() - m))};
    m_wheelHover = -1;
    viewport()->update();
}

static int wheelCount() { return std::min(6, int(Theme::get().pens().size())) + 2; }

static QPointF wheelSpot(const QPointF &centre, int i, int n) {
    const double a = -M_PI / 2 + i * 2 * M_PI / n;
    return centre + QPointF(std::cos(a), std::sin(a)) * kWheelR;
}

int PageView::wheelAt(QPointF vp) const {
    const int n = wheelCount();
    for (int i = 0; i < n; ++i)
        if (QLineF(vp, wheelSpot(m_wheelPos, i, n)).length() <= 24) return i;
    return -1;
}

void PageView::pickWheel(int i) {
    const int pens = wheelCount() - 2;
    if (i < pens) {
        if (m_tools->tool != Tool::Shape) m_tools->tool = Tool::Pen;
        m_tools->pen = i;
    } else {
        m_tools->tool = i == pens ? Tool::Eraser : Tool::Lasso;
    }
    m_wheelOpen = false;
    viewport()->update();
    emit toolPicked();
}

void PageView::paintWheel(QPainter &g) {
    g.save();
    g.resetTransform();
    const Theme &th = Theme::get();
    g.setPen(QPen(th.c(th.p().line), 1));
    QColor bg = th.c(th.p().pane2);
    bg.setAlpha(240);
    g.setBrush(bg);
    g.drawEllipse(m_wheelPos, kWheelR + 26, kWheelR + 26);
    const auto pens = th.pens();
    const int n = wheelCount();
    for (int i = 0; i < n; ++i) {
        const QPointF p = wheelSpot(m_wheelPos, i, n);
        g.setPen(Qt::NoPen);
        g.setBrush(i == m_wheelHover ? th.accent() : th.c(th.p().selb));
        g.drawEllipse(p, 22, 22);
        if (i < n - 2) {
            const QColor c = pens[i].color == "auto" ? th.c(th.p().ink) : QColor(pens[i].color);
            const double r = std::clamp(pens[i].width / (pens[i].highlighter ? 3.0 : 1.0), 4.0, 14.0);
            g.setBrush(c);
            if (pens[i].highlighter) g.drawRoundedRect(QRectF(p.x() - 13, p.y() - 6, 26, 12), 4, 4);
            else g.drawEllipse(p, r, r);
        } else {
            const QIcon icon = th.icon(i == n - 2 ? "eraser" : "lasso");
            icon.paint(&g, QRect(int(p.x()) - 12, int(p.y()) - 12, 24, 24));
        }
    }
    g.restore();
}

} // namespace sn
