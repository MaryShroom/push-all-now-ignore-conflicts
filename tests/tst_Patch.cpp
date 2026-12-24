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

public:
    // ---- line by line ----------------------------------------------------

    // One file as a script of context, deleted and added lines, in the order
    // git prints them. Every changed line has its own text so a test can find it.
    struct Item {
        char kind; // ' ', '-', '+'
        QByteArray text;
    };
    static QList<Item> script()
    {
        QList<Item> items;
        auto ctx = [&](int from, int to) {
            for (int i = from; i < to; ++i)
                items.append({' ', "ctx " + QByteArray::number(i)});
        };
        ctx(0, 4);
        items.append({'-', "d0"});
        items.append({'-', "d1"});
        items.append({'+', "a0"});
        ctx(4, 6);
        items.append({'+', "a1"});
        items.append({'+', "a2"});
        ctx(6, 8);
        items.append({'-', "d2"});
        ctx(8, 9);
        items.append({'-', "d3"});
        items.append({'+', "a3"});
        ctx(9, 30); // far enough to start a second hunk
        items.append({'-', "d4"});
        items.append({'+', "a4"});
        items.append({'+', "a5"});
        ctx(30, 34);
        return items;
    }
    static QByteArray fileOf(const QList<Item> &items, bool newSide)
    {
        QByteArray text;
        for (const Item &i : items) {
            if (i.kind == ' ' || i.kind == (newSide ? '+' : '-'))
                text += i.text + "\n";
        }
        return text;
    }
    static QList<int> changeIndexes(const QList<Item> &items)
    {
        QList<int> out;
        for (int i = 0; i < items.size(); ++i) {
            if (items[i].kind != ' ')
                out << i;
        }
        return out;
    }
    // What the target holds after the chosen changes were applied to it.
    static QByteArray expected(const QList<Item> &items, const QList<int> &changes, unsigned subset, bool reverse)
    {
        QByteArray text;
        for (int i = 0; i < items.size(); ++i) {
            const Item &item = items[i];
            if (item.kind == ' ') {
                text += item.text + "\n";
                continue;
            }
            const bool chosen = subset >> changes.indexOf(i) & 1;
            const bool keep = reverse ? (item.kind == '+' ? !chosen : chosen)
                                      : (item.kind == '-' ? !chosen : chosen);
            if (keep)
                text += item.text + "\n";
        }
        return text;
    }
    // Enough subsets to be convincing without taking minutes: every single
    // change, every one left out, and a spread of the rest.
    static QList<unsigned> someSubsets(int changes, unsigned stride)
    {
        const unsigned all = (1u << changes) - 1;
        QList<unsigned> out;
        for (int i = 0; i < changes; ++i)
            out << (1u << i) << (all ^ (1u << i));
        out << all;
        for (unsigned subset = 1; subset < all; subset += stride)
            out << subset;
        return out;
    }
    static std::vector<size_t> linesOf(const Split &s, const QList<Item> &items, const QList<int> &changes,
                                       unsigned subset)
    {
        std::vector<size_t> lines;
        const QByteArray &raw = s.raw;
        const QList<QByteArray> all = raw.split('\n');
        for (int c = 0; c < changes.size(); ++c) {
            if (!(subset >> c & 1))
                continue;
            const Item &item = items[changes[c]];
            const QByteArray wanted = QByteArray(1, item.kind) + item.text;
            for (int l = 0; l < all.size(); ++l) {
                if (all[l] == wanted)
                    lines.push_back(size_t(l));
            }
        }
        return lines;
    }

