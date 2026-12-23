#include "DiffParser.h"

#include <QtTest>

#include <string>

using diff::LineKind;

namespace {
diff::Parsed parseText(const std::string &text) { return diff::parse(text); }

std::string join(std::initializer_list<const char *> lines)
{
    std::string out;
    for (const char *line : lines) {
        out += line;
        out += '\n';
    }
    return out;
}
} // namespace

class tst_DiffParser : public QObject
{
    Q_OBJECT

private slots:
    void emptyInput()
    {
        const auto p = parseText("");
        QVERIFY(p.lines.empty());
        QVERIFY(p.files.empty());
    }

    void notADiffGivesHeaderLinesOnly()
    {
        const auto p = parseText("hello\nworld\n");
        QCOMPARE(p.lines.size(), size_t(2));
        QVERIFY(p.files.empty());
        QVERIFY(p.lines[0].kind == LineKind::Header);
    }

    void modifiedFileWithNumbers()
    {
        const auto p = parseText(join({
            "diff --git a/a.txt b/a.txt",
            "index 1111111..2222222 100644",
            "--- a/a.txt",
            "+++ b/a.txt",
            "@@ -1,4 +1,4 @@ heading",
            " one",
            "-two",
            "+TWO",
            " three",
            " four",
        }));
        QCOMPARE(p.files.size(), size_t(1));
        const auto &f = p.files[0];
        QCOMPARE(QString::fromStdString(f.oldPath), QString("a.txt"));
        QCOMPARE(QString::fromStdString(f.newPath), QString("a.txt"));
        QVERIFY(f.status == diff::FileStatus::Modified);
        QCOMPARE(f.added, 1);
        QCOMPARE(f.removed, 1);
        QCOMPARE(f.hunks.size(), size_t(1));
        QCOMPARE(f.hunks[0].firstLine, size_t(4));
        QCOMPARE(f.hunks[0].lineCount, size_t(6));
        QCOMPARE(f.lineCount, size_t(10));

        QVERIFY(p.lines[4].kind == LineKind::Hunk);
        QVERIFY(p.lines[5].kind == LineKind::Context);
        QCOMPARE(p.lines[5].oldNumber, 1);
        QCOMPARE(p.lines[5].newNumber, 1);
        QVERIFY(p.lines[6].kind == LineKind::Removed);
        QCOMPARE(p.lines[6].oldNumber, 2);
        QCOMPARE(p.lines[6].newNumber, 0);
        QVERIFY(p.lines[7].kind == LineKind::Added);
        QCOMPARE(p.lines[7].oldNumber, 0);
        QCOMPARE(p.lines[7].newNumber, 2);
        QCOMPARE(p.lines[8].oldNumber, 3);
        QCOMPARE(p.lines[8].newNumber, 3);
        QCOMPARE(p.maxNumber, 4);
    }

    void numbersFollowEachHunk()
    {
        const auto p = parseText(join({
            "diff --git a/f b/f",
            "--- a/f",
            "+++ b/f",
            "@@ -1,2 +1,2 @@",
            " a",
            "-b",
            "+B",
            "@@ -100,2 +105,3 @@",
            " x",
            "+new",
            " y",
        }));
        const auto &f = p.files[0];
        QCOMPARE(f.hunks.size(), size_t(2));
        QCOMPARE(f.hunks[1].oldStart, 100);
        QCOMPARE(f.hunks[1].newStart, 105);
        QCOMPARE(f.hunks[0].lineCount, size_t(4));
        QCOMPARE(p.lines[8].oldNumber, 100);
        QCOMPARE(p.lines[8].newNumber, 105);
        QCOMPARE(p.lines[9].newNumber, 106);
        QCOMPARE(p.lines[10].oldNumber, 101);
        QCOMPARE(p.lines[10].newNumber, 107);
        QCOMPARE(p.maxNumber, 107);
    }

    void singleLineHunkHasNoCount()
    {
        const auto p = parseText(join({
            "diff --git a/f b/f", "--- a/f", "+++ b/f", "@@ -3 +3 @@", "-old", "+new",
        }));
        QCOMPARE(p.files[0].hunks[0].oldCount, 1);
        QCOMPARE(p.files[0].hunks[0].newCount, 1);
        QCOMPARE(p.files[0].added, 1);
        QCOMPARE(p.files[0].removed, 1);
    }

