#include "FileOps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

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

private:
    QTemporaryDir m_data;
};

QTEST_APPLESS_MAIN(tst_FileOps)
#include "tst_FileOps.moc"
