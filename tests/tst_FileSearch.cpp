#include "FileSearch.h"

#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

using namespace filesearch;
using search::Options;
using search::Query;

namespace {
Query plain(const QString &p, bool matchCase = true, bool word = false) { return Query(p, Options{matchCase, word, false}); }
Query re(const QString &p) { return Query(p, Options{true, false, true}); }
} // namespace

class tst_FileSearch : public QObject
{
    Q_OBJECT

    static void write(const QString &dir, const QString &rel, const QByteArray &bytes)
    {
        const QString path = QDir(dir).filePath(rel);
        QVERIFY(QDir().mkpath(QFileInfo(path).path()));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(bytes);
    }
    static QByteArray read(const QString &dir, const QString &rel)
    {
        QFile f(QDir(dir).filePath(rel));
        if (!f.open(QIODevice::ReadOnly))
            return {};
        return f.readAll();
    }
    static std::vector<FileResult> search(const Params &p, Summary *summary = nullptr)
    {
        std::vector<FileResult> out;
        const Summary s = run(p, {}, [&](FileResult &&r) { out.push_back(std::move(r)); });
        if (summary)
            *summary = s;
        return out;
    }
    static QStringList names(const std::vector<FileResult> &r)
    {
        QStringList n;
        for (const auto &f : r)
            n << f.relativePath;
        return n;
    }
    static bool git(const QString &dir, const QStringList &args)
    {
        QProcess p;
        p.setWorkingDirectory(dir);
        p.start("git", args);
        return p.waitForFinished(20000) && p.exitCode() == 0;
    }

private slots:
    void globs()
    {
        auto m = [](const QString &list, const QString &path) { return GlobSet::parse(list).matches(path); };
        QVERIFY(m("*.cpp", "a.cpp"));
        QVERIFY(m("*.cpp", "src/deep/a.cpp"));
        QVERIFY(!m("*.cpp", "a.cpp.bak"));
        QVERIFY(m("build", "build/x.o"));
        QVERIFY(m("build", "src/build/x.o"));
        QVERIFY(m("build/", "build/x.o"));
        QVERIFY(!m("build", "rebuild/x.o"));
        QVERIFY(m("src/term", "src/term/Screen.cpp"));
        QVERIFY(!m("src/term", "other/src/term/Screen.cpp"));
        QVERIFY(m("src/*.cpp", "src/a.cpp"));
        QVERIFY(!m("src/*.cpp", "src/sub/a.cpp"));
        QVERIFY(m("src/**/*.cpp", "src/sub/deep/a.cpp"));
        QVERIFY(m("src/**/*.cpp", "src/a.cpp"));
        QVERIFY(m("a?.txt, *.md", "ab.txt"));
        QVERIFY(m("a?.txt, *.md", "README.md"));
        QVERIFY(!m("a?.txt", "a/b.txt"));
        QVERIFY(m("[ab].c", "a.c"));
        QVERIFY(!m("[!ab].c", "a.c"));
        QVERIFY(m("*.c\n*.h", "x.h"));
        QVERIFY(m("./src/", "src/a"));
        QVERIFY(m("a.b", "a.b")); // the dot is a dot
        QVERIFY(!m("a.b", "axb"));
        QVERIFY(GlobSet::parse(" , ,\n").isEmpty());
        QVERIFY(!GlobSet::parse("").matches("x"));
    }