    void newFile()
    {
        const auto p = parseText(join({
            "diff --git a/n.txt b/n.txt",
            "new file mode 100644",
            "index 0000000..1111111",
            "--- /dev/null",
            "+++ b/n.txt",
            "@@ -0,0 +1,2 @@",
            "+a",
            "+b",
        }));
        const auto &f = p.files[0];
        QVERIFY(f.status == diff::FileStatus::Added);
        QVERIFY(f.oldPath.empty());
        QCOMPARE(QString::fromStdString(f.displayPath()), QString("n.txt"));
        QCOMPARE(f.added, 2);
        QCOMPARE(p.lines[7].newNumber, 2);
    }

    void deletedFile()
    {
        const auto p = parseText(join({
            "diff --git a/d.txt b/d.txt",
            "deleted file mode 100644",
            "--- a/d.txt",
            "+++ /dev/null",
            "@@ -1,2 +0,0 @@",
            "-a",
            "-b",
        }));
        const auto &f = p.files[0];
        QVERIFY(f.status == diff::FileStatus::Deleted);
        QVERIFY(f.newPath.empty());
        QCOMPARE(QString::fromStdString(f.displayPath()), QString("d.txt"));
        QCOMPARE(f.removed, 2);
    }

    void pureRenameHasNoHunks()
    {
        const auto p = parseText(join({
            "diff --git a/old name.txt b/new name.txt",
            "similarity index 100%",
            "rename from old name.txt",
            "rename to new name.txt",
        }));
        const auto &f = p.files[0];
        QVERIFY(f.status == diff::FileStatus::Renamed);
        QCOMPARE(QString::fromStdString(f.oldPath), QString("old name.txt"));
        QCOMPARE(QString::fromStdString(f.newPath), QString("new name.txt"));
        QVERIFY(f.hunks.empty());
    }

    void renameWithChanges()
    {
        const auto p = parseText(join({
            "diff --git a/x.txt b/y.txt",
            "similarity index 80%",
            "rename from x.txt",
            "rename to y.txt",
            "index 111..222 100644",
            "--- a/x.txt",
            "+++ b/y.txt",
            "@@ -1 +1 @@",
            "-a",
            "+b",
        }));
        const auto &f = p.files[0];
        QVERIFY(f.status == diff::FileStatus::Renamed);
        QCOMPARE(QString::fromStdString(f.oldPath), QString("x.txt"));
        QCOMPARE(QString::fromStdString(f.newPath), QString("y.txt"));
        QCOMPARE(f.hunks.size(), size_t(1));
    }

    void modeChangeOnly()
    {
        const auto p = parseText(join({
            "diff --git a/run.sh b/run.sh", "old mode 100644", "new mode 100755",
        }));
        QCOMPARE(QString::fromStdString(p.files[0].newPath), QString("run.sh"));
        QVERIFY(p.files[0].hunks.empty());
        QVERIFY(!p.files[0].binary);
    }

    void binaryFile()
    {
        const auto p = parseText(join({
            "diff --git a/i.png b/i.png",
            "index 111..222 100644",
            "Binary files a/i.png and b/i.png differ",
        }));
        QVERIFY(p.files[0].binary);
        QVERIFY(p.files[0].hunks.empty());
    }

    void pathsWithSpacesComeFromTheMarkerLines()
    {
        const auto p = parseText(join({
            "diff --git a/my file b/x.txt b/my file b/x.txt",
            "--- a/my file b/x.txt",
            "+++ b/my file b/x.txt",
            "@@ -1 +1 @@",
            "-a",
            "+b",
        }));
        QCOMPARE(QString::fromStdString(p.files[0].newPath), QString("my file b/x.txt"));
        QCOMPARE(QString::fromStdString(p.files[0].oldPath), QString("my file b/x.txt"));
    }

    void tabAfterPathIsDropped()
    {
        const auto p = parseText("diff --git a/a b/a\n--- a/a\t\n+++ b/a\t\n@@ -1 +1 @@\n-x\n+y\n");
        QCOMPARE(QString::fromStdString(p.files[0].oldPath), QString("a"));
    }

    void noNewlineNote()
    {
        const auto p = parseText(join({
            "diff --git a/f b/f", "--- a/f", "+++ b/f", "@@ -1 +1 @@",
            "-a", "\\ No newline at end of file", "+b", "\\ No newline at end of file",
        }));
        QVERIFY(p.lines[5].kind == LineKind::Note);
        QVERIFY(p.lines[7].kind == LineKind::Note);
        QCOMPARE(p.files[0].added, 1);
        QCOMPARE(p.lines[6].newNumber, 1);
        QCOMPARE(p.files[0].hunks[0].lineCount, size_t(5));
    }

