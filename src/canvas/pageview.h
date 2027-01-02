// One page on screen: the board, everything on it, and all the ways of editing it.
#pragma once
#include "code.h"
#include "core/library.h"
#include "ink.h"
#include "paint.h"
#include "richtext.h"
#include <QElapsedTimer>
#include <QFrame>
#include <QGraphicsTextItem>
#include <QGraphicsView>
#include <QPointer>
#include <QSet>
#include <QTextTable>
#include <QTimer>
#include <optional>

class QToolButton;
class QTouchEvent;

namespace sn {

/// The style of a box, with what the box itself says about it ("fs", "lh").
rich::Style ownStyle(const QJsonObject &block, rich::Style st);

class PageView;
class InkLayer;
class SmallWindow;

enum class Tool { Type, Lasso, Eraser, Pen, Shape };

/// Which tool is in hand; shared by both sides of a split view.
struct ToolState {
    Tool tool = Tool::Type;
    int pen = 0;          // index in the pen list
    QString shape = "line";
    QString eraser = "stroke"; // "stroke" | "part"
    bool scribbleErase = true;
    bool fingerDraws = false;
    bool penAlwaysDraws = true;
    bool palmRejection = true;
    QString hand = "rb";  // right/left + above/beside/below (a, s, b)
    bool ruler = false;
    int textSize = 18;
};

class TextBox : public QGraphicsTextItem {
    Q_OBJECT
public:
    explicit TextBox(const QString &id) : m_id(id) {}
    QString id() const { return m_id; }
    PageView *view = nullptr;

protected:
    void paint(QPainter *g, const QStyleOptionGraphicsItem *option, QWidget *widget) override;
    bool sceneEvent(QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void focusInEvent(QFocusEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;

private:
    bool autoFormat();
    void linkBehind(QTextCursor c);
    void formulaBehind();
    QString m_id;
};

struct PageData {
    QList<Stroke> strokes;
    QList<QJsonObject> blocks, images, pdfs;
};

class PageView : public QGraphicsView {
    Q_OBJECT
public:
    QColor paperColor() const;
    /// The rule lines carried on past the edge of the view, where a frame leaves room for its corners.
    void paintBeyond(QPainter *g, const QRectF &viewportRect) const;
    /// What the look itself puts on a page without a colour of its own, over `viewportRect`: the shade at its
    /// top, and the paper's texture.
    void paintPaper(QPainter *g, const QRectF &rect, const QPointF &top, double zoom) const;
    void paintPaper(QPainter *g, const QRectF &viewportRect) const { paintPaper(g, viewportRect, viewportTransform().map(QPointF(0, 0)), zoom()); }
    /// The drawing some looks have in the corner of the page, in the viewport's coordinates; empty without one.
    QRect corner() const;
    void paintCorner(QPainter *g) const;
    /// How far past the viewport the page's corner is.
    void setBeyond(const QPoint &p);
    PageView(Library *lib, ToolState *tools, QWidget *parent = nullptr);
    ~PageView() override;

    void open(const QString &id);
    void close();
    QString pageId() const { return m_id; }
    bool isPdfPage() const { return m_pdfPage; }
    void save();      // write what is waiting
    void reload();    // the page changed on disk (sync)
    void restyle();   // theme, pens or settings changed

    QJsonObject paper() const { return m_paper; }
    void setPaper(const QString &key, const QJsonValue &v);

    void undo();
    void undoStep(); // in the text while writing, or on the page
    void redoStep();
    void redo();

    // view
    double zoom() const { return transform().m11(); }
    void setZoom(double z, const QPoint &anchor = {-1, -1});
    void fitWidth();
    bool readOnly() const { return m_readOnly; }
    void setReadOnly(bool on); // a page that could not be read stays so whatever is asked
    void toolsChanged();
    void trimMemory(); // the window is put away: drop what can be drawn again

    // text (the box being edited, or the last one)
    QTextCursor textCursorNow() const;
    void formatText(const QString &what, const QVariant &value = {});

    // inserting
    void insertTextBox();
    void insertTable(int rows, int columns);
    /// Ask for a formula and put it at the cursor, or change the one that is there.
    void editFormula();
    bool onFormula() const;
    /// Writing in a text box now (not in the title, not only having done so before).
    bool inText() const { return m_lastBox && m_lastBox->view && m_lastBox->hasFocus(); }
    void copyText(bool cut);
    /// The format painter: the style of the text at the cursor goes to what is selected next.
    void paintStyle(bool on);
    bool paintingStyle() const { return m_painting; }
    void insertHtml(const QString &html, QPointF at = {-1, -1}, double width = 0);
    /// A picture where the writing is: in the text box, on a line of its own. With a place given, or nothing being
    /// written, it goes onto the page (into a text box when the place is in one).
    void insertImage(const QImage &img, QPointF at = {-1, -1}, TextBox *writing = nullptr);
    /// The same with a picture as a page keeps it.
    void insertPicture(QJsonObject record, QPointF at, TextBox *writing);
    bool insertImageFile(const QString &path, TextBox *writing = nullptr);
    /// The box being written in, also while a dialog is open.
    TextBox *writingBox() const;
    /// The selected picture: from the page into the text box under it (or a new one), and from the text onto the page.
    void pictureIntoText();
    void pictureOutOfText();
    void insertTemplate(const QString &src, double w, double h, bool keep);
    bool insertPdf(const QString &fileId, const QString &name, const QList<QSizeF> &sizes);
    void removePdfs();
    void insertDateTime();
    void pasteLink();
    void copyPageLink();
    void copyLineLink();
    void paste(bool plain = false); // plain: only the letters
    void copySelection();
    void cutSelection();
    void duplicateSelection();
    void deleteSelection(bool quiet = false);
    /// The words selected on a PDF page.
    QString pdfSelection() const;
    /// A small window over the page that shows another part of it.
    void setSmallWindow(bool on);
    SmallWindow *smallWindow() const { return m_small; }
    void eraseAllInk();
    void newTemplateFromPage();
    void scrollToBlock(const QString &blockId);
    void gotoPdfPage(int index);
    int pdfPageCount() const { return int(m_pdfRects.size()); }
    const PageData &data() const { return m_data; }

signals:
    void toast(const QString &text);
    void linkActivated(const QString &page, const QString &block);
    void activated(sn::PageView *view);
    void stateChanged();  // zoom, undo, cursor format
    void toolPicked();    // the wheel or the pen changed the tool
    void saved(const QString &id);

protected:
    void drawBackground(QPainter *g, const QRectF &rect) override;
    void drawForeground(QPainter *g, const QRectF &rect) override;
    bool viewportEvent(QEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    /// Tab belongs to the text while one is being written.
    bool focusNextPrevChild(bool next) override { return !inText() && QGraphicsView::focusNextPrevChild(next); }
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    QPoint m_beyond;
    friend class TextBox;
    friend class InkLayer;
    friend class SmallWindow;
    enum class Src { Mouse, Pen, PenEraser, Finger };
    enum class Act {
        None, Draw, Erase, Lasso, Shape, Pan, Marquee, MoveSel, MoveImage, SizeImage, TurnImage,
        MoveBlock, SizeBlock, PressBlock, PressPicture, MovePicture, SizePicture, SizeColumn, MoveRuler, TurnRuler, Wheel, TextPass, PdfText
    };

    // building the scene
    void rebuild();
    void layoutBoard(bool onlyGrow = false);
    void placeImages();
    TextBox *addTextItem(const QJsonObject &b);
    void styleTextBox(TextBox *t);
    rich::Style textStyle() const;
    /// The same for one box: those that came from OneNote have a letter size and line height of their own.
    rich::Style textStyle(const TextBox *box) const;
    QColor inkColor() const;
    bool lightPage() const { return isLight(paperColor()); }
    static bool isLight(const QColor &c) { return 0.299 * c.redF() + 0.587 * c.greenF() + 0.114 * c.blueF() > 0.55; }
    void inkChanged(const QRectF &area = {});

    // data
    void placeDate();
    QRectF headArea() const;
    void commitTexts();
    /// The records of the pictures in a box, as its text has them now.
    void syncPictures(const QString &blockId);
    void lookPictures(TextBox *t, QTextDocument *doc);
    /// A picture in the words of a box, and where it is on the page.
    struct InText {
        TextBox *box = nullptr;
        rich::TextPicture picture;
        QRectF rect;
        explicit operator bool() const { return box; }
    };
    InText pictureAt(TextBox *t, QPointF scene) const;
    InText pickedPicture() const; // the one that is selected, alone
    void pickPicture(const InText &p);
    /// Where a picture let go at `scene` would go: a box, one of its lines, before or after it.
    struct Drop {
        QPointer<TextBox> box;
        int line = -1;
        bool after = false;
        QLineF mark;
    };
    Drop dropAt(QPointF scene) const;
    void movePicture(const InText &from, const Drop &to);
    void takeOut(const InText &from, QPointF at);
    QJsonObject pictureRecord(const QImage &img) const;
    /// Several boxes and the page change in one step, which only the page can undo.
    void oneStep(const QList<TextBox *> &boxes, const std::function<void()> &change);
    void markDirty();
    void pushUndo();             // before a change
    void keepForUndo();
    void dropUndo();             // the change did not happen after all
    void repaintScene(const QRectF &r);
    void addInk(const Stroke &s); // a new stroke, on top of the rest
    void fillThumbnails();
    void restoreData(const PageData &d);
    int blockIndex(const QString &id) const;
    int imageIndex(const QString &id) const;
    double blockHeight(const QString &id) const;

    // pointer
    void press(QPointF vp, double pressure, Src src, Qt::MouseButton button, Qt::KeyboardModifiers mods);
    void move(QPointF vp, double pressure);
    void release(QPointF vp);
    void startInk(QPointF scene, double pressure, Src src);
    QRectF finishInk(); // what of the page needs painting again; null: all of it
    void cancelInk();
    void onHold();
    void eraseAt(QPointF scene);
    void finishLasso();
    void selectInside(const QPolygonF &poly, bool rect);
    void clearSelection();
    QRectF selectionRect() const;
    void updateBars();
    void flashRect(const QRectF &r);
    QPointF viewSpot() const; // where new things go
    QPointF toScene(QPointF vp) const { return viewportTransform().inverted().map(vp); }

    // ruler and wheel
    QTransform rulerTransform() const;
    void paintRuler(QPainter &g);
    /// A part of the page as it is, without handles or selections: for the small window.
    void paintArea(QPainter &g, const QRectF &target, const QRectF &area);
    void paintSheet(QPainter *g, const QRectF &area, const std::function<void()> &dressing);
    void clickPaper(QPointF scene);
    /// What is selected on the page, as it is copied.
    QJsonObject selected();
    void openWheel(QPointF vp);
    void paintWheel(QPainter &g);
    int wheelAt(QPointF vp) const;
    void pickWheel(int i);

    bool touch(QTouchEvent *e);
    bool isPalm(QPointF vp) const;

    Library *m_lib;
    ToolState *m_tools;
    QGraphicsScene m_scene;
    QString m_id;
    bool m_pdfPage = false, m_readOnly = false, m_reading = false, m_unread = false, m_dirty = false, m_loading = false;
    QJsonObject m_docRaw, m_paper;
    PageData m_data;
    QList<PdfRect> m_pdfRects;
    QList<PageData> m_undo, m_redo;
    QList<PageData> m_redoKept;  // what could be redone before the last step was begun
    QSizeF m_board;
    QTimer m_saveTimer, m_holdTimer, m_titleTimer;

    InkLayer *m_hl = nullptr, *m_pen = nullptr;
    QList<QGraphicsItem *> m_pictureItems, m_pdfItems;
    QHash<QString, TextBox *> m_boxes;
    QSet<QString> m_edited; // boxes whose text changed since the last commit
    QGraphicsTextItem *m_title = nullptr;
    QGraphicsSimpleTextItem *m_date = nullptr;
    QPointer<TextBox> m_lastBox;
    bool m_textUndoPending = false;

    // gesture in progress
    Act m_act = Act::None;
    Src m_src = Src::Mouse;
    QPointF m_start, m_last, m_startVp, m_lastVp;
    Stroke m_live;
    bool m_hasLive = false, m_straightened = false;
    QPolygonF m_path;
    QList<QPolygonF> m_shape;
    QRectF m_marquee;
    bool m_erasedSomething = false;
    QElapsedTimer m_penClock;
    QPointF m_penPos;
    bool m_penDown = false;

    // selection
    QSet<int> m_selStrokes;
    QSet<QString> m_selBlocks, m_selImages;
    QPointF m_selOffset;
    QString m_selImage, m_selBlock;
    QJsonObject m_imageBefore;
    int m_corner = -1;
    Drop m_drop;             // of the picture being dragged
    double m_boxWidth = 0;   // of its box, before
    bool m_resized = false;

    // words selected on the PDF pages: which page, and the lines on the board
    struct PdfPick { int page; QList<QRectF> lines; QString text; };
    QList<PdfPick> m_pdfPicked;
    int pdfWordsAt(QPointF scene) const; // the PDF page with words at this point; -1: none
    QPointF onPdf(int page, QPointF scene) const;
    PdfPick pdfPick(int page, const PdfStore::Words &w) const;
    void pickPdfWords(QPointF from, QPointF to);
    void placeCopies(const QJsonObject &copied, std::optional<QPointF> at, bool beside);
    std::optional<QPointF> m_pasteAt; // where the menu was opened
    /// The bar above a piece of code: its language and the copy button. True when the press was on one of them.
    bool codeClick(QPointF scene);
    code::Part codeAt(QPointF scene, TextBox **box, QTextBlock *block) const;
    void dressCode(TextBox *t);

    // ruler
    QPointF m_rulerPos;
    double m_rulerAngle = 0;
    bool m_rulerPlaced = false;

    // wheel
    bool m_wheelOpen = false;
    QPointF m_wheelPos;
    int m_wheelHover = -1;

    // touch
    int m_fingers = 0;
    double m_pinchDist = 0;
    QPointF m_pinchMid;

    QRectF m_flash;
    QTimer m_flashTimer;
    QFrame *m_selBar = nullptr, *m_imgBar = nullptr, *m_txtBar = nullptr, *m_blkBar = nullptr, *m_pdfBar = nullptr, *m_card = nullptr, *m_pages = nullptr;
    SmallWindow *m_small = nullptr;
    bool m_forSmall = false; // painting for the small window
    QToolButton *m_pill = nullptr, *m_lockBtn = nullptr;
    QString m_ctrlSide;
    bool m_ctrlRight = false, m_shiftRight = false;
    bool m_dirChord = false;
    QString m_nextDir; // the direction asked for before anything was typed
    bool m_painting = false;
    // a column border being dragged
    QPointer<QTextTable> m_sizeTable;
    int m_sizeColumn = 0;
    QList<double> m_sizeEdges;
    bool m_sized = false;

    // where typing will start: a click on empty paper only puts the caret there
    std::optional<QPointF> m_caret;
    QRectF m_hover; // the object the pointer is over, outlined to say it can be taken
    QPointF newSpot() const { return m_caret ? *m_caret : viewSpot(); }
    bool startTyping(QKeyEvent *e);
    void nudge(QPointF by);
    void widenFor(TextBox *t);
    rich::Style styleAt(const QTextCursor &c) const;
    void writeFrom(const QString &dir);
    void rejoinLater(const QString &blockId);
    void insertLink(TextBox *t, const QString &page, const QString &block, const QString &label);
    QString linkUnder(TextBox *t, QPointF local, QString *block) const;

    void buildBars();
    void buildCard();
    void updatePill();
    void togglePagesPanel();
};

} // namespace sn