    void findsWithLineAndColumn()
    {
        QTemporaryDir dir;
        write(dir.path(), "a.txt", "one\n  two needle here\nthree\n");
        write(dir.path(), "sub/b.txt", "needle needle\n");
        Params p;
        p.root = dir.path();
        p.query = plain("needle");
        Summary s;
        const auto r = search(p, &s);
        QCOMPARE(names(r), QStringList({"a.txt", "sub/b.txt"}));
        QCOMPARE(s.matches, size_t(3));
        QCOMPARE(s.filesWithMatches, size_t(2));
        QVERIFY(!s.usedGit);
        const LineHit &h = r[0].hits[0];
        QCOMPARE(h.line, 1);
        QCOMPARE(h.column, 6);
        QCOMPARE(h.length, 6);
        QCOMPARE(h.text, QString("two needle here")); // leading blanks trimmed
        QCOMPARE(h.textColumn, 4);
        QCOMPARE(h.textLength, 6);
        QCOMPARE(h.offset, size_t(4 + 6));
        QCOMPARE(r[1].hits.size(), size_t(2));
        QCOMPARE(r[1].hits[1].column, 7);
    }
    void columnsCountUtf16()
    {
        QTemporaryDir dir;
        write(dir.path(), "u.txt", QString::fromUtf8("é😀x needle").toUtf8() + "\n");
        Params p;
        p.root = dir.path();
        p.query = plain("needle");
        const auto r = search(p);
        QCOMPARE(r.size(), size_t(1));
        QCOMPARE(r[0].hits[0].column, 5); // é(1) 😀(2) x(1) space(1)
        QCOMPARE(r[0].hits[0].text, QString::fromUtf8("é😀x needle"));
    }
    void longLinesAreCutAroundTheMatch()
    {
        QTemporaryDir dir;
        write(dir.path(), "m.txt", QByteArray(2000, 'a') + "needle" + QByteArray(2000, 'b') + "\n");
        Params p;
        p.root = dir.path();
        p.query = plain("needle");
        const auto r = search(p);
        QCOMPARE(r.size(), size_t(1));
        const LineHit &h = r[0].hits[0];
        QVERIFY(h.text.size() < 400);
        QCOMPARE(h.text.mid(h.textColumn, h.textLength), QString("needle"));
        QCOMPARE(h.column, 2000);
    }
    void regexAndOptions()
    {
        QTemporaryDir dir;
        write(dir.path(), "a.txt", "Foo foo FOOD\n");
        Params p;
        p.root = dir.path();
        p.query = plain("foo", false, true); // any case, whole word
        QCOMPARE(search(p)[0].hits.size(), size_t(2));
        p.query = plain("foo", true);
        QCOMPARE(search(p)[0].hits.size(), size_t(1));
        p.query = re("o+\\b");
        QCOMPARE(search(p)[0].hits.size(), size_t(2));
    }
    void skipsBinaryLargeAndNonUtf8()
    {
        QTemporaryDir dir;
        write(dir.path(), "text.txt", "needle\n");
        write(dir.path(), "bin.dat", QByteArray("needle\0needle", 13));
        write(dir.path(), "latin.txt", QByteArray("needle \xe9\n"));
        write(dir.path(), "big.txt", QByteArray("needle\n") + QByteArray(3000, 'x'));
        Params p;
        p.root = dir.path();
        p.query = plain("needle");
        p.maxFileBytes = 2000;
        Summary s;
        const auto r = search(p, &s);
        QCOMPARE(names(r), QStringList({"text.txt"}));
        QCOMPARE(s.skippedBinary, size_t(1));
        QCOMPARE(s.skippedEncoding, size_t(1));
        QCOMPARE(s.skippedLarge, size_t(1));
    }
    void bomAndCrlfAreHandled()
    {
        QTemporaryDir dir;
        write(dir.path(), "w.txt", QByteArray("\xEF\xBB\xBF") + "a\r\nneedle\r\nneedle$\r\n");
        Params p;
        p.root = dir.path();
        p.query = re("needle$");
        const auto r = search(p);
        QCOMPARE(r.size(), size_t(1));
        QCOMPARE(r[0].hits.size(), size_t(1)); // `$` works because \r\n is read as \n
        QCOMPARE(r[0].hits[0].line, 1);
        QCOMPARE(r[0].hits[0].offset, size_t(2));
    }
    void includeAndExclude()
    {
        QTemporaryDir dir;
        for (const char *f : {"a.cpp", "a.h", "build/gen.cpp", "src/b.cpp", "src/c.md"})
            write(dir.path(), f, "needle\n");
        Params p;
        p.root = dir.path();
        p.query = plain("needle");
        p.include = GlobSet::parse("*.cpp, *.h");
        p.exclude = GlobSet::parse("build/");
        QCOMPARE(names(search(p)), QStringList({"a.cpp", "a.h", "src/b.cpp"}));
        p.include = GlobSet::parse("src/");
        p.exclude = GlobSet::parse("*.md");
        QCOMPARE(names(search(p)), QStringList({"src/b.cpp"}));
    }
    void gitignoreIsRespected()
    {
        QTemporaryDir dir;
        if (!git(dir.path(), {"init", "-q"}))
            QSKIP("no git");
        write(dir.path(), ".gitignore", "out/\n*.log\n");
        write(dir.path(), "a.txt", "needle\n");
        write(dir.path(), "out/b.txt", "needle\n");
        write(dir.path(), "x.log", "needle\n");
        write(dir.path(), ".git/config.bak", "needle\n");
        Params p;
        p.root = dir.path();
        p.query = plain("needle");
        Summary s;
        const auto r = search(p, &s);
        QVERIFY(s.usedGit);
        QCOMPARE(names(r), QStringList({"a.txt"})); // untracked files count, ignored ones do not
    }
    void subfolderOfARepoOnlySearchesIt()
    {
        QTemporaryDir dir;
        if (!git(dir.path(), {"init", "-q"}))
            QSKIP("no git");
        write(dir.path(), "top.txt", "needle\n");
        write(dir.path(), "sub/in.txt", "needle\n");
        Params p;
        p.root = dir.path() + "/sub";
        p.query = plain("needle");
        QCOMPARE(names(search(p)), QStringList({"in.txt"}));
    }
    void symlinksAreNotFollowed()
    {
        QTemporaryDir outside, dir;
        write(outside.path(), "secret.txt", "needle\n");
        write(dir.path(), "real.txt", "needle\n");
        QVERIFY(QFile::link(outside.path() + "/secret.txt", dir.path() + "/link.txt"));
        QVERIFY(QFile::link(outside.path(), dir.path() + "/linkdir"));
        Params p;
        p.root = dir.path();
        p.query = plain("needle");
        QCOMPARE(names(search(p)), QStringList({"real.txt"}));
    }
    void trackedSymlinksAreNotFollowedInARepoEither()
    {
        QTemporaryDir outside, dir;
        if (!git(dir.path(), {"init", "-q"}))
            QSKIP("no git");
        write(outside.path(), "secret.txt", "needle\n");
        write(dir.path(), "real.txt", "needle\n");
        QVERIFY(QFile::link(outside.path() + "/secret.txt", dir.path() + "/link.txt"));
        Params p;
        p.root = dir.path();
        p.query = plain("needle");
        Summary s;
        QCOMPARE(names(search(p, &s)), QStringList({"real.txt"})); // untracked, so git lists the link
        QVERIFY(s.usedGit);
    }
    void unsavedTextIsSearchedInstead()
    {
        QTemporaryDir dir;
        write(dir.path(), "a.txt", "old\n");
        Params p;
        p.root = dir.path();
        p.query = plain("fresh");
        p.unsaved.insert(QFileInfo(dir.path() + "/a.txt").absoluteFilePath(), "line\nfresh text\n");
        const auto r = search(p);
        QCOMPARE(r.size(), size_t(1));
        QVERIFY(r[0].unsaved);
        QCOMPARE(r[0].hits[0].line, 1);
    }
    void limits()
    {
        QTemporaryDir dir;
        write(dir.path(), "a.txt", "x x x x x\n");
        write(dir.path(), "b.txt", "x x x x x\n");
        Params p;
        p.root = dir.path();
        p.query = plain("x");
        p.maxPerFile = 3;
        Summary s;
        auto r = search(p, &s);
        QCOMPARE(r[0].hits.size(), size_t(3));
        QVERIFY(r[0].truncated);
        p.maxPerFile = 100;
        p.maxMatches = 7;
        r = search(p, &s);
        QCOMPARE(s.matches, size_t(7));
        QVERIFY(s.limited);
        QCOMPARE(r.size(), size_t(2));
    }
    void stopWorks()
    {
        QTemporaryDir dir;
        for (int i = 0; i < 50; ++i)
            write(dir.path(), QString("f%1.txt").arg(i), "needle\n");
        Params p;
        p.root = dir.path();
        p.query = plain("needle");
        std::stop_source source;
        int seen = 0;
        const Summary s = run(p, source.get_token(), [&](FileResult &&) {
            if (++seen == 3)
                source.request_stop();
        });
        QVERIFY(s.stopped);
        QCOMPARE(seen, 3);
    }