private slots:
    void everySubsetOfLinesCanBeStaged()
    {
        const QList<Item> items = script();
        const QList<int> changes = changeIndexes(items);
        const QByteArray before = fileOf(items, false);
        const QByteArray after = fileOf(items, true);
        for (const unsigned subset : someSubsets(changes.size(), 29)) {
            TestRepo repo;
            repo.write("f.txt", before);
            repo.commitAll("c");
            repo.write("f.txt", after);
            GitCli git(repo.path());
            const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
            const std::string raw(s.raw.constData(), size_t(s.raw.size()));
            const std::string patch = diff::buildLinePatch(raw, s.parsed.files[0], linesOf(s, items, changes, subset), false);
            QVERIFY2(!patch.empty(), qPrintable(QString::number(subset)));
            const auto result = git.applyToIndex(QByteArray::fromStdString(patch), GitPatchDirection::Apply);
            QVERIFY2(result, qPrintable(QString("subset %1: %2\n%3").arg(subset).arg(result ? "" : result.error().stderrText,
                                                                                  QString::fromStdString(patch))));
            QCOMPARE(repo.git({"show", ":f.txt"}), expected(items, changes, subset, false));
            QCOMPARE(readFile(repo.file("f.txt")), after); // the file itself is untouched
        }
    }

    void linesCanBeUnstaged()
    {
        const QList<Item> items = script();
        const QList<int> changes = changeIndexes(items);
        const QByteArray before = fileOf(items, false);
        const QByteArray after = fileOf(items, true);
        for (const unsigned subset : someSubsets(changes.size(), 37)) {
            TestRepo repo;
            repo.write("f.txt", before);
            repo.commitAll("c");
            repo.write("f.txt", after);
            repo.git({"add", "f.txt"});
            GitCli git(repo.path());
            const Split s = split(git.diff({"f.txt"}, GitDiffSide::Staged).value());
            const std::string raw(s.raw.constData(), size_t(s.raw.size()));
            const std::string patch = diff::buildLinePatch(raw, s.parsed.files[0], linesOf(s, items, changes, subset), true);
            QVERIFY(!patch.empty());
            const auto result = git.applyToIndex(QByteArray::fromStdString(patch), GitPatchDirection::Reverse);
            QVERIFY2(result, qPrintable(QString("subset %1: %2\n%3").arg(subset).arg(result ? "" : result.error().stderrText,
                                                                                  QString::fromStdString(patch))));
            // The chosen changes leave the index, the rest stays.
            QCOMPARE(repo.git({"show", ":f.txt"}), expected(items, changes, subset, true));
            QCOMPARE(readFile(repo.file("f.txt")), after);
        }
    }

    void linesCanBeDiscarded()
    {
        const QList<Item> items = script();
        const QList<int> changes = changeIndexes(items);
        const QByteArray before = fileOf(items, false);
        const QByteArray after = fileOf(items, true);
        for (const unsigned subset : someSubsets(changes.size(), 41)) {
            TestRepo repo;
            repo.write("f.txt", before);
            repo.commitAll("c");
            repo.write("f.txt", after);
            GitCli git(repo.path());
            const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
            const std::string raw(s.raw.constData(), size_t(s.raw.size()));
            const std::string patch = diff::buildLinePatch(raw, s.parsed.files[0], linesOf(s, items, changes, subset), true);
            QVERIFY(!patch.empty());
            const auto result = git.applyToWorktree(QByteArray::fromStdString(patch), GitPatchDirection::Reverse);
            QVERIFY2(result, qPrintable(QString("subset %1: %2").arg(subset).arg(result ? "" : result.error().stderrText)));
            QCOMPARE(readFile(repo.file("f.txt")), expected(items, changes, subset, true));
            QCOMPARE(repo.git({"show", ":f.txt"}), before); // the index never moved
        }
    }

    void lineStagingOneLineAtATimeReachesTheSameFile()
    {
        const QList<Item> items = script();
        const QByteArray before = fileOf(items, false);
        const QByteArray after = fileOf(items, true);
        TestRepo repo;
        repo.write("f.txt", before);
        repo.commitAll("c");
        repo.write("f.txt", after);
        GitCli git(repo.path());
        int steps = 0;
        // Always take the first changed line of a fresh diff, as clicking would.
        for (;;) {
            const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
            if (s.raw.isEmpty())
                break;
            const std::string raw(s.raw.constData(), size_t(s.raw.size()));
            size_t line = SIZE_MAX;
            for (size_t l = 0; l < s.parsed.lines.size() && line == SIZE_MAX; ++l) {
                if (s.parsed.lines[l].kind == diff::LineKind::Added || s.parsed.lines[l].kind == diff::LineKind::Removed)
                    line = l;
            }
            QVERIFY(line != SIZE_MAX);
            const std::string patch = diff::buildLinePatch(raw, s.parsed.files[0], {line}, false);
            const auto result = git.applyToIndex(QByteArray::fromStdString(patch), GitPatchDirection::Apply);
            QVERIFY2(result, qPrintable(result ? "" : result.error().stderrText + "\n" + QString::fromStdString(patch)));
            QVERIFY(++steps < 100);
        }
        QCOMPARE(steps, int(changeIndexes(items).size()));
        QCOMPARE(repo.git({"show", ":f.txt"}), after);
        QVERIFY(repo.git({"diff"}).isEmpty());
    }

    void choosingContextOnlyOrNothingGivesNoPatch()
    {
        const QList<Item> items = script();
        TestRepo repo;
        repo.write("f.txt", fileOf(items, false));
        repo.commitAll("c");
        repo.write("f.txt", fileOf(items, true));
        GitCli git(repo.path());
        const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
        const std::string raw(s.raw.constData(), size_t(s.raw.size()));
        QVERIFY(diff::buildLinePatch(raw, s.parsed.files[0], {}, false).empty());
        size_t context = 0;
        for (size_t l = 0; l < s.parsed.lines.size(); ++l) {
            if (s.parsed.lines[l].kind == diff::LineKind::Context)
                context = l;
        }
        QVERIFY(diff::buildLinePatch(raw, s.parsed.files[0], {context}, false).empty());
        QVERIFY(diff::buildLinePatch(raw, s.parsed.files[0], {99999}, false).empty());
        // A header line or "@@" line is not a change either.
        QVERIFY(diff::buildLinePatch(raw, s.parsed.files[0], {0, s.parsed.files[0].hunks[0].firstLine}, false).empty());
    }

    void hunkHeadersAreRecountedAndKeepTheirFunctionName()
    {
        TestRepo repo;
        repo.write("f.c", "int main()\n{\n    a();\n    b();\n    c();\n}\n");
        repo.commitAll("c");
        repo.write("f.c", "int main()\n{\n    a();\n    B();\n    c();\n    d();\n}\n");
        GitCli git(repo.path());
        const Split s = split(git.diff({"f.c"}, GitDiffSide::Unstaged).value());
        const std::string raw(s.raw.constData(), size_t(s.raw.size()));
        size_t added = SIZE_MAX;
        for (size_t l = 0; l < s.parsed.lines.size(); ++l) {
            if (s.parsed.lines[l].kind == diff::LineKind::Added && s.raw.split('\n')[int(l)] == "+    d();")
                added = l;
        }
        QVERIFY(added != SIZE_MAX);
        const QByteArray patch = QByteArray::fromStdString(diff::buildLinePatch(raw, s.parsed.files[0], {added}, false));
        // Five old lines stay (the replaced b() becomes context), six new ones: d() is the one change.
        QVERIFY2(patch.contains("@@ -1,6 +1,7 @@"), patch.constData());
        QVERIFY(!patch.contains("+    B();"));
        QVERIFY(patch.contains(" \x20\x20\x20 b();"));
    }

    void wholeNewOrDeletedFilesCannotBeSplit()
    {
        TestRepo repo;
        repo.write("keep.txt", "k\n");
        repo.write("gone.txt", "1\n2\n3\n");
        repo.commitAll("c");
        repo.git({"rm", "-q", "gone.txt"});
        repo.write("new.txt", "x\ny\nz\n");
        repo.git({"add", "new.txt"});
        GitCli git(repo.path());
        const Split s = split(git.diff({}, GitDiffSide::Staged).value());
        QCOMPARE(s.parsed.files.size(), size_t(2));
        const std::string raw(s.raw.constData(), size_t(s.raw.size()));
        for (const diff::File &file : s.parsed.files) {
            std::vector<size_t> some, every;
            for (size_t l = file.firstLine; l < file.firstLine + file.lineCount; ++l) {
                const auto kind = s.parsed.lines[l].kind;
                if (kind == diff::LineKind::Added || kind == diff::LineKind::Removed) {
                    every.push_back(l);
                    if (some.empty())
                        some.push_back(l);
                }
            }
            QVERIFY(diff::buildLinePatch(raw, file, some, true).empty());
            const std::string whole = diff::buildLinePatch(raw, file, every, true);
            QVERIFY(!whole.empty());
            QVERIFY(whole == diff::buildPatch(raw, file, {0}));
        }
    }

    void aFileWithoutAFinalNewlineStaysConsistent()
    {
        TestRepo repo;
        repo.write("f.txt", "1\n2\n3\n4\n5\n6\n7\n8\n9"); // no final newline
        repo.commitAll("c");
        repo.write("f.txt", "1\nTWO\n3\n4\n5\n6\n7\n8\n9\n10\n"); // line 2 changed, newline and a line added
        GitCli git(repo.path());
        const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
        const std::string raw(s.raw.constData(), size_t(s.raw.size()));
        const QList<QByteArray> lines = s.raw.split('\n');
        auto find = [&](const QByteArray &text) {
            for (int l = 0; l < lines.size(); ++l) {
                if (lines[l] == text)
                    return size_t(l);
            }
            return SIZE_MAX;
        };
        const size_t removed = find("-2");
        const size_t added = find("+TWO");
        const size_t ten = find("+10");
        QVERIFY(removed != SIZE_MAX && added != SIZE_MAX && ten != SIZE_MAX);

        // Staging line 2's change leaves the end of the file alone, without its newline.
        const std::string patch = diff::buildLinePatch(raw, s.parsed.files[0], {removed, added}, false);
        const auto result = git.applyToIndex(QByteArray::fromStdString(patch), GitPatchDirection::Apply);
        QVERIFY2(result, qPrintable(result ? "" : result.error().stderrText + "\n" + QString::fromStdString(patch)));
        QCOMPARE(repo.git({"show", ":f.txt"}), QByteArray("1\nTWO\n3\n4\n5\n6\n7\n8\n9"));

        // Adding line 10 alone would put it after a line that has no end: refused, not guessed.
        const Split s2 = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
        const std::string raw2(s2.raw.constData(), size_t(s2.raw.size()));
        size_t ten2 = SIZE_MAX;
        const QList<QByteArray> lines2 = s2.raw.split('\n');
        for (int l = 0; l < lines2.size(); ++l) {
            if (lines2[l] == "+10")
                ten2 = size_t(l);
        }
        QVERIFY(ten2 != SIZE_MAX);
        QVERIFY(diff::buildLinePatch(raw2, s2.parsed.files[0], {ten2}, false).empty());

        // Taking all of that last change is fine.
        std::vector<size_t> every;
        for (size_t l = 0; l < s2.parsed.lines.size(); ++l) {
            const auto kind = s2.parsed.lines[l].kind;
            if (kind == diff::LineKind::Added || kind == diff::LineKind::Removed)
                every.push_back(l);
        }
        const auto result2 = git.applyToIndex(
            QByteArray::fromStdString(diff::buildLinePatch(raw2, s2.parsed.files[0], every, false)), GitPatchDirection::Apply);
        QVERIFY(result2);
        QCOMPARE(repo.git({"show", ":f.txt"}), QByteArray("1\nTWO\n3\n4\n5\n6\n7\n8\n9\n10\n"));
    }

    void crlfLinesSurvive()
    {
        TestRepo repo;
        repo.write("f.txt", "a\r\nb\r\nc\r\n");
        repo.commitAll("c");
        repo.write("f.txt", "a\r\nB\r\nc\r\nd\r\n");
        GitCli git(repo.path());
        const Split s = split(git.diff({"f.txt"}, GitDiffSide::Unstaged).value());
        const std::string raw(s.raw.constData(), size_t(s.raw.size()));
        size_t added = SIZE_MAX;
        const QList<QByteArray> lines = s.raw.split('\n');
        for (int l = 0; l < lines.size(); ++l) {
            if (lines[l] == "+d\r")
                added = size_t(l);
        }
        QVERIFY(added != SIZE_MAX);
        const auto result = git.applyToIndex(
            QByteArray::fromStdString(diff::buildLinePatch(raw, s.parsed.files[0], {added}, false)), GitPatchDirection::Apply);
        QVERIFY2(result, qPrintable(result ? "" : result.error().stderrText));
        QCOMPARE(repo.git({"show", ":f.txt"}), QByteArray("a\r\nb\r\nc\r\nd\r\n"));
    }

    void linesOfARenamedFileCanBeStaged()
    {
        TestRepo repo;
        QByteArray text;
        for (int i = 0; i < 20; ++i)
            text += "line " + QByteArray::number(i) + "\n";
        repo.write("old.txt", text);
        repo.commitAll("c");
        repo.git({"mv", "old.txt", "new.txt"});
        repo.write("new.txt", text + "tail\n");
        repo.git({"add", "-A"});
        repo.write("new.txt", text + "tail\nmore\n");
        GitCli git(repo.path());
        // Unstage just "tail": the rename stays staged, "tail" goes back to the working tree.
        const Split s = split(git.diff({"old.txt", "new.txt"}, GitDiffSide::Staged).value());
        QCOMPARE(s.parsed.files[0].status, diff::FileStatus::Renamed);
        const std::string raw(s.raw.constData(), size_t(s.raw.size()));
        size_t added = SIZE_MAX;
        const QList<QByteArray> lines = s.raw.split('\n');
        for (int l = 0; l < lines.size(); ++l) {
            if (lines[l] == "+tail")
                added = size_t(l);
        }
        QVERIFY(added != SIZE_MAX);
        const auto result = git.applyToIndex(
            QByteArray::fromStdString(diff::buildLinePatch(raw, s.parsed.files[0], {added}, true)), GitPatchDirection::Reverse);
        QVERIFY2(result, qPrintable(result ? "" : result.error().stderrText));
        QCOMPARE(repo.git({"show", ":new.txt"}), text);
    }
};

QTEST_APPLESS_MAIN(tst_Patch)
#include "tst_Patch.moc"
