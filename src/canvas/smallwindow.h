// The small window: it floats over the page and shows another part of it, to read while writing elsewhere.
// A dashed frame on the page marks the part shown; its handle moves it. Nothing here changes the page.
#pragma once
#include <QContextMenuEvent>
#include <QImage>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class QToolButton;

namespace sn {

class PageView;

class SmallWindow : public QWidget {
    Q_OBJECT
public:
    explicit SmallWindow(PageView *view);
    ~SmallWindow() override;

    /// The part of the page that is shown, and how large it is shown.
    QRectF area() const;
    double zoom() const { return m_zoom; }
    void setCentre(QPointF scene);
    void setZoom(double zoom, QPointF keepAt); // what is at this point of the window stays there
    void showThisPlace();

    /// The window without its shadow, in the viewport.
    QRect box() const;
    void setBox(const QRect &r);
    QRect content() const;     // where the page is shown, in this widget
    QWidget *handle() const { return m_handle; }

    void pageOpened();
    void followPage();         // the page was scrolled or zoomed
    void settle();             // inside the page, wherever it was put
    /// Something on the page changed. `now`: at once, otherwise a moment later.
    void refresh(bool now = false);
    /// The line being drawn goes along, without painting the rest again.
    void liveInk() { update(content()); }
    void restyle();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override { mousePressEvent(e); }
    void contextMenuEvent(QContextMenuEvent *e) override { e->accept(); }
    void wheelEvent(QWheelEvent *e) override;
    void tabletEvent(QTabletEvent *e) override;
    bool event(QEvent *e) override;

private:
    enum class Grab { None, Pan, Move, Size, Button };
    Grab grabAt(QPointF p) const;
    bool down(QPointF p);
    void drag(QPointF p);
    void up(QPointF p);
    void bound();              // the middle stays on the page
    void moved();              // another part is shown
    void render();
    void keepPlace();

    PageView *m_view;
    QPointer<QWidget> m_handle;
    QToolButton *m_here, *m_close;
    QPointF m_centre;
    double m_zoom = 1;
    QRect m_wanted;            // where it was put; null: at the top right
    QImage m_image;
    QRectF m_imageArea, m_marked; // the part of the page in the image; the frame as it was last drawn
    QTimer m_later, m_soon;

    Grab m_grab = Grab::None;
    QPointF m_last;
    QRect m_boxBefore;
    double m_pinch = 0;
};

} // namespace sn
