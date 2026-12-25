#include "equation.h"
#include "canvas/tex.h"
#include "theme.h"
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace sn {

/// The formula as it will look, made smaller when it is wider than the window.
class FormulaPreview : public QWidget {
public:
    explicit FormulaPreview(QWidget *parent) : QWidget(parent) { setMinimumHeight(150); }
    void show(const QString &tex, bool own) { m_tex = tex; m_own = own; update(); }

protected:
    void paintEvent(QPaintEvent *) override {
        const Theme &th = Theme::get();
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        g.setPen(th.c(th.p().line));
        g.setBrush(th.c(th.p().paper));
        g.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
        if (m_tex.trimmed().isEmpty()) {
            g.setPen(th.c(th.p().mute));
            g.drawText(rect(), Qt::AlignCenter, "The equation shows here");
            return;
        }
        const tex::Formula &f = tex::layout(m_tex, 24, m_own);
        const double h = f.ascent + f.descent, k = std::min({1.0, (width() - 32) / f.width, (height() - 20) / h});
        g.translate(width() / 2.0 - f.width * k / 2, height() / 2.0 - h * k / 2);
        g.scale(k, k);
        tex::paint(g, f, {0, f.ascent}, th.c(th.p().ink));
    }

private:
    QString m_tex;
    bool m_own = true;
};

static QIcon pieceIcon(const QString &shown) {
    const QSize size(46, 34);
    QPixmap px(size * 2);
    px.setDevicePixelRatio(2);
    px.fill(Qt::transparent);
    QPainter g(&px);
    const tex::Formula &f = tex::layout(shown, 16, false);
    const double h = f.ascent + f.descent, k = std::min({1.0, (size.width() - 4) / f.width, (size.height() - 2) / h});
    g.translate(size.width() / 2.0 - f.width * k / 2, size.height() / 2.0 - h * k / 2);
    g.scale(k, k);
    const Theme &th = Theme::get();
    tex::paint(g, f, {0, f.ascent}, th.c(th.p().ink));
    g.end();
    return QIcon(px);
}

bool askFormula(QWidget *parent, QString *tex, bool *ownLine) {
    QDialog d(parent);
    d.setWindowTitle(tex->isEmpty() ? "Insert equation" : "Edit equation");
    d.resize(640, 520);
    auto *l = new QVBoxLayout(&d);
    l->setSpacing(10);
    auto *preview = new FormulaPreview(&d);
    auto *edit = new QPlainTextEdit(*tex, &d);
    edit->setPlaceholderText("LaTeX, for example  \\frac{1}{x}  or  \\sqrt{x^2+1}");
    edit->setTabChangesFocus(true);
    edit->setFixedHeight(84);
    QFont mono("JetBrains Mono");
    mono.setPixelSize(15);
    edit->setFont(mono);
    edit->setLayoutDirection(Qt::LeftToRight);
    QTextOption opt = edit->document()->defaultTextOption();
    opt.setTextDirection(Qt::LeftToRight);
    edit->document()->setDefaultTextOption(opt);
    auto *own = new QCheckBox("On a line of its own", &d);
    own->setChecked(*ownLine);

    // what is written ("@" is where the cursor or the selected part goes), and how the button shows it
    struct Piece { const char *put, *shown; };
    struct Page { const char *name; QList<Piece> pieces; };
    const QList<Page> pages{
        {"Structures",
         {{"\\frac{@}{}", "\\frac{a}{b}"}, {"@^{}", "x^{n}"}, {"@_{}", "x_{n}"}, {"\\sqrt{@}", "\\sqrt{x}"}, {"\\sqrt[3]{@}", "\\sqrt[3]{x}"},
          {"\\left(@\\right)", "\\left(\\frac{a}{b}\\right)"}, {"\\left[@\\right]", "\\left[\\frac{a}{b}\\right]"}, {"\\left|@\\right|", "\\left|x\\right|"},
          {"\\int_{@}^{}", "\\int_{a}^{b}"}, {"\\iint @", "\\iint"}, {"\\oint @", "\\oint"}, {"\\frac{d}{dx}@", "\\frac{d}{dx}"},
          {"\\frac{\\partial @}{\\partial x}", "\\frac{\\partial f}{\\partial x}"}, {"\\sum_{n=1}^{\\infty}@", "\\displaystyle\\sum_{n}^{k}"},
          {"\\prod_{n=1}^{\\infty}@", "\\displaystyle\\prod_{n}^{k}"}, {"\\lim_{x\\to 0}@", "\\displaystyle\\lim_{x\\to0}"},
          {"\\boxed{@}", "\\boxed{x}"}, {"\\vec{@}", "\\vec{a}"}, {"\\hat{@}", "\\hat{a}"}, {"\\overline{@}", "\\overline{ab}"},
          {"\\begin{pmatrix}@ & \\\\ & \\end{pmatrix}", "\\begin{pmatrix}a&b\\\\c&d\\end{pmatrix}"},
          {"\\begin{bmatrix}@ & \\\\ & \\end{bmatrix}", "\\begin{bmatrix}a&b\\\\c&d\\end{bmatrix}"},
          {"\\begin{cases}@ & \\\\ & \\end{cases}", "\\begin{cases}a\\\\b\\end{cases}"},
          {"\\begin{aligned}@ &= \\\\ &= \\end{aligned}", "\\begin{aligned}a&=b\\\\&=c\\end{aligned}"}, {"\\text{@}", "\\text{abc}"}}},
        {"Greek", {}},
        {"Symbols", {}}};
    auto simple = [](const char *names) { return QString(names).split(' '); };
    const QStringList greek = simple("\\alpha \\beta \\gamma \\delta \\epsilon \\zeta \\eta \\theta \\lambda \\mu \\nu \\xi \\pi \\rho \\sigma \\tau \\phi "
                                     "\\varphi \\chi \\psi \\omega \\Gamma \\Delta \\Theta \\Lambda \\Pi \\Sigma \\Phi \\Psi \\Omega");
    const QStringList signs = simple("\\pm \\times \\div \\cdot \\neq \\leq \\geq \\approx \\equiv \\propto \\infty \\partial \\nabla \\to \\Rightarrow "
                                     "\\Leftrightarrow \\in \\notin \\subset \\subseteq \\cup \\cap \\emptyset \\forall \\exists \\neg \\land \\lor \\oplus "
                                     "\\therefore \\angle \\perp \\parallel \\degree \\cdots \\mathbb{R}");
    auto *tabs = new QTabWidget(&d);
    auto put = [edit](QString what) {
        QTextCursor c = edit->textCursor();
        const QString in = c.selectedText();
        const bool spot = what.contains('@');
        const int at = int(what.indexOf('@'));
        what.replace("@", in);
        const int from = c.selectionStart();
        c.insertText(what);
        if (spot) c.setPosition(from + at + int(in.size()));
        edit->setTextCursor(c);
        edit->setFocus();
    };
    for (const Page &p : pages) {
        auto *w = new QWidget;
        auto *grid = new QGridLayout(w);
        grid->setSpacing(2);
        grid->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        int n = 0;
        auto add = [&](const QString &text, const QString &shown, const QString &tip) {
            auto *b = new QToolButton;
            b->setObjectName("tile");
            b->setIcon(pieceIcon(shown));
            b->setIconSize(QSize(46, 34));
            b->setToolTip(tip);
            b->setFocusPolicy(Qt::NoFocus);
            QObject::connect(b, &QToolButton::clicked, &d, [put, text] { put(text); });
            grid->addWidget(b, n / 10, n % 10);
            ++n;
        };
        for (const Piece &x : p.pieces) add(x.put, x.shown, QString(x.put).remove('@'));
        if (p.pieces.isEmpty())
            for (const QString &s : QString(p.name) == "Greek" ? greek : signs) add(s + ' ', s, s);
        tabs->addTab(w, p.name);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    auto refresh = [=] {
        preview->show(edit->toPlainText(), own->isChecked());
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!edit->toPlainText().trimmed().isEmpty());
    };
    QObject::connect(edit, &QPlainTextEdit::textChanged, &d, refresh);
    QObject::connect(own, &QCheckBox::toggled, &d, refresh);
    l->addWidget(preview, 1);
    l->addWidget(edit);
    l->addWidget(tabs);
    auto *foot = new QHBoxLayout;
    foot->addWidget(own);
    foot->addStretch();
    foot->addWidget(buttons);
    l->addLayout(foot);
    refresh();
    edit->moveCursor(QTextCursor::End);
    edit->setFocus();
    if (d.exec() != QDialog::Accepted) return false;
    // pasted with the signs around it: they are not part of the formula
    QString s = edit->toPlainText().trimmed();
    for (const auto &p : QList<QPair<QString, QString>>{{"$$", "$$"}, {"\\\\[", "\\\\]"}, {"\\\\(", "\\\\)"}, {"\\[", "\\]"}, {"\\(", "\\)"}, {"$", "$"}})
        if (s.size() > p.first.size() + p.second.size() && s.startsWith(p.first) && s.endsWith(p.second)) {
            s = s.mid(p.first.size()).chopped(p.second.size()).trimmed();
            break;
        }
    *tex = s;
    *ownLine = own->isChecked();
    return true;
}

} // namespace sn
