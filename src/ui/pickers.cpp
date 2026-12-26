#include "pickers.h"
#include "canvas/paint.h"
#include "skin.h"
#include "theme.h"
#include <QColorDialog>
#include <QGridLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>
#include <QWidgetAction>

namespace sn::pick {

static void put(QMenu &m, QWidget *w) {
    auto *a = new QWidgetAction(&m);
    a->setDefaultWidget(w);
    m.addAction(a);
}

/// A button showing one drawing, with the name under it when there is one.
static QToolButton *tile(const QPixmap &px, const QString &name, const QString &tip, bool current) {
    auto *b = new QToolButton;
    b->setObjectName("tile");
    b->setIcon(QIcon(px));
    b->setIconSize(px.size() / px.devicePixelRatio());
    b->setToolTip(tip);
    b->setCheckable(true);
    b->setChecked(current);
    b->setFocusPolicy(Qt::NoFocus);
    b->setCursor(Qt::PointingHandCursor);
    if (!name.isEmpty()) {
        b->setText(QString(name).replace("&", "&&"));
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    }
    return b;
}

static QPixmap canvas(const QSize &size) {
    QPixmap px(size * 2);
    px.setDevicePixelRatio(2);
    px.fill(Qt::transparent);
    return px;
}

void heading(QMenu &m, const QString &text) {
    auto *l = new QLabel(text);
    l->setObjectName("menuHead");
    put(m, l);
}

static QPixmap swatch(const QColor &c) {
    QPixmap px = canvas({30, 30});
    QPainter g(&px);
    g.setRenderHint(QPainter::Antialiasing);
    g.setPen(QPen(QColor(128, 128, 128, 150), 1));
    g.setBrush(c.isValid() ? QBrush(c) : QBrush(Qt::NoBrush));
    g.drawRoundedRect(QRectF(1, 1, 28, 28), 8, 8);
    if (!c.isValid()) {
        g.setPen(QPen(QColor("#e5534b"), 2));
        g.drawLine(QPointF(7, 23), QPointF(23, 7));
    }
    return px;
}

void swatches(QMenu &m, const QList<Choice> &choices, const QString &current, int columns,
              std::function<void(const QString &)> chosen) {
    auto *w = new QWidget;
    auto *grid = new QGridLayout(w);
    grid->setContentsMargins(6, 2, 6, 4);
    grid->setSpacing(3);
    for (int i = 0; i < choices.size(); ++i) {
        const Choice &c = choices[i];
        auto *b = tile(swatch(c.color), {}, c.name, c.value.compare(current, Qt::CaseInsensitive) == 0);
        QObject::connect(b, &QToolButton::clicked, &m, [&m, chosen, v = c.value] { m.close(); chosen(v); });
        grid->addWidget(b, i / columns, i % columns);
    }
    put(m, w);
}

void customColor(QMenu &m, QWidget *parent, const QColor &start, std::function<void(const QString &)> chosen) {
    m.addAction("Custom colour…", parent, [parent, start, chosen] {
        const QColor c = QColorDialog::getColor(start.isValid() ? start : QColor(Qt::white), parent, "Colour");
        if (c.isValid()) chosen(c.name());
    });
}

static QPixmap sheet(const QJsonObject &paper, const QColor &bg, const QSize &size) {
    const Skin *k = Theme::get().skin();
    const QColor look = k ? k->rule : QColor();
    QPixmap px = canvas(size);
    QPainter g(&px);
    g.setRenderHint(QPainter::Antialiasing);
    g.setPen(Qt::NoPen);
    g.setBrush(bg);
    g.drawRoundedRect(QRectF(QPointF(0, 0), size), 7, 7);
    g.setClipRect(QRectF(QPointF(0, 0), size).adjusted(1, 1, -1, -1));
    g.setRenderHint(QPainter::Antialiasing, false);
    // a piece of the real page, shrunk so a few lines show, drawn stronger to be seen at this size
    g.scale(0.55, 0.55);
    paintRules(g, QRectF(0, 0, size.width() / 0.55, size.height() / 0.55), paper, bg, true, look);
    paintRules(g, QRectF(0, 0, size.width() / 0.55, size.height() / 0.55), paper, bg, true, look);
    g.resetTransform();
    g.setClipping(false);
    g.setRenderHint(QPainter::Antialiasing);
    g.setBrush(Qt::NoBrush);
    g.setPen(QPen(QColor(128, 128, 128, 140), 1));
    g.drawRoundedRect(QRectF(0.5, 0.5, size.width() - 1, size.height() - 1), 7, 7);
    return px;
}

void paperStyles(QMenu &m, const QJsonObject &paper, std::function<void(const QString &)> chosen) {
    const Theme &th = Theme::get();
    const QColor own(paper.value("bg").toString());
    const QColor bg = own.isValid() ? own : th.c(th.p().paper);
    auto *w = new QWidget;
    auto *grid = new QGridLayout(w);
    grid->setContentsMargins(6, 2, 6, 4);
    grid->setSpacing(4);
    int i = 0;
    for (const auto &r : ruleStyles()) {
        QJsonObject p = paper;
        if (paper.value("rule").toString("lines-college") != r.first) p.remove("gap");
        p.insert("rule", r.first);
        auto *b = tile(sheet(p, bg, {96, 62}), r.second, r.second, paper.value("rule").toString("lines-college") == r.first);
        QObject::connect(b, &QToolButton::clicked, &m, [&m, chosen, v = r.first] { m.close(); chosen(v); });
        grid->addWidget(b, i / 3, i % 3);
        ++i;
    }
    put(m, w);
}

QPixmap themeCard(const char *id, bool current, const QSize &size) {
    const Theme &th = Theme::get();
    const Palette *p = &palettes()[0];
    for (const Palette &x : palettes())
        if (QString(x.id) == id) p = &x;
    const Skin *k = Skin::of(id);
    const QColor accent = th.accent(id);
    QPixmap px = canvas(size);
    QPainter g(&px);
    g.setRenderHint(QPainter::Antialiasing);
    const double w = size.width(), h = size.height();
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, w, h), 9, 9);
    g.setClipPath(clip);
    g.fillRect(QRectF(0, 0, w, h), th.c(p->paper));
    g.fillRect(QRectF(0, 0, w, h * 0.2), th.c(p->rib));
    g.fillRect(QRectF(0, h * 0.2, w * 0.3, h), th.c(p->pane));
    g.fillRect(QRectF(w * 0.04, h * 0.3, w * 0.22, h * 0.1), th.c(p->selb));
    if (k) {
        // its picture on the side, and the accent on the bar
        const QRect side(0, int(h * 0.2), int(w * 0.38), int(std::ceil(h * 0.8)));
        g.fillRect(side, th.c(p->pane));
        skin::cover(g, side, k->cardPicture(), k->footAnchor == Qt::AlignBottom ? Qt::AlignVCenter : k->footAnchor);
        g.setPen(Qt::NoPen);
        g.setBrush(accent);
        g.drawRoundedRect(QRectF(w / 2 - 14, h * 0.1 - 3.5, 28, 7), 3.5, 3.5);
    }
    const double left = k ? 0.46 : 0.4;
    const QColor words = k ? isLight(th.c(p->paper)) ? QColor("#1d1d1f") : QColor("#f2f2f2") : th.c(p->ink);
    g.fillRect(QRectF(w * left, h * 0.36, w * (0.88 - left), h * 0.07), words);
    g.fillRect(QRectF(w * left, h * 0.52, w * (0.8 - left), h * 0.06), th.c(p->mute));
    g.fillRect(QRectF(w * left, h * 0.72, w * 0.22, h * 0.12), accent);
    g.setClipping(false);
    g.setBrush(Qt::NoBrush);
    if (k) {
        g.setPen(QPen(k->edgeBrush(QRectF(0, 0, w, h)), 3));
        g.drawRoundedRect(QRectF(1.5, 1.5, w - 3, h - 3), 8, 8);
    }
    g.setPen(current ? QPen(accent, 3) : QPen(QColor(128, 128, 128, 140), 1));
    g.drawRoundedRect(QRectF(1.5, 1.5, w - 3, h - 3), 8, 8);
    return px;
}

