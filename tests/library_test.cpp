// What must never happen to the notes on disk: damaged files, failed writes, two devices changing one page,
// restoring backups. Works on made-up data in a temporary folder.
#include "core/backupfile.h"
#include "core/library.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#endif

using namespace sn;

static int failed = 0;
static void check(bool ok, const char *name) {
    QTextStream(stdout) << (ok ? "ok   " : "FAIL ") << name << Qt::endl;
    if (!ok) ++failed;
}
static QByteArray bytes(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
static void put(const QString &path, const QByteArray &b) {
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(b);
}
static bool anyFileHolds(const QString &dir, const QByteArray &want) {
    const QDir d(dir);
    for (const QString &n : d.entryList(QDir::Files))
        if (bytes(d.filePath(n)) == want) return true;
    return false;
}
static QJsonObject page(const QString &id, const QString &text) {
    return {{"id", id}, {"paper", defaultPaper()}, {"strokes", QJsonArray()}, {"images", QJsonArray()}, {"pdfs", QJsonArray()},
            {"blocks", QJsonArray{QJsonObject{{"id", "b"}, {"html", text}}}}};
}
static QString textOf(const QJsonObject &doc) {
    return doc.value("blocks").toArray().at(0).toObject().value("html").toString();
}
static QJsonObject stamped(QJsonObject o, double at, const QString &dev) {
    o.insert("updatedAt", at);
    o.insert("dev", dev);
    return o;
}

/// A folder with one page inside a bag, a book and a section.
struct Notes {
    QTemporaryDir tmp;
    QString dir = tmp.filePath("data"), bag, book, section, page1;
    std::unique_ptr<Library> lib;
    Notes() {
        open();
        bag = lib->addItem("bag", {}, "Bag");
        book = lib->addItem("book", bag, "Book");
        section = lib->addItem("section", book, "Section");
        page1 = lib->addItem("page", section, "Page");
        lib->saveLocal(Kind::Doc, page(page1, "first"));
        lib->flush();
    }
    void open() {
        lib.reset(); // the old one is closed first, as when the program is started again
        lib = std::make_unique<Library>();
        lib->setDevice("pc");
        lib->open(dir);
    }
    QString doc(const QString &id) const { return dir + "/docs/" + id + ".json"; }
    QString item(const QString &id) const { return dir + "/items/" + id + ".json"; }
};

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);

    // ---- damaged files
    {
        Notes n;
        const QByteArray damaged = bytes(n.doc(n.page1)).left(60);
        n.lib.reset();
        put(n.doc(n.page1), damaged);
        n.open();
        check(!n.lib->problems().isEmpty(), "a damaged page is reported");
        n.lib->saveLocal(Kind::Doc, page(n.page1, "written later"));
        n.lib->flush();
        check(anyFileHolds(n.dir + "/damaged", damaged), "a damaged page is put aside, not written over");
    }
    {
        Notes n;
        (void)n.lib->exportBackup(n.dir + "/x.json");
        n.lib->autoBackup();
        n.lib->waitForBackup();
        n.lib.reset();
        put(n.doc(n.page1), "{\"rec\":{\"id\"");
        put(n.item(n.section), "");
        n.open();
        check(textOf(n.lib->doc(n.page1)) == "first", "a damaged page comes back from the last daily backup");
        check(n.lib->isAlive(n.page1), "a damaged section comes back from the last daily backup");
    }
    {
        // the file goes bad while the program is running
        Notes n;
        n.open();
        const QByteArray damaged = "{\"rec\":{\"id\"";
        put(n.doc(n.page1), damaged);
        check(n.lib->doc(n.page1).isEmpty(), "a page that can not be read is not made up");
        const bool saved = n.lib->saveLocal(Kind::Doc, page(n.page1, ""));
        n.lib->flush();
        check(!saved && bytes(n.doc(n.page1)) == damaged, "a page that could not be read is not saved over");
        n.lib->saveRemote(Kind::Doc, stamped(page(n.page1, "from the iPad"), nowMs() + 1000, "ipad"));
        check(textOf(n.lib->doc(n.page1)) == "from the iPad", "a newer copy from another device repairs it");
        check(n.lib->saveLocal(Kind::Doc, page(n.page1, "again")), "a repaired page can be written in again");
    }
    {
        Notes n;
        const QString code = n.lib->code();
        n.lib.reset();
        put(n.dir + "/config.json", "");
        n.open();
        check(n.lib->code() == code, "a damaged config.json does not change the pairing code");
        n.lib.reset();
        QFile::remove(n.dir + "/config.json");
        n.open();
        check(n.lib->code() == code, "a missing config.json does not change the pairing code");
        n.lib->newCode();
        const QString fresh = n.lib->code();
        n.lib.reset();
        put(n.dir + "/config.json", "{");
        n.open();
        check(fresh != code && n.lib->code() == fresh, "a new pairing code is remembered the same way");
    }
    {
        // "name (1).json": left by a cloud drive or by copying the folder
        Notes n;
        n.lib->setField(n.page1, "title", "New name");
        n.lib.reset();
        QByteArray old = bytes(n.item(n.page1));
        old.replace("New name", "Old name");
        put(n.dir + "/items/" + n.page1 + "_copy.json", old);
        n.open();
        check(n.lib->item(n.page1).value("title").toString() == "New name", "a stray copy of a file does not take its place");
    }