    void contentThatLooksLikeHeadersStaysContent()
    {
        const auto p = parseText(join({
            "diff --git a/f b/f",
            "--- a/f",
            "+++ b/f",
            "@@ -1,3 +1,3 @@",
            "--- a/not/a/header",
            "+++ b/not/a/header",
            " diff --git a/x b/x",
            "+@@ -1 +1 @@",
        }));
        QCOMPARE(p.files.size(), size_t(1));
        QCOMPARE(p.files[0].hunks.size(), size_t(1));
        QVERIFY(p.lines[4].kind == LineKind::Removed);
        QVERIFY(p.lines[5].kind == LineKind::Added);
        QVERIFY(p.lines[6].kind == LineKind::Context);
    }

    void linesBeyondTheHunkCountsAreNotPartOfTheHunk()
    {
        const auto p = parseText(join({
            "diff --git a/f b/f", "--- a/f", "+++ b/f", "@@ -1 +1 @@", "-a", "+b", "+stray", "-stray",
        }));
        QVERIFY(p.lines[6].kind == LineKind::Header);
        QVERIFY(p.lines[7].kind == LineKind::Header);
        QCOMPARE(p.files[0].added, 1);
        QCOMPARE(p.files[0].removed, 1);
        QCOMPARE(p.lines[6].newNumber, 0);
    }

    void severalFilesSplitCleanly()
    {
        const auto p = parseText(join({
            "diff --git a/a b/a", "--- a/a", "+++ b/a", "@@ -1 +1 @@", "-1", "+2",
            "diff --git a/b b/b", "--- a/b", "+++ b/b", "@@ -1 +1 @@", "-3", "+4",
        }));
        QCOMPARE(p.files.size(), size_t(2));
        QCOMPARE(p.files[0].lineCount, size_t(6));
        QCOMPARE(p.files[1].firstLine, size_t(6));
        QCOMPARE(p.files[1].lineCount, size_t(6));
        QCOMPARE(QString::fromStdString(p.files[1].newPath), QString("b"));
        QCOMPARE(p.lines[10].oldNumber, 1); // numbers restart in the second file
    }

    void crlfLinesKeepTheirCarriageReturn()
    {
        const auto p = parseText("diff --git a/f b/f\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\r\n+b\r\n");
        // Git adds nothing after the line it prints: only the file's own lines end in CR.
        QCOMPARE(p.files[0].hunks.size(), size_t(1));
        QCOMPARE(p.files[0].added, 1);
    }

    void noTrailingNewline()
    {
        const auto p = parseText("diff --git a/f b/f\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b");
        QCOMPARE(p.lines.size(), size_t(6));
        QCOMPARE(p.files[0].added, 1);
    }

    void stoppingInTheMiddleOfAHunk()
    {
        const auto p = parseText("diff --git a/f b/f\n--- a/f\n+++ b/f\n@@ -1,50 +1,50 @@\n a\n-b\n+c\n");
        QCOMPARE(p.files[0].hunks.size(), size_t(1));
        QCOMPARE(p.files[0].hunks[0].lineCount, size_t(4));
    }

    void malformedHunkHeaderIsJustAHeaderLine()
    {
        const auto p = parseText("diff --git a/f b/f\n--- a/f\n+++ b/f\n@@ nonsense @@\n+x\n");
        QVERIFY(p.files[0].hunks.empty());
        QVERIFY(p.lines[3].kind == LineKind::Header);
    }

    void combinedDiffForAConflict()
    {
        const auto p = parseText(join({
            "diff --cc f.txt",
            "index 111,222..333",
            "--- a/f.txt",
            "+++ b/f.txt",
            "@@@ -1,3 -1,3 +1,7 @@@",
            "  base",
            "++<<<<<<< HEAD",
            " +ours",
            "+ theirs",
            " -gone",
            "  end",
        }));
        const auto &f = p.files[0];
        QVERIFY(f.combined);
        QCOMPARE(QString::fromStdString(f.newPath), QString("f.txt"));
        QCOMPARE(f.hunks.size(), size_t(1));
        QVERIFY(p.lines[5].kind == LineKind::Context);
        QVERIFY(p.lines[6].kind == LineKind::Added);
        QVERIFY(p.lines[7].kind == LineKind::Added);
        QVERIFY(p.lines[9].kind == LineKind::Removed);
        QCOMPARE(p.lines[6].newNumber, 0);
    }

