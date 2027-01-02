#include "smallwindow.h"
#include "pageview.h"
#include "ui/theme.h"
#include <QGuiApplication>
#include <QHash>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTabletEvent>
#include <QToolButton>
#include <QTouchEvent>
#include <cmath>

namespace sn {

static constexpr int kShadow = 12, kHeader = 40, kLeast = 150, kFirst = 300, kInside = 8, kHandle = 36;

/// What each page showed last, until the app is closed.
struct Shown { QPointF centre; double zoom; };
static QHash<QString, Shown> &shown() {
    static QHash<QString, Shown> all;
    return all;
}

namespace {
/// The round handle at the corner of the frame on the page.
class Handle : public QWidget {
public:
    Handle(QWidget *parent, std::function<void(QPointF)> by, std::function<void()> done) : QWidget(parent), m_by(std::move(by)), m_done(std::move(done)) {
        setFixedSize(kHandle, kHandle);
        setCursor(Qt::SizeAllCursor);
        setToolTip("Drag to choose what the small window shows");
        setAttribute(Qt::WA_AcceptTouchEvents);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        g.setPen(QPen(Qt::white, 2));
        g.setBrush(Theme::get().accent());
        g.drawEllipse(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
        Theme::get().icon("target", Qt::white).paint(&g, rect().adjusted(8, 8, -8, -8));
    }
    void down(QPointF global) { m_held = true; m_last = global; }
    void drag(QPointF global) { if (m_held) m_by(global - std::exchange(m_last, global)); }
    void up() { if (std::exchange(m_held, false)) m_done(); }
    void mousePressEvent(QMouseEvent *e) override { if (e->button() == Qt::LeftButton) down(e->globalPosition()); }
    void mouseMoveEvent(QMouseEvent *e) override { drag(e->globalPosition()); }
    void mouseReleaseEvent(QMouseEvent *) override { up(); }
    void tabletEvent(QTabletEvent *e) override {
        e->accept();
        if (e->type() == QEvent::TabletPress) down(e->globalPosition());
        else if (e->type() == QEvent::TabletMove) drag(e->globalPosition());
        else up();
    }
    bool event(QEvent *e) override {
        if (e->type() != QEvent::TouchBegin && e->type() != QEvent::TouchUpdate && e->type() != QEvent::TouchEnd && e->type() != QEvent::TouchCancel) return QWidget::event(e);
        const auto points = static_cast<QTouchEvent *>(e)->points();
        e->accept();
        if (e->type() == QEvent::TouchBegin) down(points.first().globalPosition());
        else if (e->type() == QEvent::TouchUpdate) drag(points.first().globalPosition());
        else up();
        return true;
    }

private:
    std::function<void(QPointF)> m_by;
    std::function<void()> m_done;
    bool m_held = false;
    QPointF m_last;
};
}

SmallWindow::SmallWindow(PageView *view) : QWidget(view->viewport()), m_view(view) {
    setObjectName("smallWindow");
    setFocusPolicy(Qt::NoFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_TabletTracking, false);
    const auto button = [this](const QString &tip, std::function<void()> fn) {
        auto *b = new QToolButton(this);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        b->setIconSize(QSize(18, 18));
        b->setFixedSize(32, 32);
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QToolButton::clicked, this, fn);
        return b;
    };
    m_here = button("Show this place: what is in the middle of the screen now", [this] { showThisPlace(); });
    m_close = button("Close the small window", [this] { m_view->setSmallWindow(false); });
    m_handle = new Handle(view->viewport(), [this](QPointF by) { m_centre += by / m_view->zoom(); bound(); moved(); },
                          [this] { keepPlace(); render(); });
    m_later.setSingleShot(true);
    m_later.setInterval(200);
    connect(&m_later, &QTimer::timeout, this, [this] { render(); });
    m_soon.setSingleShot(true);
    m_soon.setInterval(30);
    connect(&m_soon, &QTimer::timeout, this, [this] { render(); });
    restyle();
    const QVariant kept = Theme::get().prefs().value("small/box");
    if (const QRect r = kept.toRect(); r.width() >= kLeast && r.height() >= kLeast) m_wanted = r;
    settle();
    show();
}

SmallWindow::~SmallWindow() { delete m_handle; }

void SmallWindow::restyle() {
    m_here->setIcon(Theme::get().icon("target"));
    m_close->setIcon(Theme::get().icon("close"));
    if (m_handle) m_handle->update();
    update();
}

// ---------------------------------------------------------------- where it is

QRect SmallWindow::box() const { return geometry().marginsRemoved(QMargins(kShadow, kShadow, kShadow, kShadow)); }

QRect SmallWindow::content() const { return rect().adjusted(kShadow + 2, kShadow + kHeader, -kShadow - 2, -kShadow - 2); }

void SmallWindow::setBox(const QRect &r) {
    m_wanted = r;
    settle();
}

void SmallWindow::settle() {
    const QRect room = m_view->viewport()->rect().adjusted(kInside, kInside, -kInside, -kInside);
    QRect r = m_wanted;
    if (r.isNull()) r = QRect(m_view->viewport()->width() - 16 - kFirst, 16, kFirst, kFirst);
    r.setSize(r.size().expandedTo({kLeast, kLeast}).boundedTo(room.size().expandedTo({kLeast, kLeast})));
    r.moveLeft(std::max(room.left(), std::min(r.left(), room.right() + 1 - r.width())));
    r.moveTop(std::max(room.top(), std::min(r.top(), room.bottom() + 1 - r.height())));
    const QSize was = size();
    setGeometry(r.marginsAdded(QMargins(kShadow, kShadow, kShadow, kShadow)));
    m_here->move(kShadow + 4, kShadow + 4);
    m_close->move(width() - kShadow - 4 - m_close->width(), kShadow + 4);
    if (was != size()) moved();
    else followPage();
    raise();
}

// ---------------------------------------------------------------- what it shows

QRectF SmallWindow::area() const {
    const QSizeF s = QSizeF(content().size()) / m_zoom;
    return {m_centre - QPointF(s.width() / 2, s.height() / 2), s};
}

void SmallWindow::bound() {
    const QSizeF board = m_view->m_board;
    m_centre = {std::clamp(m_centre.x(), 0.0, std::max(0.0, board.width())), std::clamp(m_centre.y(), 0.0, std::max(0.0, board.height()))};
}

void SmallWindow::setCentre(QPointF scene) {
    m_centre = scene;
    bound();
    moved();
    keepPlace();
}

void SmallWindow::setZoom(double zoom, QPointF at) {
    zoom = std::clamp(zoom, 0.25, 4.0);
    const QPointF from = QPointF(content().center()) + QPointF(0.5, 0.5);
    m_centre += (at - from) * (1 / m_zoom - 1 / zoom);
    m_zoom = zoom;
    bound();
    moved();
    keepPlace();
}

void SmallWindow::showThisPlace() { setCentre(m_view->toScene(QPointF(m_view->viewport()->rect().center()))); }

void SmallWindow::keepPlace() {
    if (!m_view->m_id.isEmpty()) shown().insert(m_view->m_id, {m_centre, m_zoom});
}

void SmallWindow::pageOpened() {
    if (m_view->m_id.isEmpty()) return;
    if (const auto it = shown().constFind(m_view->m_id); it != shown().constEnd()) {
        m_centre = it->centre;
        m_zoom = it->zoom;
    } else {
        m_centre = m_view->toScene(QPointF(m_view->viewport()->rect().center()));
        m_zoom = std::clamp(m_view->zoom(), 0.25, 4.0);
    }
    bound();
    keepPlace();
    m_image = {};
    moved();
    render();
}

/// The frame goes along at once; what is in it is shifted, and painted anew a moment later.
void SmallWindow::moved() {
    followPage();
    if (m_grab == Grab::None && m_pinch == 0) render(); // one step, not a drag
    else if (!m_soon.isActive()) m_soon.start();
    update(content());
}

void SmallWindow::followPage() {
    const QPointF corner = m_view->viewportTransform().map(area().topLeft());
    if (m_handle) {
        m_handle->move(int(std::round(corner.x())) - kHandle / 2, int(std::round(corner.y())) - kHandle / 2);
        m_handle->setVisible(!m_view->m_id.isEmpty());
        m_handle->raise();
        raise();
    }
    const QRectF now = area();
    m_view->repaintScene(m_marked);
    m_view->repaintScene(now);
    m_marked = now;
}

void SmallWindow::refresh(bool now) {
    if (now) render();
    else if (!m_later.isActive()) m_later.start();
}

void SmallWindow::render() {
    if (m_view->m_id.isEmpty() || m_view->m_loading) return;
    m_later.stop();
    m_soon.stop();
    const QRectF part = area();
    const double ratio = devicePixelRatioF();
    const QSize pixels = (QSizeF(content().size()) * ratio).toSize();
    if (pixels.isEmpty()) return;
    if (m_image.size() != pixels) m_image = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
    m_image.setDevicePixelRatio(1);
    {
        QPainter g(&m_image);
        m_view->paintArea(g, QRectF(QPointF(0, 0), QSizeF(pixels)), part);
    }
    m_imageArea = part;
    update(content());
}

// ---------------------------------------------------------------- painting

void SmallWindow::paintEvent(QPaintEvent *) {
    const Theme &th = Theme::get();
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(kShadow, kShadow, -kShadow, -kShadow);
    g.setPen(Qt::NoPen);
    for (int i = kShadow; i > 0; i -= 2) { // soft: many faint edges over each other
        g.setBrush(QColor(0, 0, 0, 11));
        g.drawRoundedRect(r.adjusted(-i, -i + 3, i, std::min(i + 3, kShadow)), 12 + i, 12 + i);
    }
    QPainterPath shape;
    shape.addRoundedRect(r, 12, 12);
    g.fillPath(shape, th.c(th.p().pane2));
    g.save();
    g.setClipPath(shape);
    const QRect c = content();
    g.setClipRect(c, Qt::IntersectClip);
    g.fillRect(c, th.c(th.p().desk));
    const QRectF part = area();
    if (!m_image.isNull()) {
        const QPointF at = QPointF(c.topLeft()) + (m_imageArea.topLeft() - part.topLeft()) * m_zoom;
        const QRectF to(at, m_imageArea.size() * m_zoom);
        if (QSizeF(to.size() - QSizeF(c.size())).width() > 0.5 || QSizeF(QSizeF(c.size()) - to.size()).width() > 0.5) g.setRenderHint(QPainter::SmoothPixmapTransform);
        g.drawImage(to, m_image);
    }
    if (m_view->m_hasLive) {
        g.translate(c.topLeft());
        g.scale(m_zoom, m_zoom);
        g.translate(-part.topLeft());
        if (m_view->m_live.hl) g.setOpacity(0.38);
        paintStroke(g, m_view->m_live, m_view->inkColor());
    }
    g.restore();
    g.setPen(QPen(th.c(th.p().line), 1));
    g.drawLine(QPointF(r.left(), c.top() - 0.5), QPointF(r.right(), c.top() - 0.5));
    // the grip in the middle of the bar, and the one in the corner
    g.setPen(QPen(th.c(th.p().mute), 2, Qt::SolidLine, Qt::RoundCap));
    for (int i = -1; i <= 1; ++i) {
        const double y = r.top() + kHeader / 2.0 + i * 5;
        g.drawLine(QPointF(r.center().x() - 11, y), QPointF(r.center().x() + 11, y));
    }
    g.setPen(QPen(th.accent(), 2, Qt::SolidLine, Qt::RoundCap));
    for (int d : {8, 13}) g.drawLine(QPointF(r.right() - 5 - d + 2, r.bottom() - 6), QPointF(r.right() - 6, r.bottom() - 5 - d + 2));
    g.setPen(QPen(th.accent(), 1.5));
    g.setBrush(Qt::NoBrush);
    g.drawRoundedRect(r.adjusted(0.75, 0.75, -0.75, -0.75), 12, 12);
}

// ---------------------------------------------------------------- moving, sizing, panning

SmallWindow::Grab SmallWindow::grabAt(QPointF p) const {
    const QRectF r = QRectF(rect()).adjusted(kShadow, kShadow, -kShadow, -kShadow);
    if (!r.contains(p)) return Grab::None; // the shadow: that is the page under it
    if (p.x() > r.right() - 24 && p.y() > r.bottom() - 24) return Grab::Size;
    return p.y() < content().top() ? Grab::Move : Grab::Pan;
}

bool SmallWindow::down(QPointF p) {
    m_grab = grabAt(p);
    if (m_grab == Grab::Move && qobject_cast<QToolButton *>(childAt(p.toPoint()))) m_grab = Grab::Button; // a pen or a finger on one
    m_last = mapToParent(p.toPoint());
    m_boxBefore = box();
    if (m_grab == Grab::Pan) setCursor(Qt::ClosedHandCursor);
    return m_grab != Grab::None;
}

void SmallWindow::drag(QPointF p) {
    const QPointF at = mapToParent(p.toPoint()), by = at - m_last;
    if (m_grab == Grab::Pan) {
        m_last = at;
        m_centre -= by / m_zoom;
        bound();
        moved();
    } else if (m_grab == Grab::Move) {
        setBox(m_boxBefore.translated(by.toPoint()));
    } else if (m_grab == Grab::Size) {
        const QPointF corner = area().topLeft();
        const QRect room = m_view->viewport()->rect().adjusted(kInside, kInside, -kInside, -kInside);
        const QSize most(room.right() + 1 - m_boxBefore.left(), room.bottom() + 1 - m_boxBefore.top());
        setBox({m_boxBefore.topLeft(), (m_boxBefore.size() + QSize(int(by.x()), int(by.y()))).expandedTo({kLeast, kLeast}).boundedTo(most.expandedTo({kLeast, kLeast}))});
        const QSizeF s = area().size();
        m_centre = corner + QPointF(s.width() / 2, s.height() / 2); // what was shown stays where it is
        bound();
        moved();
    }
}

void SmallWindow::up(QPointF p) {
    const Grab was = std::exchange(m_grab, Grab::None);
    if (was == Grab::Button) {
        if (auto *b = qobject_cast<QToolButton *>(childAt(p.toPoint()))) b->animateClick();
        return;
    }
    if (was == Grab::None) return;
    unsetCursor();
    if (was == Grab::Move || was == Grab::Size) Theme::get().prefs().setValue("small/box", box());
    keepPlace();
    if (was != Grab::Move) render();
}

void SmallWindow::mousePressEvent(QMouseEvent *e) {
    // what Qt makes of a pen or a finger was dealt with already
    if (e->source() != Qt::MouseEventNotSynthesized) return;
    if (e->button() != Qt::LeftButton) { if (grabAt(e->position()) == Grab::None) e->ignore(); return; }
    if (!down(e->position())) e->ignore();
}

void SmallWindow::mouseMoveEvent(QMouseEvent *e) {
    if (e->source() != Qt::MouseEventNotSynthesized) return;
    if (m_grab != Grab::None) { drag(e->position()); return; }
    const Grab g = grabAt(e->position());
    if (g == Grab::None) { unsetCursor(); e->ignore(); return; }
    setCursor(g == Grab::Size ? Qt::SizeFDiagCursor : g == Grab::Move ? Qt::SizeAllCursor : Qt::OpenHandCursor);
}

void SmallWindow::mouseReleaseEvent(QMouseEvent *e) {
    if (e->source() != Qt::MouseEventNotSynthesized) return;
    if (m_grab == Grab::None) { e->ignore(); return; }
    if (e->button() == Qt::LeftButton) up(e->position());
}

void SmallWindow::wheelEvent(QWheelEvent *e) {
    e->accept(); // the page stays where it is
    if (e->modifiers() & Qt::ControlModifier) {
        setZoom(m_zoom * std::pow(1.0015, e->angleDelta().y()), e->position());
        return;
    }
    QPointF by = e->pixelDelta().isNull() ? QPointF(e->angleDelta()) / 2 : QPointF(e->pixelDelta());
    if (e->modifiers() & Qt::ShiftModifier && by.x() == 0) by = {by.y(), 0};
    setCentre(m_centre - by / m_zoom);
}

void SmallWindow::tabletEvent(QTabletEvent *e) {
    e->accept();
    if (e->type() == QEvent::TabletPress) down(e->position());
    else if (e->type() == QEvent::TabletMove) drag(e->position());
    else if (e->type() == QEvent::TabletRelease) up(e->position());
}

bool SmallWindow::event(QEvent *e) {
    if (e->type() != QEvent::TouchBegin && e->type() != QEvent::TouchUpdate && e->type() != QEvent::TouchEnd && e->type() != QEvent::TouchCancel) return QWidget::event(e);
    e->accept();
    QList<QPointF> at;
    for (const QEventPoint &p : static_cast<QTouchEvent *>(e)->points())
        if (p.state() != QEventPoint::Released) at << p.position();
    if (at.size() >= 2) {
        const QPointF mid = (at[0] + at[1]) / 2;
        const double apart = QLineF(at[0], at[1]).length();
        if (m_pinch > 1) {
            setZoom(m_zoom * apart / m_pinch, mid);
            setCentre(m_centre - (mid - m_last) / m_zoom);
        }
        m_grab = Grab::None;
        m_pinch = apart;
        m_last = mid;
    } else if (e->type() == QEvent::TouchBegin && at.size() == 1) {
        down(at[0]);
    } else if (at.size() == 1 && m_pinch == 0) {
        drag(at[0]);
    } else if (at.isEmpty()) {
        up(static_cast<QTouchEvent *>(e)->points().first().position());
        m_pinch = 0;
        keepPlace();
    }
    return true;
}

} // namespace sn