#ifdef Q_OS_WIN
    {
        // another program holds the file while Shadow Note starts
        Notes n;
        n.lib.reset();
        const HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(n.doc(n.page1)).utf16()), GENERIC_READ, 0,
                                     nullptr, OPEN_EXISTING, 0, nullptr);
        n.open();
        check(h != INVALID_HANDLE_VALUE && n.lib->doc(n.page1).isEmpty() && n.lib->unreadable(n.page1), "a page held by another program is known to be there");
        CloseHandle(h);
        check(textOf(n.lib->doc(n.page1)) == "first" && !n.lib->unreadable(n.page1), "and is read once it is let go");
    }
#endif

    // ---- writes that fail
    {
        Notes n;
        QSignalSpy bad(n.lib.get(), &Library::writeFailed);
        QFile::remove(n.item(n.page1));
        QDir().mkpath(n.item(n.page1) + "/in the way");
        n.lib->setField(n.page1, "title", "Not saved");
        check(bad.count() == 1, "a name that could not be saved is reported");
    }
    {
        Notes n;
        QSignalSpy bad(n.lib.get(), &Library::writeFailed);
        QFile::remove(n.doc(n.page1));
        QDir().mkpath(n.doc(n.page1) + "/in the way");
        n.lib->saveLocal(Kind::Doc, page(n.page1, "second"));
        for (int i = 0; i < 100 && !bad.count(); ++i) QTest::qWait(50);
        check(textOf(n.lib->doc(n.page1)) == "second", "a page that could not be saved stays in memory");
        QDir(n.doc(n.page1)).removeRecursively();
        QElapsedTimer t;
        t.start();
        while (!QFile::exists(n.doc(n.page1)) && t.elapsed() < 8000) QTest::qWait(50);
        check(bytes(n.doc(n.page1)).contains("second"), "it is tried again without being asked");
    }

    // ---- two devices change one page
    {
        Notes n;
        const double t = n.lib->updatedAt(Kind::Doc, n.page1);
        n.lib->saveRemote(Kind::Doc, stamped(page(n.page1, "iPad's"), t + 5, "ipad"));
        check(textOf(n.lib->doc(n.page1)) == "iPad's", "the newer copy wins");
        auto v = n.lib->versions(n.page1);
        check(v.size() == 1 && textOf(n.lib->version(v.at(0))) == "first" && v.at(0).dev == "pc", "the copy that lost is kept");
        n.lib->saveRemote(Kind::Doc, stamped(page(n.page1, "iPad's, more"), t + 9, "ipad"));
        check(n.lib->versions(n.page1).size() == 1, "one device writing on does not fill the versions");

        QSignalSpy kept(n.lib.get(), &Library::versionKept);
        n.lib->saveRemote(Kind::Doc, stamped(page(n.page1, "written offline"), t + 2, "phone"));
        v = n.lib->versions(n.page1);
        check(textOf(n.lib->doc(n.page1)) == "iPad's, more" && v.size() == 2, "an older copy that arrives late is kept too");
        check(kept.count() == 1, "and it is told");
        n.lib->saveRemote(Kind::Doc, stamped(page(n.page1, "written offline"), t + 2, "phone"));
        check(n.lib->versions(n.page1).size() == 2, "the same copy sent twice is kept once");
        n.lib->saveRemote(Kind::Doc, stamped(page(n.page1, "iPad's, more"), t + 3, "phone"));
        check(n.lib->versions(n.page1).size() == 2, "a copy with the same contents is not kept");

        n.open();
        v = n.lib->versions(n.page1);
        QStringList texts;
        for (const auto &x : v) texts << textOf(n.lib->version(x));
        check(texts.contains("first") && texts.contains("written offline"), "versions are there after a restart");
        for (const auto &x : v)
            if (textOf(n.lib->version(x)) == "first") n.lib->restoreVersion(x);
        check(textOf(n.lib->doc(n.page1)) == "first", "a version can be brought back");
        texts.clear();
        for (const auto &x : n.lib->versions(n.page1)) texts << textOf(n.lib->version(x));
        check(texts.contains("iPad's, more"), "and what it replaced is kept");
        double at = t + 100;
        for (int i = 0; i < 30; ++i) n.lib->saveRemote(Kind::Doc, stamped(page(n.page1, QString::number(i)), at += 10, i % 2 ? "a" : "b"));
        check(n.lib->versions(n.page1).size() <= 10, "only the last ones are kept");
        n.lib->purge(n.page1);
        check(n.lib->versions(n.page1).isEmpty(), "deleting forever takes the versions too");
    }

    // ---- the tree
    {
        Notes n;
        // three pages with the same order, as two devices make them
        QStringList ids;
        for (const char *id : {"pa", "pb", "pc"}) {
            ids << id;
            n.lib->saveRemote(Kind::Item, stamped({{"id", id}, {"type", "page"}, {"parentId", n.section}, {"order", 7}, {"title", id}}, 5, "ipad"));
        }
        auto order = [&] {
            QString s;
            for (const QJsonObject &o : n.lib->children(n.section)) s += o.value("title").toString() + ' ';
            return s.trimmed();
        };
        check(order() == "Page pa pb pc", "pages with one order are listed by id");
        n.lib->move("pc", n.section, 2);
        check(order() == "Page pa pc pb", "a page moves between two with the same order");
        n.lib->shift("pa", 1);
        check(order() == "Page pc pa pb", "a page moves down past one with the same order");
        for (int i = 0; i < 200; ++i) n.lib->move(i % 2 ? "pa" : "pb", n.section, 1);
        check(order() == "Page pa pb pc", "moving to one place many times keeps working");
    }
    {
        Notes n;
        n.lib.reset();
        QFile::remove(n.item(n.section)); // its section never arrived, or was lost
        n.open();
        auto lost = n.lib->strays();
        check(lost.size() == 1 && lost.first().value("id").toString() == n.page1, "a page without its section is found");
        n.lib->restore(n.page1);
        check(n.lib->isAlive(n.page1) && n.lib->strays().isEmpty(), "and can be brought back into the tree");
        check(n.lib->ancestor(n.page1, "bag").value("title").toString() == "Recovered", "in a bag called Recovered");
    }
    {
        Notes n;
        const QString a = n.lib->addItem("group", n.bag, "A"), b = n.lib->addItem("group", n.bag, "B");
        n.lib->move(n.book, a);
        // two devices each put one group into the other
        QJsonObject ga = n.lib->item(a), gb = n.lib->item(b);
        ga.insert("parentId", b);
        gb.insert("parentId", a);
        n.lib->saveRemote(Kind::Item, stamped(ga, nowMs() + 1000, "ipad"));
        n.lib->saveRemote(Kind::Item, stamped(gb, nowMs() + 1000, "phone"));
        check(!n.lib->isAlive(n.page1) && !n.lib->strays().isEmpty(), "groups inside each other are found");
        while (!n.lib->strays().isEmpty()) {
            const auto before = n.lib->strays().size();
            n.lib->restore(n.lib->strays().first().value("id").toString());
            if (n.lib->strays().size() >= before) break;
        }
        check(n.lib->strays().isEmpty() && n.lib->isAlive(n.page1) && n.lib->isAlive(a) && n.lib->isAlive(b), "and brought back");
    }

    // ---- backups
    {
        Notes n;
        const QByteArray pdf = "%PDF " + QByteArray(300000, '\x81') + "\"]}\\";
        n.lib->addFile("f1", "a \"quoted\" name].pdf", "application/pdf", pdf, true);
        n.lib->saveLocal(Kind::Doc, page(n.page1, "tricky \"text\" ]}{[ \\ \u0645\u0631\u062d\u0628\u0627"));
        const QString path = n.tmp.filePath("b.json");
        check(n.lib->exportBackup(path), "a backup is written");
        Library other;
        other.setDevice("pc2");
        other.open(n.tmp.filePath("other"));
        int restored = 0;
        QList<int> steps;
        check(other.importBackup(path, &restored, nullptr, [&](int percent) { steps << percent; }) && restored == 6, "it opens on another PC");
        check(!steps.isEmpty() && std::is_sorted(steps.cbegin(), steps.cend()) && steps.first() >= 0 && steps.last() == 100, "and tells how far it is");
        check(textOf(other.doc(n.page1)) == textOf(n.lib->doc(n.page1)) && other.isAlive(n.page1), "with its pages");
        check(bytes(other.filePath("f1")) == pdf && other.fileMeta("f1") == n.lib->fileMeta("f1"), "and its PDFs");

        // spaces and line ends, and other parts first: the web app and people's editors write it so
        const QByteArray neat = QJsonDocument::fromJson(bytes(path)).toJson(QJsonDocument::Indented);
        put(n.tmp.filePath("neat.json"), neat);
        Library third;
        third.setDevice("pc3");
        third.open(n.tmp.filePath("third"));
        check(third.importBackup(n.tmp.filePath("neat.json"), &restored) && restored == 6, "written neatly, it opens as well");

        put(n.tmp.filePath("half.json"), bytes(path).left(bytes(path).size() / 2));
        Library fourth;
        fourth.setDevice("pc4");
        fourth.open(n.tmp.filePath("fourth"));
        QString error;
        check(!fourth.importBackup(n.tmp.filePath("half.json"), &restored, &error) && !error.isEmpty()
                  && fourth.ids(Kind::Item).isEmpty() && fourth.fileIds().isEmpty(), "half a backup is refused and changes nothing");

        // deleted forever, then restored
        n.lib->purge(n.page1);
        check(n.lib->importBackup(path, &restored) && n.lib->isAlive(n.page1) && textOf(n.lib->doc(n.page1)).startsWith("tricky"),
              "a page deleted forever comes back with its contents");

        // changed since the backup: ours stays, and the backup's copy can still be reached
        n.lib->saveLocal(Kind::Doc, page(n.page1, "emptied by mistake"));
        n.lib->importBackup(path, &restored);
        check(textOf(n.lib->doc(n.page1)) == "emptied by mistake", "restoring does not take newer work away");
        bool found = false;
        for (const auto &x : n.lib->versions(n.page1)) found |= textOf(n.lib->version(x)).startsWith("tricky");
        check(found, "the backup's older copy of a page is among its versions");
    }
    {
        Notes n;
        const QString other = n.lib->addItem("page", n.section, "Other");
        n.lib->saveLocal(Kind::Doc, page(other, "fine"));
        n.lib->flush();
        n.lib->trimCache();
        put(n.doc(n.page1), "{\"rec\"");
        QString error;
        const QString path = n.tmp.filePath("b.json");
        check(n.lib->exportBackup(path, &error) && !error.isEmpty(), "a backup that had to leave a page out says so");
        check(bytes(path).contains("fine"), "and holds all the others");
    }
    {
        // which daily backups stay
        Notes n;
        QDir().mkpath(n.dir + "/backups");
        const QDate today = QDate::currentDate();
        for (int i = 1; i <= 200; ++i)
            put(n.dir + "/backups/shadow-note-backup-" + today.addDays(-i).toString("yyyy-MM-dd") + ".json", "{}");
        n.lib->autoBackup();
        n.lib->waitForBackup();
        const QStringList left = QDir(n.dir + "/backups").entryList({"*.json"}, QDir::Files, QDir::Name);
        int week = 0;
        for (int i = 0; i < 7; ++i) week += left.contains("shadow-note-backup-" + today.addDays(-i).toString("yyyy-MM-dd") + ".json");
        check(week == 7, "the backups of the last 7 days stay");
        check(left.size() <= 14, "no more than 14 stay");
        check(QDate::fromString(left.first().mid(19, 10), "yyyy-MM-dd") <= today.addDays(-60), "one of them is at least two months old");
    }

    {
        // the same, one day after another
        QStringList have{"shadow-note-backup-mine.json"};
        bool week = true, old = true, few = true;
        const QDate start(2026, 1, 1);
        auto name = [](QDate d) { return "shadow-note-backup-" + d.toString("yyyy-MM-dd") + ".json"; };
        for (int i = 0; i < 500; ++i) {
            const QDate today = start.addDays(i);
            have << name(today);
            for (const QString &n : spareBackups(have)) have.removeAll(n);
            for (int k = 0; k < std::min(i, 7); ++k) week &= have.contains(name(today.addDays(-k)));
            if (i > 120) old &= std::any_of(have.cbegin(), have.cend(), [&](const QString &n) { return n < name(today.addDays(-55)); });
            few &= have.size() <= 15;
        }
        check(week && few, "day after day, the last week stays and no more than 14 are kept");
        check(old, "and there is always one about two months old");
        check(have.contains("shadow-note-backup-mine.json"), "a file you put there yourself is not deleted");
    }

    QTextStream(stdout) << (failed ? QString("%1 failed").arg(failed) : QString("all passed")) << Qt::endl;
    return failed ? 1 : 0;
}
