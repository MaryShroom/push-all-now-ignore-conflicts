#include "FileOps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

#include <sys/stat.h>

using namespace fileops;

class tst_FileOps : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Keep the trash inside the test directory, not the user's own.
        QVERIFY(m_data.isValid());
        qputenv("XDG_DATA_HOME", m_data.path().toUtf8());
    }

    void validNames_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("valid");
        QTest::newRow("plain") << "main.cpp" << true;
        QTest::newRow("dotfile") << ".gitignore" << true;
        QTest::newRow("spaces inside") << "my notes.txt" << true;
        QTest::newRow("unicode") << QString::fromUtf8("日本語.txt") << true;
        QTest::newRow("empty") << "" << false;
        QTest::newRow("blank") << "   " << false;
        QTest::newRow("dot") << "." << false;
        QTest::newRow("dotdot") << ".." << false;
        QTest::newRow("slash") << "a/b" << false;
        QTest::newRow("backslash") << "a\\b" << false;
        QTest::newRow("too long") << QString(256, 'a') << false;
        QTest::newRow("max length") << QString(255, 'a') << true;
    }
    void validNames()
    {
        QFETCH(QString, name);
        QFETCH(bool, valid);
        QCOMPARE(validateName(name).isEmpty(), valid);
    }

    void createsEmptyFile()
    {
        QTemporaryDir dir;
        const Result r = createFile(dir.path(), "a.txt");
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.path, dir.filePath("a.txt"));
        QVERIFY(QFileInfo(r.path).isFile());
        QCOMPARE(QFileInfo(r.path).size(), 0);
    }

    void neverReplacesAFile()
    {
        QTemporaryDir dir;
        QFile f(dir.filePath("a.txt"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("keep me");
        f.close();

        const Result r = createFile(dir.path(), "a.txt");
        QVERIFY(!r.ok());
        QVERIFY(r.path.isEmpty());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("keep me"));
    }

    void neverReplacesAFolderOrBrokenLink()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir("d"));
        QVERIFY(!createFile(dir.path(), "d").ok());
        QVERIFY(!createFolder(dir.path(), "d").ok());

        QVERIFY(QFile::link(dir.filePath("nowhere"), dir.filePath("dangling")));
        QVERIFY(!createFile(dir.path(), "dangling").ok());
        QVERIFY(!QFileInfo::exists(dir.filePath("nowhere")));
    }

    void rejectsBadNamesAndMissingFolder()
    {
        QTemporaryDir dir;
        QVERIFY(!createFile(dir.path(), "../escape").ok());
        QVERIFY(!createFile(dir.path(), "").ok());
        QVERIFY(!createFolder(dir.path(), "a/b").ok());
        QVERIFY(!createFile(dir.filePath("missing"), "a.txt").ok());
        QVERIFY(!createFolder(dir.filePath("missing"), "x").ok());
        QVERIFY(!createFile(dir.filePath("missing"), "a.txt").error.isEmpty());
        QVERIFY(QDir(dir.path()).isEmpty());
        // a file is not a folder to create things in
        QVERIFY(createFile(dir.path(), "f").ok());
        QVERIFY(!createFile(dir.filePath("f"), "x").ok());
    }

    void createsFolder()
    {
        QTemporaryDir dir;
        const Result r = createFolder(dir.path(), "sub");
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.path, dir.filePath("sub"));
        QVERIFY(QFileInfo(r.path).isDir());
        // folders nest, one level per call
        QVERIFY(createFile(r.path, "inner.txt").ok());
    }

    void renamesFile()
    {
        QTemporaryDir dir;
        const Result made = createFile(dir.path(), "a.txt");
        QVERIFY(made.ok());
        const Result r = rename(made.path, "b.md");
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.path, dir.filePath("b.md"));
        QVERIFY(QFileInfo(r.path).isFile());
        QVERIFY(!QFileInfo::exists(made.path));
    }

    void renamesFolderWithContents()
    {
        QTemporaryDir dir;
        const Result folder = createFolder(dir.path(), "old");
        QVERIFY(createFile(folder.path, "x.txt").ok());
        const Result r = rename(folder.path, "new");
        QVERIFY2(r.ok(), qPrintable(r.error));
        QVERIFY(QFileInfo(dir.filePath("new/x.txt")).isFile());
        QVERIFY(!QFileInfo::exists(folder.path));
    }

    void renameNeverReplaces()
    {
        QTemporaryDir dir;
        QVERIFY(createFile(dir.path(), "a").ok());
        QFile b(dir.filePath("b"));
        QVERIFY(b.open(QIODevice::WriteOnly));
        b.write("other");
        b.close();

        QVERIFY(!rename(dir.filePath("a"), "b").ok());
        QVERIFY(QFileInfo(dir.filePath("a")).isFile());
        QVERIFY(b.open(QIODevice::ReadOnly));
        QCOMPARE(b.readAll(), QByteArray("other"));
    }

    void renameEdgeCases()
    {
        QTemporaryDir dir;
        const Result made = createFile(dir.path(), "a");
        // same name: nothing to do, not an error
        const Result same = rename(made.path, "a");
        QVERIFY(same.ok());
        QCOMPARE(same.path, made.path);
        // a name with a slash cannot move the file elsewhere
        QVERIFY(QDir(dir.path()).mkdir("sub"));
        QVERIFY(!rename(made.path, "sub/a").ok());
        QVERIFY(!rename(made.path, "..").ok());
        QVERIFY(QFileInfo(made.path).isFile());
        // missing source
        QVERIFY(!rename(dir.filePath("nope"), "x").ok());
    }

    void movesToTrash()
    {
        QTemporaryDir dir;
        const Result made = createFile(dir.path(), "gone.txt");
        const Result r = moveToTrash(made.path);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QVERIFY(!QFileInfo::exists(made.path));
        QVERIFY2(QFileInfo(r.path).isFile(), "the file must still exist in the trash");

        QVERIFY(!moveToTrash(made.path).ok()); // already gone
    }

    void movesFolderToTrash()
    {
        QTemporaryDir dir;
        const Result folder = createFolder(dir.path(), "d");
        QVERIFY(createFile(folder.path, "x").ok());
        const Result r = moveToTrash(folder.path);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QVERIFY(!QFileInfo::exists(folder.path));
        QVERIFY(QFileInfo(r.path + "/x").isFile());
    }

    void isInsideMatchesWholeComponents()
    {
        QVERIFY(isInside("/a/b", "/a/b"));
        QVERIFY(isInside("/a/b/c.txt", "/a/b"));
        QVERIFY(isInside("/a/b/c.txt", "/a/b/"));
        QVERIFY(!isInside("/a/bc/c.txt", "/a/b"));
        QVERIFY(!isInside("/a", "/a/b"));
    }

    void retargetFollowsRenamedFolder()
    {
        QCOMPARE(retarget("/p/old/x/y.txt", "/p/old", "/p/new"), QString("/p/new/x/y.txt"));
        QCOMPARE(retarget("/p/old", "/p/old", "/p/new"), QString("/p/new"));
        QCOMPARE(retarget("/p/older/y.txt", "/p/old", "/p/new"), QString("/p/older/y.txt"));
        QCOMPARE(retarget("/q/y.txt", "/p/old", "/p/new"), QString("/q/y.txt"));
    }

    void findsRepoRoot()
    {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        QVERIFY(QDir(root).mkpath("repo/.git"));
        QVERIFY(QDir(root).mkpath("repo/src/deep"));
        QVERIFY(createFile(root + "/repo/src/deep", "x.cpp").ok());
        QVERIFY(createFile(root, "loose.txt").ok());

        const QString repo = root + "/repo";
        QCOMPARE(findRepoRoot(root + "/repo/src/deep/x.cpp"), repo); // a file
        QCOMPARE(findRepoRoot(root + "/repo/src/deep"), repo);       // a folder
        QCOMPARE(findRepoRoot(repo), repo);                          // the root itself
        QCOMPARE(findRepoRoot(root + "/loose.txt"), findRepoRoot(root)); // same answer as its folder
    }

    void repoRootIsNearestAndAcceptsGitFile()
    {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        QVERIFY(QDir(root).mkpath("outer/.git"));
        QVERIFY(QDir(root).mkpath("outer/sub"));
        QVERIFY(createFile(root + "/outer/sub", ".git").ok()); // submodule / worktree: .git is a file
        QVERIFY(createFile(root + "/outer/sub", "f.txt").ok());
        QCOMPARE(findRepoRoot(root + "/outer/sub/f.txt"), root + "/outer/sub");
    }

    void noRepoGivesEmpty()
    {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        // Stop the search from finding a repository above the temp directory.
        if (!findRepoRoot(root).isEmpty())
            QSKIP("the temp directory is inside a git repository");
        QVERIFY(createFile(root, "a.txt").ok());
        QVERIFY(findRepoRoot(root + "/a.txt").isEmpty());
        QVERIFY(findRepoRoot(root + "/missing/file.txt").isEmpty());
    }

    // ---- moving and copying into a folder
    static QString put(const QString &path, const QByteArray &text)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly))
            return {};
        f.write(text);
        return path;
    }
    static QByteArray slurp(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<unreadable>");
    }

    void copyNamesCountUp()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QCOMPARE(copyName(root, "a.txt"), QString("a copy.txt"));
        QVERIFY(!put(root + "/a copy.txt", "x").isEmpty());
        QCOMPARE(copyName(root, "a.txt"), QString("a copy 2.txt"));
        QCOMPARE(copyName(root, "archive.tar.gz"), QString("archive copy.tar.gz"));
        QCOMPARE(copyName(root, ".bashrc"), QString(".bashrc copy"));
        QCOMPARE(copyName(root, "Makefile"), QString("Makefile copy"));
    }

    void aFileMovesIntoAFolder()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(!put(root + "/a.txt", "hello").isEmpty());
        QVERIFY(createFolder(root, "sub").ok());
        const Result moved = moveInto(root + "/a.txt", root + "/sub");
        QVERIFY(moved.ok());
        QCOMPARE(moved.path, root + "/sub/a.txt");
        QVERIFY(!QFileInfo::exists(root + "/a.txt"));
        QCOMPARE(slurp(root + "/sub/a.txt"), QByteArray("hello"));
    }

    void aFolderMovesWithItsContents()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(!put(root + "/d/x/deep.txt", "deep").isEmpty());
        QVERIFY(!put(root + "/d/top.txt", "top").isEmpty());
        QVERIFY(createFolder(root, "dest").ok());
        const Result moved = moveInto(root + "/d", root + "/dest");
        QVERIFY(moved.ok());
        QCOMPARE(slurp(root + "/dest/d/x/deep.txt"), QByteArray("deep"));
        QCOMPARE(slurp(root + "/dest/d/top.txt"), QByteArray("top"));
        QVERIFY(!QFileInfo::exists(root + "/d"));
    }

    void movingNeverReplaces()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(!put(root + "/a.txt", "new").isEmpty());
        QVERIFY(!put(root + "/sub/a.txt", "old").isEmpty());
        const Result moved = moveInto(root + "/a.txt", root + "/sub");
        QVERIFY(!moved.ok());
        QVERIFY(moved.error.contains("already exists"));
        QCOMPARE(slurp(root + "/sub/a.txt"), QByteArray("old"));
        QCOMPARE(slurp(root + "/a.txt"), QByteArray("new"));
    }

    void movingIntoTheSameFolderDoesNothing()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(!put(root + "/a.txt", "x").isEmpty());
        const Result moved = moveInto(root + "/a.txt", root);
        QVERIFY(moved.ok());
        QCOMPARE(moved.path, root + "/a.txt");
        QCOMPARE(slurp(root + "/a.txt"), QByteArray("x"));
    }

    void aFolderCannotGoIntoItself()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(!put(root + "/d/e/f.txt", "x").isEmpty());
        for (const QString &target : {root + "/d", root + "/d/e"}) {
            QVERIFY(!transferProblem(root + "/d", target).isEmpty());
            QVERIFY(!moveInto(root + "/d", target).ok());
            QVERIFY(!copyInto(root + "/d", target).ok());
        }
        QVERIFY(QFileInfo::exists(root + "/d/e/f.txt"));
        QVERIFY(QFileInfo::exists(root + "/d"));
        // a folder whose name only starts like the other is fine
        QVERIFY(createFolder(root, "d2").ok());
        QVERIFY(transferProblem(root + "/d", root + "/d2").isEmpty());
    }

    void problemsAreReported()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(!put(root + "/a.txt", "x").isEmpty());
        QVERIFY(transferProblem(root + "/gone.txt", root).contains("no longer exists"));
        QVERIFY(transferProblem(root + "/a.txt", root + "/missing").contains("does not exist"));
        QVERIFY(transferProblem(root + "/a.txt", root + "/a.txt").contains("does not exist")); // a file is no folder
        QVERIFY(transferProblem(root + "/a.txt", root).isEmpty());
        QVERIFY(!moveInto(root + "/gone.txt", root).ok());
    }

    void copyingKeepsTheOriginal()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(!put(root + "/d/x/deep.txt", "deep").isEmpty());
        QVERIFY(QFile::setPermissions(root + "/d/x/deep.txt", QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(createFolder(root, "dest").ok());
        const Result copied = copyInto(root + "/d", root + "/dest");
        QVERIFY(copied.ok());
        QCOMPARE(copied.path, root + "/dest/d");
        QCOMPARE(slurp(root + "/dest/d/x/deep.txt"), QByteArray("deep"));
        QCOMPARE(slurp(root + "/d/x/deep.txt"), QByteArray("deep"));
        QVERIFY(QFileInfo(root + "/dest/d/x/deep.txt").permissions() & QFileDevice::ExeOwner);
    }

    void copyingNeverReplacesElsewhere()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(!put(root + "/a.txt", "new").isEmpty());
        QVERIFY(!put(root + "/sub/a.txt", "old").isEmpty());
        const Result copied = copyInto(root + "/a.txt", root + "/sub");
        QVERIFY(!copied.ok());
        QCOMPARE(slurp(root + "/sub/a.txt"), QByteArray("old"));
    }

    void copyingIntoItsOwnFolderMakesANewName()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(!put(root + "/a.txt", "x").isEmpty());
        const Result first = copyInto(root + "/a.txt", root);
        QVERIFY(first.ok());
        QCOMPARE(first.path, root + "/a copy.txt");
        const Result second = copyInto(root + "/a.txt", root);
        QCOMPARE(second.path, root + "/a copy 2.txt");
        QCOMPARE(slurp(root + "/a copy 2.txt"), QByteArray("x"));
        QVERIFY(createFolder(root, "f").ok());
        QVERIFY(copyInto(root + "/f", root).ok());
        QVERIFY(QFileInfo(root + "/f copy").isDir());
    }

    void aFolderMovesAcrossDrivesToo()
    {
        // /dev/shm is its own filesystem on Linux, so renaming into it cannot work
        if (!QFileInfo("/dev/shm").isDir() || !QFileInfo("/dev/shm").isWritable())
            QSKIP("no /dev/shm");
        QTemporaryDir other("/dev/shm/panic-test-XXXXXX");
        QTemporaryDir here;
        if (!other.isValid() || !here.isValid())
            QSKIP("no second temporary folder");
        struct stat a, b;
        if (::stat(other.path().toLocal8Bit().constData(), &a) != 0 || ::stat(here.path().toLocal8Bit().constData(), &b) != 0 ||
            a.st_dev == b.st_dev)
            QSKIP("the temporary folders share a filesystem");
        QVERIFY(!put(here.path() + "/d/x/deep.txt", "deep").isEmpty());
        QVERIFY(!put(here.path() + "/d/top.txt", "top").isEmpty());
        const Result moved = moveInto(here.path() + "/d", other.path());
        QVERIFY2(moved.ok(), qPrintable(moved.error));
        QCOMPARE(slurp(other.path() + "/d/x/deep.txt"), QByteArray("deep"));
        QCOMPARE(slurp(other.path() + "/d/top.txt"), QByteArray("top"));
        QVERIFY(!QFileInfo::exists(here.path() + "/d")); // and the original is gone
        // a single file too
        QVERIFY(!put(here.path() + "/f.txt", "file").isEmpty());
        QVERIFY(moveInto(here.path() + "/f.txt", other.path()).ok());
        QCOMPARE(slurp(other.path() + "/f.txt"), QByteArray("file"));
        QVERIFY(!QFileInfo::exists(here.path() + "/f.txt"));
    }

    void linksAreCopiedAsLinks()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(!put(root + "/real.txt", "x").isEmpty());
        QVERIFY(QFile::link("real.txt", root + "/link"));
        QVERIFY(createFolder(root, "dest").ok());
        QVERIFY(copyInto(root + "/link", root + "/dest").ok());
        QVERIFY(QFileInfo(root + "/dest/link").isSymLink());
        QCOMPARE(QFile::symLinkTarget(root + "/dest/link"), QFileInfo(root + "/dest/real.txt").absoluteFilePath()); // relative target, resolved there
        // moving a link moves the link, not what it points to
        const Result moved = moveInto(root + "/link", root + "/dest");
        QVERIFY(!moved.ok()); // one is already there now
        QVERIFY(QFileInfo(root + "/real.txt").exists());
    }

private:
    QTemporaryDir m_data;
};

QTEST_APPLESS_MAIN(tst_FileOps)
#include "tst_FileOps.moc"