    // ---- replace
    void replaceChosenOnly()
    {
        QTemporaryDir dir;
        write(dir.path(), "a.txt", "cat dog cat\ncat\n");
        Params p;
        p.root = dir.path();
        p.query = plain("cat");
        const auto r = search(p);
        QCOMPARE(r[0].hits.size(), size_t(3));
        const std::set<size_t> chosen{r[0].hits[0].offset, r[0].hits[2].offset};
        const auto done = replaceInFile(r[0].path, p.query, "bird", chosen, r[0].size, r[0].mtimeMs);
        QCOMPARE(int(done.status), int(ReplaceResult::Status::Replaced));
        QCOMPARE(done.count, size_t(2));
        QCOMPARE(read(dir.path(), "a.txt"), QByteArray("bird dog cat\nbird\n"));
    }
    void replaceKeepsCrlfAndBom()
    {
        QTemporaryDir dir;
        const QByteArray original = QByteArray("\xEF\xBB\xBF") + "a cat\r\nb cat\r\n";
        write(dir.path(), "w.txt", original);
        Params p;
        p.root = dir.path();
        p.query = plain("cat");
        const auto r = search(p);
        std::set<size_t> all;
        for (const auto &h : r[0].hits)
            all.insert(h.offset);
        const auto done = replaceInFile(r[0].path, p.query, "x\ny", all, r[0].size, r[0].mtimeMs);
        QCOMPARE(int(done.status), int(ReplaceResult::Status::Replaced));
        QCOMPARE(read(dir.path(), "w.txt"), QByteArray("\xEF\xBB\xBF") + "a x\r\ny\r\nb x\r\ny\r\n");
    }
    void replaceKeepsPermissions()
    {
        QTemporaryDir dir;
        write(dir.path(), "run.sh", "echo cat\n");
        const QString path = dir.path() + "/run.sh";
        QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        Params p;
        p.root = dir.path();
        p.query = plain("cat");
        const auto r = search(p);
        const auto done = replaceInFile(r[0].path, p.query, "dog", {r[0].hits[0].offset}, r[0].size, r[0].mtimeMs);
        QCOMPARE(int(done.status), int(ReplaceResult::Status::Replaced));
        QVERIFY(QFile::permissions(path) & QFileDevice::ExeOwner);
    }
    void replaceRegexGroups()
    {
        QTemporaryDir dir;
        write(dir.path(), "a.txt", "k=1\nk=22\n");
        Params p;
        p.root = dir.path();
        p.query = re("k=(\\d+)");
        const auto r = search(p);
        std::set<size_t> all;
        for (const auto &h : r[0].hits)
            all.insert(h.offset);
        replaceInFile(r[0].path, p.query, "v:$1", all, r[0].size, r[0].mtimeMs);
        QCOMPARE(read(dir.path(), "a.txt"), QByteArray("v:1\nv:22\n"));
    }
    void replaceRefusesAChangedFile()
    {
        QTemporaryDir dir;
        write(dir.path(), "a.txt", "cat\n");
        Params p;
        p.root = dir.path();
        p.query = plain("cat");
        const auto r = search(p);
        write(dir.path(), "a.txt", "cat cat\n"); // changed after the search
        auto done = replaceInFile(r[0].path, p.query, "dog", {r[0].hits[0].offset}, r[0].size, r[0].mtimeMs);
        QCOMPARE(int(done.status), int(ReplaceResult::Status::Stale));
        QCOMPARE(read(dir.path(), "a.txt"), QByteArray("cat cat\n"));

        // Same size and time, different text: the matches are not the ones found.
        write(dir.path(), "b.txt", "xcat\n");
        const auto r2 = search(p);
        const FileResult *b = nullptr;
        for (const auto &f : r2)
            if (f.relativePath == "b.txt")
                b = &f;
        QVERIFY(b);
        write(dir.path(), "b.txt", "cat x");
        QFile f(dir.path() + "/b.txt");
        QVERIFY(f.open(QIODevice::ReadWrite)); // keep the old time
        QVERIFY(f.setFileTime(QDateTime::fromMSecsSinceEpoch(b->mtimeMs), QFileDevice::FileModificationTime));
        f.close();
        done = replaceInFile(b->path, p.query, "dog", {b->hits[0].offset}, b->size, b->mtimeMs);
        QCOMPARE(int(done.status), int(ReplaceResult::Status::Stale));
        QCOMPARE(read(dir.path(), "b.txt"), QByteArray("cat x"));
    }
    void replaceRefusesMixedEndingsAndBinary()
    {
        QTemporaryDir dir;
        write(dir.path(), "m.txt", "cat\r\ncat\n");
        write(dir.path(), "b.bin", QByteArray("cat\0cat", 7));
        Params p;
        p.root = dir.path();
        p.query = plain("cat");
        const auto r = search(p);
        QCOMPARE(r.size(), size_t(1)); // the binary file was not searched
        auto done = replaceInFile(r[0].path, p.query, "dog", {r[0].hits[0].offset}, r[0].size, r[0].mtimeMs);
        QCOMPARE(int(done.status), int(ReplaceResult::Status::Skipped));
        QCOMPARE(read(dir.path(), "m.txt"), QByteArray("cat\r\ncat\n"));
        const QFileInfo bin(dir.path() + "/b.bin");
        done = replaceInFile(bin.absoluteFilePath(), p.query, "dog", {0}, bin.size(), bin.lastModified().toMSecsSinceEpoch());
        QCOMPARE(int(done.status), int(ReplaceResult::Status::Skipped));
    }
    void replaceWithNothingChosenOrBadQuery()
    {
        QTemporaryDir dir;
        write(dir.path(), "a.txt", "cat\n");
        const QFileInfo info(dir.path() + "/a.txt");
        auto done = replaceInFile(info.absoluteFilePath(), plain("cat"), "dog", {}, info.size(),
                                  info.lastModified().toMSecsSinceEpoch());
        QCOMPARE(int(done.status), int(ReplaceResult::Status::Skipped));
        done = replaceInFile(info.absoluteFilePath(), re("("), "dog", {0}, info.size(),
                             info.lastModified().toMSecsSinceEpoch());
        QCOMPARE(int(done.status), int(ReplaceResult::Status::Invalid));
        QCOMPARE(read(dir.path(), "a.txt"), QByteArray("cat\n"));
    }
};

QTEST_APPLESS_MAIN(tst_FileSearch)
#include "tst_FileSearch.moc"