    void invalidUtf8IsFine()
    {
        const auto p = parseText("diff --git a/f b/f\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-\xFF\xFE\n+\xC3\n");
        QCOMPARE(p.files[0].added, 1);
    }

    void buildPatchKeepsTheHeaderAndTheChosenHunks()
    {
        const std::string raw = join({
            "diff --git a/f b/f", "index 111..222 100644", "--- a/f", "+++ b/f",
            "@@ -1,2 +1,2 @@", " a", "-b", "+B",
            "@@ -10,2 +10,2 @@", " x", "-y", "+Y",
            "@@ -20,2 +20,2 @@", " p", "-q", "+Q",
        });
        const auto p = diff::parse(raw);
        const std::string first = diff::buildPatch(raw, p.files[0], {0});
        QCOMPARE(QString::fromStdString(first),
                 QString("diff --git a/f b/f\nindex 111..222 100644\n--- a/f\n+++ b/f\n"
                         "@@ -1,2 +1,2 @@\n a\n-b\n+B\n"));
        const std::string last = diff::buildPatch(raw, p.files[0], {2});
        QVERIFY(last.find("@@ -20,2 +20,2 @@") != std::string::npos);
        QVERIFY(last.find("@@ -1,2") == std::string::npos);
        QVERIFY(last.find("@@ -10,2") == std::string::npos);
        const std::string both = diff::buildPatch(raw, p.files[0], {0, 2});
        QVERIFY(both.find("-b") != std::string::npos && both.find("-q") != std::string::npos);
        QVERIFY(both.find("-y") == std::string::npos);
    }

    void buildPatchOfASecondFileUsesThatFilesHeader()
    {
        const std::string raw = join({
            "diff --git a/a b/a", "--- a/a", "+++ b/a", "@@ -1 +1 @@", "-1", "+2",
            "diff --git a/b b/b", "new file mode 100644", "--- /dev/null", "+++ b/b", "@@ -0,0 +1 @@", "+x",
        });
        const auto p = diff::parse(raw);
        const std::string patch = diff::buildPatch(raw, p.files[1], {0});
        QCOMPARE(QString::fromStdString(patch),
                 QString("diff --git a/b b/b\nnew file mode 100644\n--- /dev/null\n+++ b/b\n@@ -0,0 +1 @@\n+x\n"));
    }

    void buildPatchKeepsTheNoNewlineNote()
    {
        const std::string raw = join({
            "diff --git a/f b/f", "--- a/f", "+++ b/f", "@@ -1 +1 @@", "-a", "\\ No newline at end of file",
            "+b", "\\ No newline at end of file",
        });
        const auto p = diff::parse(raw);
        QCOMPARE(diff::buildPatch(raw, p.files[0], {0}), raw);
    }

    void buildPatchAddsAMissingFinalNewline()
    {
        const std::string raw = "diff --git a/f b/f\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b";
        const auto p = diff::parse(raw);
        QCOMPARE(diff::buildPatch(raw, p.files[0], {0}), raw + "\n");
    }

    void buildPatchRefusesNonsense()
    {
        const std::string raw = join({"diff --git a/f b/f", "--- a/f", "+++ b/f", "@@ -1 +1 @@", "-a", "+b"});
        const auto p = diff::parse(raw);
        QVERIFY(diff::buildPatch(raw, p.files[0], {}).empty());
        QVERIFY(diff::buildPatch(raw, p.files[0], {1}).empty()); // no such hunk
        const auto modeOnly = diff::parse("diff --git a/f b/f\nold mode 100644\nnew mode 100755\n");
        QVERIFY(diff::buildPatch("diff --git a/f b/f\nold mode 100644\nnew mode 100755\n", modeOnly.files[0], {0}).empty());
    }

    void hugeDiffParsesQuickly()
    {
        std::string text = "diff --git a/f b/f\n--- a/f\n+++ b/f\n@@ -1,1000000 +1,1000000 @@\n";
        for (int i = 0; i < 1'000'000; ++i)
            text += (i % 2) ? " context line\n" : " another one\n";
        QElapsedTimer timer;
        timer.start();
        const auto p = parseText(text);
        QVERIFY2(timer.elapsed() < 2000, qPrintable(QString::number(timer.elapsed())));
        QCOMPARE(p.lines.size(), size_t(1'000'004));
        QCOMPARE(p.maxNumber, 1'000'000);
    }
};

QTEST_APPLESS_MAIN(tst_DiffParser)
#include "tst_DiffParser.moc"
