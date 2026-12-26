#include "LatestWorker.h"
#include "LineDiff.h"
#include "Rope.h"

#include <QtTest>

#include <atomic>
#include <condition_variable>
#include <random>

using namespace diff;

namespace {

std::vector<uint64_t> hashesOf(const std::string &text)
{
    return lineHashes(Rope(text));
}

// Applies hunks to `before`, taking the new lines from `after`. Must give `after` back.
std::vector<uint64_t> apply(const std::vector<uint64_t> &before, const std::vector<uint64_t> &after,
                            const std::vector<Hunk> &hunks)
{
    std::vector<uint64_t> out;
    size_t oldPos = 0;
    for (const Hunk &h : hunks) {
        while (oldPos < h.oldStart)
            out.push_back(before[oldPos++]);
        oldPos += h.oldCount;
        for (size_t i = 0; i < h.newCount; ++i)
            out.push_back(after[h.newStart + i]);
    }
    while (oldPos < before.size())
        out.push_back(before[oldPos++]);
    return out;
}

size_t edits(const std::vector<Hunk> &hunks)
{
    size_t n = 0;
    for (const Hunk &h : hunks)
        n += h.oldCount + h.newCount;
    return n;
}

// The length of the longest common subsequence, by dynamic programming.
size_t lcs(const std::vector<uint64_t> &a, const std::vector<uint64_t> &b)
{
    std::vector<std::vector<size_t>> t(a.size() + 1, std::vector<size_t>(b.size() + 1, 0));
    for (size_t i = 1; i <= a.size(); ++i)
        for (size_t j = 1; j <= b.size(); ++j)
            t[i][j] = a[i - 1] == b[j - 1] ? t[i - 1][j - 1] + 1 : std::max(t[i - 1][j], t[i][j - 1]);
    return t[a.size()][b.size()];
}

} // namespace

class TstLineDiff : public QObject
{
    Q_OBJECT

private slots:
    void hashesCountLines()
    {
        QCOMPARE(hashesOf("").size(), size_t(1));
        QCOMPARE(hashesOf("a").size(), size_t(1));
        QCOMPARE(hashesOf("a\n").size(), size_t(2));
        QCOMPARE(hashesOf("a\nb\nc").size(), size_t(3));
        QCOMPARE(hashesOf("\n\n").size(), size_t(3));
    }

    void hashesDistinguishLines()
    {
        const auto h = hashesOf("abc\nabd\nabc\n\n");
        QCOMPARE(h[0], h[2]);
        QVERIFY(h[0] != h[1]);
        QVERIFY(h[3] != h[0]);
        QCOMPARE(h[3], h[4 - 1]);
    }

    void hashesAcrossChunks()
    {
        // A rope built from many edits has many chunks; the hashes must not depend on them.
        std::string text;
        Rope rope;
        std::mt19937 rng(7);
        for (int i = 0; i < 300; ++i) {
            const std::string piece = (rng() % 3 == 0) ? "\n" : std::string(1 + rng() % 5, char('a' + rng() % 3));
            const size_t at = rng() % (text.size() + 1);
            text.insert(at, piece);
            rope = rope.inserted(at, piece);
        }
        QCOMPARE(lineHashes(rope), hashesOf(text));
    }

    void identicalHasNoHunks()
    {
        const auto h = hashesOf("a\nb\nc\n");
        QVERIFY(diffLines(h, h).empty());
        QVERIFY(changeMarks({}).empty());
    }

    void singleInsertion()
    {
        const auto hunks = diffLines(hashesOf("a\nc\n"), hashesOf("a\nb\nc\n"));
        QCOMPARE(hunks, (std::vector<Hunk>{{1, 0, 1, 1}}));
        QCOMPARE(changeMarks(hunks), (std::vector<ChangeMark>{{1, 1, ChangeKind::Added}}));
    }

    void singleDeletion()
    {
        const auto hunks = diffLines(hashesOf("a\nb\nc\n"), hashesOf("a\nc\n"));
        QCOMPARE(hunks, (std::vector<Hunk>{{1, 1, 1, 0}}));
        QCOMPARE(changeMarks(hunks), (std::vector<ChangeMark>{{1, 0, ChangeKind::Deleted}}));
    }

    void replacementIsModified()
    {
        const auto hunks = diffLines(hashesOf("a\nb\nc\n"), hashesOf("a\nB\nc\n"));
        QCOMPARE(hunks, (std::vector<Hunk>{{1, 1, 1, 1}}));
        QCOMPARE(changeMarks(hunks), (std::vector<ChangeMark>{{1, 1, ChangeKind::Modified}}));
    }

    void growingReplacement()
    {
        // 1 old line became 3: one modified, two added.
        const auto marks = changeMarks({Hunk{2, 1, 2, 3}});
        QCOMPARE(marks, (std::vector<ChangeMark>{{2, 1, ChangeKind::Modified}, {3, 2, ChangeKind::Added}}));
    }

    void shrinkingReplacement()
    {
        // 3 old lines became 1: one modified, with lines removed below it.
        const auto marks = changeMarks({Hunk{2, 3, 2, 1}});
        QCOMPARE(marks, (std::vector<ChangeMark>{{2, 1, ChangeKind::Modified}, {3, 0, ChangeKind::Deleted}}));
    }

    void deletionAtEnd()
    {
        // "a\nb\n" has 3 lines (the last empty); dropping "b" leaves "a\n", 2 lines.
        const auto hunks = diffLines(hashesOf("a\nb\n"), hashesOf("a\n"));
        const auto marks = changeMarks(hunks);
        QCOMPARE(marks, (std::vector<ChangeMark>{{1, 0, ChangeKind::Deleted}}));
    }