void themes(QMenu &m, std::function<void(const QString &)> chosen) {
    auto cards = [&m, chosen](QMenu &into, bool pictures, int columns) {
        auto *w = new QWidget;
        auto *grid = new QGridLayout(w);
        grid->setContentsMargins(6, 4, 6, 4);
        grid->setSpacing(4);
        int i = 0;
        for (const Palette &p : palettes()) {
            if ((Skin::of(p.id) != nullptr) != pictures) continue;
            const bool current = Theme::get().mode() == p.id;
            auto *b = tile(themeCard(p.id, current), p.name, p.name, current);
            QObject::connect(b, &QToolButton::clicked, &m, [&m, &into, chosen, v = QString(p.id)] {
                into.close();
                m.close();
                chosen(v);
            });
            grid->addWidget(b, i / columns, i % columns);
            ++i;
        }
        put(into, w);
    };
    cards(m, false, 4);
    m.addSeparator();
    // its cards are drawn when it is opened
    QMenu *more = m.addMenu("With pictures");
    QObject::connect(more, &QMenu::aboutToShow, more, [cards, more] { if (more->isEmpty()) cards(*more, true, 5); });
}

QList<Choice> named(const QStringList &hexAndNames) {
    QList<Choice> out;
    for (const QString &s : hexAndNames) {
        const QString hex = s.section('|', 0, 0);
        out << Choice{hex, s.section('|', 1), QColor(hex)};
    }
    return out;
}

