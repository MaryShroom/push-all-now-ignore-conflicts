#include "DiffParser.h"
#include "GitCli.h"
#include "TestRepo.h"

#include <QtTest>

// Hunk staging end to end: split real diffs from git into single hunks,
// apply them, and check what the files and the index contain afterwards.

namespace {
constexpr int kHunks = 4;
constexpr int kSpread = 30; // lines between changes: far enough apart for separate hunks

QByteArray original()
{
    QByteArray text;
    for (int i = 0; i < kHunks * kSpread; ++i)
        text += "line " + QByteArray::number(i) + "\n";
    return text;
}

// The original with change number `k` made for every k in `mask`.
QByteArray changed(unsigned mask)
{
    QByteArray text;
    for (int i = 0; i < kHunks * kSpread; ++i) {
        const int k = i / kSpread;
        const bool isChangeLine = i % kSpread == kSpread / 2;
        if (isChangeLine && (mask >> k & 1))
            text += "CHANGED " + QByteArray::number(i) + "\n";
        else
            text += "line " + QByteArray::number(i) + "\n";
    }
    return text;
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}

struct Split {
    QByteArray raw;
    diff::Parsed parsed;
    QByteArray patchFor(std::initializer_list<size_t> hunks, size_t file = 0) const
    {
        const std::string r(raw.constData(), size_t(raw.size()));
        return QByteArray::fromStdString(diff::buildPatch(r, parsed.files[file], hunks));
    }
};

Split split(const QByteArray &raw)
{
    return {raw, diff::parse(std::string_view(raw.constData(), size_t(raw.size())))};
}
} // namespace