    void emptyToText()
    {
        const auto hunks = diffLines(hashesOf(""), hashesOf("a\nb"));
        QCOMPARE(apply(hashesOf(""), hashesOf("a\nb"), hunks), hashesOf("a\nb"));
        QVERIFY(!hunks.empty());
    }

    void twoSeparateHunks()
    {
        const auto hunks = diffLines(hashesOf("a\nb\nc\nd\ne\n"), hashesOf("a\nB\nc\nd\nE\ne\n"));
        QCOMPARE(hunks.size(), size_t(2));
        QCOMPARE(hunks[0], (Hunk{1, 1, 1, 1}));
        QCOMPARE(hunks[1], (Hunk{4, 0, 4, 1}));
    }

    void fuzzAgainstLcs()
    {
        std::mt19937 rng(12345);
        for (int round = 0; round < 3000; ++round) {
            const size_t alphabet = 2 + rng() % 4;
            std::vector<uint64_t> a(rng() % 14), b;
            for (auto &x : a)
                x = rng() % alphabet;
            b = a;
            const int mutations = int(rng() % 6);
            for (int i = 0; i < mutations; ++i) {
                switch (rng() % 3) {
                case 0:
                    b.insert(b.begin() + long(rng() % (b.size() + 1)), rng() % alphabet);
                    break;
                case 1:
                    if (!b.empty())
                        b.erase(b.begin() + long(rng() % b.size()));
                    break;
                default:
                    if (!b.empty())
                        b[rng() % b.size()] = rng() % alphabet;
                }
            }
            if (rng() % 10 == 0) { // sometimes something unrelated
                b.assign(rng() % 10, 0);
                for (auto &x : b)
                    x = rng() % alphabet;
            }
            const auto hunks = diffLines(a, b);
            QCOMPARE(apply(a, b, hunks), b);
            // Minimal: edits = n + m - 2 * LCS.
            QCOMPARE(edits(hunks), a.size() + b.size() - 2 * lcs(a, b));
            // Ordered, non-touching, non-empty.
            for (size_t i = 0; i < hunks.size(); ++i) {
                QVERIFY(hunks[i].oldCount + hunks[i].newCount > 0);
                if (i > 0) {
                    QVERIFY(hunks[i].oldStart >= hunks[i - 1].oldStart + hunks[i - 1].oldCount);
                    QVERIFY(hunks[i].newStart >= hunks[i - 1].newStart + hunks[i - 1].newCount);
                }
            }
            // Marks: sorted, and the new lines they cover are exactly the changed ones.
            const auto marks = changeMarks(hunks);
            size_t covered = 0, wanted = 0;
            for (const Hunk &h : hunks)
                wanted += h.newCount;
            for (size_t i = 0; i < marks.size(); ++i) {
                covered += marks[i].lineCount;
                if (i > 0)
                    QVERIFY(marks[i].firstLine >= marks[i - 1].firstLine);
            }
            QCOMPARE(covered, wanted);
        }
    }

    void tooDifferentFallsBackToOneHunk()
    {
        std::vector<uint64_t> a, b;
        for (uint64_t i = 0; i < 50; ++i) {
            a.push_back(i);
            b.push_back(1000 + i);
        }
        a.insert(a.begin(), 7777);
        b.insert(b.begin(), 7777);
        a.push_back(8888);
        b.push_back(8888);
        const auto hunks = diffLines(a, b, 10);
        QCOMPARE(hunks, (std::vector<Hunk>{{1, 50, 1, 50}}));
    }

    void bigFileSmallEditIsFast()
    {
        std::string text;
        for (int i = 0; i < 200000; ++i)
            text += "line number " + std::to_string(i) + "\n";
        std::string edited = text;
        edited.insert(edited.size() / 2, "inserted\n");
        QElapsedTimer timer;
        timer.start();
        const auto hunks = diffLines(hashesOf(text), hashesOf(edited));
        QCOMPARE(hunks.size(), size_t(1));
        QVERIFY2(timer.elapsed() < 2000, "diff of a big file took too long");
    }

    void workerRunsLatestOnly()
    {
        std::mutex mutex;
        std::condition_variable cv;
        bool gateOpen = false;
        std::vector<int> seen;
        std::atomic<int> notified{0};
        {
            LatestWorker<int, int> worker(
                [&](const int &in) {
                    std::unique_lock<std::mutex> lock(mutex);
                    cv.wait(lock, [&] { return gateOpen || in != 1; });
                    seen.push_back(in);
                    return in * 10;
                },
                [&] { ++notified; });
            worker.submit(1); // starts, then blocks on the gate
            QTest::qWait(50);
            worker.submit(2); // replaced by 3
            worker.submit(3);
            {
                std::lock_guard<std::mutex> lock(mutex);
                gateOpen = true;
            }
            cv.notify_all();
            QTRY_COMPARE(notified.load(), 2);
            const auto result = worker.take();
            QVERIFY(result.has_value());
            QCOMPARE(*result, 30);
            QVERIFY(!worker.take().has_value());
        }
        QCOMPARE(seen, (std::vector<int>{1, 3}));
    }

    void workerDestructsWhileIdle()
    {
        LatestWorker<int, int> worker([](const int &in) { return in; }, nullptr);
        QVERIFY(!worker.take().has_value());
    }
};

QTEST_APPLESS_MAIN(TstLineDiff)
#include "tst_LineDiff.moc"
