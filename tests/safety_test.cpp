// What the window does when something goes wrong with the notes, the older copies of a page, and search.
#include "canvas/pageview.h"
#include "core/fold.h"
#include "core/library.h"
#include "sync/syncserver.h"
#include "ui/dialogs.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>
#include <QTimer>

using namespace sn;

static int failed = 0;
static void check(bool ok, const QString &name) {
    QTextStream(stdout) << (ok ? "ok   " : "FAIL ") << name << Qt::endl;
    if (!ok) ++failed;
}
template <typename F> static bool waitFor(F f, int ms = 8000) {
    QElapsedTimer t;
    t.start();
    while (!f() && t.elapsed() < ms) QTest::qWait(20);
    return f();
}
static QByteArray bytes(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
static QJsonObject page(const QString &id, const QString &text, int strokes = 0) {
    QJsonArray ink;
    for (int i = 0; i < strokes; ++i)
        ink << QJsonObject{{"id", QString("s%1").arg(i)}, {"t", "pen"}, {"c", "auto"}, {"w", 3}, {"p", QJsonArray{100, 150 + i * 20, 0.5, 400, 170 + i * 20, 0.5}}};
    QJsonArray blocks;
    if (!text.isEmpty()) blocks << QJsonObject{{"id", "b"}, {"x", 80}, {"y", 120}, {"w", 300}, {"html", "<div data-id=\"d1\">" + text + "</div>"}};
    return {{"id", id}, {"paper", defaultPaper()}, {"strokes", ink}, {"images", QJsonArray()}, {"pdfs", QJsonArray()}, {"blocks", blocks}};
}
static QPushButton *press(QWidget *in, const QString &text) {
    for (QPushButton *b : in->findChildren<QPushButton *>())
        if (b->text() == text) return b;
    return nullptr;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    QTemporaryDir tmp;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.filePath("settings"));
    QStandardPaths::setTestModeEnabled(true);
    const QString shots = app.arguments().value(1);
    loadFonts();
    QFont ui("IBM Plex Sans Arabic");
    ui.setPixelSize(13);
    app.setFont(ui);
    app.setPalette(Theme::get().palette());
    app.setStyleSheet(Theme::get().styleSheet());

    Library lib;
    lib.setDevice("pc");
    lib.open(tmp.filePath("data"));
    const QString bag = lib.addItem("bag", {}, "Bag"), book = lib.addItem("book", bag, "Book"), section = lib.addItem("section", book, "Section");
    const QString one = lib.addItem("page", section, "One"), two = lib.addItem("page", section, "Two");
    lib.saveLocal(Kind::Doc, page(one, "first words", 4));
    lib.saveLocal(Kind::Doc, page(two, "second page"));
    lib.flush();
    SyncServer server(&lib);
    MainWindow w(&lib, &server);
    w.setAttribute(Qt::WA_ShowWithoutActivating);
    w.resize(1100, 720);
    w.show();
    (void)QTest::qWaitForWindowExposed(&w);
    auto *view = w.findChild<PageView *>();
    auto toast = [&] { return w.findChild<QLabel *>("toast")->text(); };

    // ---- a page whose file goes bad while the program is open
    {
        view->open(two);
        lib.flush();
        lib.trimCache();
        const QString file = lib.dir() + "/docs/" + one + ".json";
        const QByteArray good = bytes(file), bad = good.left(80);
        { QFile f(file); if (f.open(QIODevice::WriteOnly)) f.write(bad); }
        view->open(one);
        check(view->readOnly(), "a page that can not be read opens for reading only");
        view->setReadOnly(false);
        check(view->readOnly(), "and the reading button does not unlock it");
        view->insertTextBox();
        view->setPaper("rule", "grid");
        view->save();
        lib.flush();
        check(bytes(file) == bad, "nothing is saved over its file");
        if (!shots.isEmpty()) w.grab().save(shots + "/unreadable.png");
        view->open(two);
        check(!view->readOnly(), "the next page can be written in");
        { QFile f(file); if (f.open(QIODevice::WriteOnly)) f.write(good); }
        view->open(one);
        check(!view->readOnly() && view->data().strokes.size() == 4, "once it can be read again it is as it was");
    }

    // ---- older versions of a page
    {
        QJsonObject theirs = page(one, "words from the iPad");
        theirs.insert("updatedAt", nowMs() + 5000);
        theirs.insert("dev", "ipad-1");
        lib.saveRemote(Kind::Doc, theirs);
        check(view->data().strokes.isEmpty(), "the page shows what the iPad sent");
        VersionsDialog d(&lib, one, &w);
        d.show();
        auto *list = d.findChild<QListWidget *>();
        check(list->count() == 1 && list->currentRow() == 0, "the copy it replaced is listed");
        check(waitFor([&] { return !d.findChild<QLabel *>("preview")->pixmap().isNull(); }), "and shown");
        if (!shots.isEmpty()) d.grab().save(shots + "/versions.png");
        press(&d, "Bring this one back")->click();
        check(view->data().strokes.size() == 4, "bringing it back shows it on the open page");
        check(lib.versions(one).size() == 2, "what it replaced is kept too");

        QJsonObject late = page(one, "written on the bus");
        late.insert("updatedAt", 1000);
        late.insert("dev", "phone");
        lib.saveRemote(Kind::Doc, late);
        check(toast().contains("One"), "a copy that arrives too late is told");
    }
    {
        // emptied here, on this PC: only the daily backup still has it
        lib.saveLocal(Kind::Doc, page(two, "worth keeping"));
        lib.autoBackup();
        lib.waitForBackup();
        lib.saveLocal(Kind::Doc, page(two, ""));
        VersionsDialog d(&lib, two, &w);
        d.show();
        auto *list = d.findChild<QListWidget *>();
        const int before = list->count();
        press(&d, "Look in the daily backups")->click();
        check(waitFor([&] { return list->count() > before; }), "a page is found in the daily backups");
        list->setCurrentRow(0);
        press(&d, "Bring this one back")->click();
        check(lib.doc(two).value("blocks").toArray().at(0).toObject().value("html").toString().contains("worth keeping"), "and brought back from there");
    }

    // ---- the recycle bin also shows what has lost its place
    {
        QJsonObject lost{{"id", "lostpage"}, {"type", "page"}, {"parentId", "nowhere"}, {"order", 1}, {"title", "Lost one"}, {"updatedAt", 5}, {"dev", "ipad"}};
        lib.saveRemote(Kind::Item, lost);
        RecycleDialog d(&lib, &w);
        auto *list = d.findChild<QListWidget *>();
        check(list->count() == 1 && list->item(0)->text().contains("Lost one"), "a page that is in no section is listed");
        list->setCurrentRow(0);
        press(&d, "Restore")->click();
        check(list->count() == 0 && lib.isAlive("lostpage"), "and can be restored");
    }

    // ---- search
    {
        check(foldText("أحمد إلى آخر المدرسة") == foldText("احمد الي اخر المدرسه"), "Arabic letters are found however they are written");
        check(foldText("مُحَمَّد") == foldText("محمد") && foldText("مـــحمد") == foldText("محمد"), "with or without vowel marks and stretching");
        check(foldText("Café ÉCOLE") == "cafe ecole" && foldText("٣٥") == "35", "accents, capitals and Arabic digits too");
        QList<int> at;
        const QString folded = foldText("مُحَمَّد هنا", &at);
        check(at.size() == folded.size() && QString("مُحَمَّد هنا").at(at.at(folded.indexOf(foldText("هنا")))) == QChar(0x0647), "and the place in the real text is known");

        for (int i = 0; i < 260; ++i) {
            const QString id = lib.addItem("page", section, QString("Many %1").arg(i));
            lib.saveLocal(Kind::Doc, page(id, QString("needle %1 المَدْرَسَة").arg(i)));
        }
        SearchDialog d(&lib, &w);
        d.show();
        auto *edit = d.findChild<QLineEdit *>();
        auto *list = d.findChild<QListWidget *>();
        auto *status = d.findChild<QLabel *>("status");
        edit->setText("المدرسه");
        check(waitFor([&] { return list->count() == 200; }), "words are found in pages just written");
        check(waitFor([&] { return (status ? status->text() : QString()).contains("200") && status->text().contains("260"); }), "it says that there are more than it lists");
        if (!shots.isEmpty()) d.grab().save(shots + "/search.png");
        edit->setText("needle 137");
        check(waitFor([&] { return list->count() == 1; }) && list->item(0)->text().contains("Many 137"), "one result, with where it is");
        edit->setText("Two");
        check(waitFor([&] { return list->count() >= 1 && list->item(0)->text().startsWith("Two"); }), "titles come first");
        edit->setText("nothing like this");
        check(waitFor([&] { return list->count() == 0 && (status ? status->text() : QString()).contains("Nothing"); }), "no result is said");
    }

    // ---- quitting while a page can not be written
    {
        view->open(two);
        lib.flush();
        const QString file = lib.dir() + "/docs/" + two + ".json";
        QFile::remove(file);
        QDir().mkpath(file + "/in the way");
        lib.saveLocal(Kind::Doc, page(two, "not on disk yet"));
        QString asked;
        QTimer answer;
        answer.setInterval(50);
        QObject::connect(&answer, &QTimer::timeout, &w, [&] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!box) return;
            answer.stop();
            asked = box->text();
            box->button(QMessageBox::Cancel)->click();
        });
        answer.start();
        const bool quits = w.readyToQuit();
        check(!asked.isEmpty() && !quits, "quitting asks first when a page is not saved");
        QDir(file).removeRecursively();
        check(w.readyToQuit() && bytes(file).contains("not on disk yet"), "and saves it once that is possible");
    }

    w.hide();
    QTextStream(stdout) << (failed ? QString::number(failed) + " failed" : QString("all passed")) << Qt::endl;
    return failed ? 1 : 0;
}