class tst_Patch : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { TestRepo::setUpEnvironment(); }

    void everyCombinationOfHunksCanBeStaged()
    {
        for (unsigned subset = 1; subset < (1u << kHunks); ++subset) {
            TestRepo repo;
            repo.write("f.txt", original());
            repo.commitAll("c");
            const unsigned all = (1u << kHunks) - 1;
            repo.write("f.txt", changed(all));
            GitCli git(repo.path());

            const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
            QCOMPARE(s.parsed.files[0].hunks.size(), size_t(kHunks));

            // Stage the hunks of the subset one at a time, always from a fresh diff,
            // as the app does after each click.
            for (size_t k = 0; k < size_t(kHunks); ++k) {
                if (!(subset >> k & 1))
                    continue;
                // Hunk numbers shift as hunks leave the unstaged diff: find ours by content.
                const Split now = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
                const QByteArray marker = "+CHANGED " + QByteArray::number(int(k) * kSpread + kSpread / 2) + "\n";
                size_t index = SIZE_MAX;
                for (size_t h = 0; h < now.parsed.files[0].hunks.size(); ++h) {
                    if (now.patchFor({h}).contains(marker))
                        index = h;
                }
                QVERIFY2(index != SIZE_MAX, "hunk not found");
                const QByteArray patch = now.patchFor({index});
                auto result = git.applyToIndex(patch, GitPatchDirection::Apply);
                QVERIFY2(result, qPrintable(result ? QString() : result.error().message));
            }

            // The index now holds exactly the chosen changes. The file is untouched.
            QCOMPARE(repo.git({"show", ":f.txt"}), changed(subset));
            QCOMPARE(readFile(repo.file("f.txt")), changed(all));
        }
    }

    void stagingAllHunksAtOnceInOnePatch()
    {
        TestRepo repo;
        repo.write("f.txt", original());
        repo.commitAll("c");
        repo.write("f.txt", changed(0b1111));
        GitCli git(repo.path());
        const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
        QVERIFY(git.applyToIndex(s.patchFor({0, 1, 2, 3}), GitPatchDirection::Apply));
        QVERIFY(git.diff({"f.txt"}, GitDiffSide::Unstaged).value().isEmpty());
    }

    void stagingALaterHunkFirstWorksDespiteShiftedLineNumbers()
    {
        // The first change adds lines, so every later hunk sits at different
        // numbers in the index than in the diff header.
        TestRepo repo;
        repo.write("f.txt", original());
        repo.commitAll("c");
        QByteArray edited = "inserted 1\ninserted 2\ninserted 3\n" + changed(0b1000);
        repo.write("f.txt", edited);
        GitCli git(repo.path());
        const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
        QCOMPARE(s.parsed.files[0].hunks.size(), size_t(2));
        QVERIFY(git.applyToIndex(s.patchFor({1}), GitPatchDirection::Apply));
        QCOMPARE(repo.git({"show", ":f.txt"}), changed(0b1000));
    }

    void unstagingASingleHunk()
    {
        TestRepo repo;
        repo.write("f.txt", original());
        repo.commitAll("c");
        repo.write("f.txt", changed(0b1111));
        repo.git({"add", "f.txt"});
        GitCli git(repo.path());

        const Split s = split(git.diff({"f.txt"}, GitDiffSide::Staged).value());
        QCOMPARE(s.parsed.files[0].hunks.size(), size_t(kHunks));
        QVERIFY(git.applyToIndex(s.patchFor({1}), GitPatchDirection::Reverse));
        QCOMPARE(repo.git({"show", ":f.txt"}), changed(0b1101));
        QCOMPARE(readFile(repo.file("f.txt")), changed(0b1111));
    }

    void discardingASingleHunkFromTheWorkingTree()
    {
        TestRepo repo;
        repo.write("f.txt", original());
        repo.commitAll("c");
        repo.write("f.txt", changed(0b1111));
        GitCli git(repo.path());

        const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
        QVERIFY(git.applyToWorktree(s.patchFor({2}), GitPatchDirection::Reverse));
        QCOMPARE(readFile(repo.file("f.txt")), changed(0b1011));
        QVERIFY(git.diff({"f.txt"}, GitDiffSide::Staged).value().isEmpty());
    }

    void fileWithoutAFinalNewline()
    {
        TestRepo repo;
        repo.write("f.txt", "a\nb\nc"); // no newline at the end
        repo.commitAll("c");
        repo.write("f.txt", "a\nB\nc");
        GitCli git(repo.path());
        const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
        QVERIFY(git.applyToIndex(s.patchFor({0}), GitPatchDirection::Apply));
        QCOMPARE(repo.git({"show", ":f.txt"}), QByteArray("a\nB\nc"));
    }

    void crlfFile()
    {
        TestRepo repo;
        repo.git({"config", "core.autocrlf", "false"});
        repo.write("f.txt", "a\r\nb\r\nc\r\n");
        repo.commitAll("c");
        repo.write("f.txt", "a\r\nB\r\nc\r\n");
        GitCli git(repo.path());
        const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
        QVERIFY(git.applyToIndex(s.patchFor({0}), GitPatchDirection::Apply));
        QCOMPARE(repo.git({"show", ":f.txt"}), QByteArray("a\r\nB\r\nc\r\n"));
    }

    void newAndDeletedFiles()
    {
        TestRepo repo;
        repo.write("gone.txt", "1\n2\n");
        repo.write("keep.txt", "k\n");
        repo.commitAll("c");
        QFile::remove(repo.file("gone.txt"));
        repo.write("new.txt", "n1\nn2\n");
        repo.git({"add", "-N", "new.txt"}); // known to git, so it has an unstaged diff
        GitCli git(repo.path());

        const Split s = split(git.diff({}, GitDiffSide::Unstaged).value());
        size_t goneFile = 0, newFile = 0;
        for (size_t i = 0; i < s.parsed.files.size(); ++i) {
            if (s.parsed.files[i].displayPath() == "gone.txt")
                goneFile = i;
            if (s.parsed.files[i].displayPath() == "new.txt")
                newFile = i;
        }
        QVERIFY(git.applyToIndex(s.patchFor({0}, goneFile), GitPatchDirection::Apply));
        QVERIFY(repo.git({"ls-files"}).contains("keep.txt"));
        QVERIFY(!repo.git({"ls-files"}).contains("gone.txt"));
        QVERIFY(git.applyToIndex(s.patchFor({0}, newFile), GitPatchDirection::Apply));
        QCOMPARE(repo.git({"show", ":new.txt"}), QByteArray("n1\nn2\n"));
    }

    void oneHunkOfSeveralFilesLeavesTheOthersAlone()
    {
        TestRepo repo;
        repo.write("a.txt", original());
        repo.write("b.txt", original());
        repo.commitAll("c");
        repo.write("a.txt", changed(0b11));
        repo.write("b.txt", changed(0b11));
        GitCli git(repo.path());
        const Split s = split(git.diff({}, GitDiffSide::Unstaged).value());
        QCOMPARE(s.parsed.files.size(), size_t(2));
        QVERIFY(git.applyToIndex(s.patchFor({0}, 1), GitPatchDirection::Apply)); // b.txt, first hunk
        QCOMPARE(repo.git({"show", ":b.txt"}), changed(0b01));
        QCOMPARE(repo.git({"show", ":a.txt"}), original());
    }

    void staleHunkIsRefusedAndChangesNothing()
    {
        TestRepo repo;
        repo.write("f.txt", original());
        repo.commitAll("c");
        repo.write("f.txt", changed(0b1));
        GitCli git(repo.path());
        const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
        const QByteArray patch = s.patchFor({0});

        // The file changes under the diff before the user clicks: the index
        // gets a different edit of the same line, and the working tree goes back.
        QByteArray other = changed(0b1);
        other.replace("CHANGED", "OTHER");
        repo.write("f.txt", other);
        repo.git({"add", "f.txt"});
        repo.write("f.txt", original());
        QVERIFY(!git.applyToIndex(patch, GitPatchDirection::Apply));
        QVERIFY(!git.applyToWorktree(patch, GitPatchDirection::Reverse));
        QCOMPARE(repo.git({"show", ":f.txt"}), other);
        QCOMPARE(readFile(repo.file("f.txt")), original());
    }

    void renameWithAnEditStagesAsOneHunk()
    {
        TestRepo repo;
        repo.write("old.txt", original());
        repo.commitAll("c");
        QByteArray edited = changed(0b1);
        repo.git({"mv", "old.txt", "new.txt"});
        repo.write("new.txt", edited);
        GitCli git(repo.path());

        // Unstaged: the edit on top of the staged rename.
        const Split s = split(git.diff({"new.txt"}, GitDiffSide::Unstaged).value());
        QCOMPARE(s.parsed.files[0].hunks.size(), size_t(1));
        QVERIFY(git.applyToIndex(s.patchFor({0}), GitPatchDirection::Apply));
        QCOMPARE(repo.git({"show", ":new.txt"}), edited);
    }
};

QTEST_APPLESS_MAIN(tst_Patch)
#include "tst_Patch.moc"