class SizeGrid : public QWidget {
public:
    SizeGrid(QMenu *m, std::function<void(int, int)> chosen) : m_menu(m), m_chosen(std::move(chosen)) {
        setMouseTracking(true);
        setFixedSize(kColumns * kStep + 16, kRows * kStep + 34);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    static constexpr int kColumns = 10, kRows = 8, kStep = 22;
    void paintEvent(QPaintEvent *) override {
        const Theme &th = Theme::get();
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        QColor fill = th.accent();
        fill.setAlpha(110);
        for (int r = 0; r < kRows; ++r)
            for (int c = 0; c < kColumns; ++c) {
                const bool in = r < m_rows && c < m_columns;
                g.setPen(QPen(in ? th.accent() : th.c(th.p().line), 1));
                g.setBrush(in ? QBrush(fill) : QBrush(Qt::NoBrush));
                g.drawRoundedRect(QRectF(8 + c * kStep + 0.5, 4 + r * kStep + 0.5, kStep - 4, kStep - 4), 3, 3);
            }
        g.setPen(th.c(th.p().ink));
        g.drawText(QRect(8, kRows * kStep + 6, width() - 16, 24), Qt::AlignCenter,
                   m_rows ? QString("%1 columns, %2 rows").arg(m_columns).arg(m_rows) : QString("Choose the size"));
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        m_columns = std::clamp((int(e->position().x()) - 8) / kStep + 1, 1, kColumns);
        m_rows = std::clamp((int(e->position().y()) - 4) / kStep + 1, 1, kRows);
        update();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        mouseMoveEvent(e);
        const int r = m_rows, c = m_columns;
        const auto chosen = m_chosen;
        m_menu->close();
        chosen(r, c);
    }
    void leaveEvent(QEvent *) override { m_rows = m_columns = 0; update(); }

private:
    QMenu *m_menu;
    std::function<void(int, int)> m_chosen;
    int m_rows = 0, m_columns = 0;
};

void tableSize(QMenu &m, std::function<void(int, int)> chosen) { put(m, new SizeGrid(&m, std::move(chosen))); }

} // namespace sn::pick
