#include "Rope.h"

#include <QString>
#include <QtTest>

#include <atomic>
#include <cmath>
#include <random>
#include <thread>
#include <vector>
#include <string>

namespace {

bool continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

// Random valid UTF-8: ASCII, newlines, and 2, 3 and 4-byte characters.
std::string randomText(std::mt19937 &rng, size_t chars)
{
    static const char *const pieces[] = {"a", "b", "z", " ", "\n", "\n", "\r", "{", "\xC3\xA9",
                                         "\xE6\x97\xA5", "\xF0\x9F\x98\x80", "\xE2\x9C\x93"};
    std::string out;
    for (size_t i = 0; i < chars; ++i)
        out += pieces[rng() % std::size(pieces)];
    return out;
}

// Moves down to the nearest character boundary of a reference string.
size_t snapToBoundary(const std::string &s, size_t offset)
{
    while (offset > 0 && offset < s.size() && continuation(s[offset]))
        --offset;
    return offset;
}

// The slow, obviously right versions of everything Rope answers.
size_t refLineCount(const std::string &s) { return std::count(s.begin(), s.end(), '\n') + 1; }

size_t refLineStart(const std::string &s, size_t line)
{
    size_t pos = 0;
    for (; line > 0; --line)
        pos = s.find('\n', pos) + 1;
    return pos;
}

size_t refLineEnd(const std::string &s, size_t line)
{
    const size_t end = s.find('\n', refLineStart(s, line));
    return end == std::string::npos ? s.size() : end;
}

size_t refLineOf(const std::string &s, size_t offset)
{
    return std::count(s.begin(), s.begin() + offset, '\n');
}

size_t refUtf16(const std::string &s, size_t from, size_t to)
{
    return QString::fromUtf8(s.data() + from, static_cast<qsizetype>(to - from)).size();
}

QString describe(const std::string &what, unsigned seed, int step)
{
    return QStringLiteral("%1 (seed %2, step %3)")
        .arg(QString::fromStdString(what)).arg(seed).arg(step);
}

} // namespace

class tst_Rope : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { Rope::resetChunkSizes(); }

    void emptyRope()
    {
        const Rope rope;
        QCOMPARE(rope.size(), size_t(0));
        QVERIFY(rope.empty());
        QCOMPARE(rope.lineCount(), size_t(1));
        QCOMPARE(rope.lineStart(0), size_t(0));
        QCOMPARE(rope.lineEnd(0), size_t(0));
        QCOMPARE(rope.lineOfOffset(0), size_t(0));
        QCOMPARE(rope.toString(), std::string());
        QCOMPARE(rope.height(), -1);
        QVERIFY(rope.isCharBoundary(0));
        QVERIFY(rope.checkInvariants());
        QVERIFY_EXCEPTION_THROWN(rope.byteAt(0), std::out_of_range);
        QVERIFY_EXCEPTION_THROWN(rope.lineStart(1), std::out_of_range);
    }

    void linesAndTrailingNewline()
    {
        const Rope rope("one\ntwo\n\nfour\n");
        QCOMPARE(rope.lineCount(), size_t(5));
        QCOMPARE(rope.lineStart(0), size_t(0));
        QCOMPARE(rope.lineEnd(0), size_t(3));
        QCOMPARE(rope.lineStart(1), size_t(4));
        QCOMPARE(rope.lineEnd(1), size_t(7));
        QCOMPARE(rope.lineStart(2), size_t(8));
        QCOMPARE(rope.lineEnd(2), size_t(8)); // empty line
        QCOMPARE(rope.lineStart(3), size_t(9));
        QCOMPARE(rope.lineEnd(3), size_t(13));
        QCOMPARE(rope.lineStart(4), size_t(14)); // the empty line after the last '\n'
        QCOMPARE(rope.lineEnd(4), size_t(14));
        QCOMPARE(rope.lineOfOffset(3), size_t(0)); // on the '\n' itself
        QCOMPARE(rope.lineOfOffset(4), size_t(1));
        QCOMPARE(rope.lineOfOffset(14), size_t(4));
        QVERIFY_EXCEPTION_THROWN(rope.lineStart(5), std::out_of_range);
        QVERIFY_EXCEPTION_THROWN(rope.lineOfOffset(15), std::out_of_range);
    }

    void utf8Boundaries()
    {
        const Rope rope("a\xC3\xA9\xE6\x97\xA5\xF0\x9F\x98\x80z"); // a é 日 😀 z
        QVERIFY(rope.isCharBoundary(0));
        QVERIFY(rope.isCharBoundary(1));
        QVERIFY(!rope.isCharBoundary(2));
        QVERIFY(rope.isCharBoundary(3));
        QVERIFY(!rope.isCharBoundary(4));
        QVERIFY(!rope.isCharBoundary(5));
        QVERIFY(rope.isCharBoundary(6));
        QVERIFY(!rope.isCharBoundary(7));
        QVERIFY(rope.isCharBoundary(10));
        QVERIFY(rope.isCharBoundary(rope.size()));
        QVERIFY(!rope.isCharBoundary(rope.size() + 1));
        QCOMPARE(rope.prevCharBoundary(10), size_t(6));
        QCOMPARE(rope.prevCharBoundary(6), size_t(3));
        QCOMPARE(rope.prevCharBoundary(1), size_t(0));
        QCOMPARE(rope.nextCharBoundary(1), size_t(3));
        QCOMPARE(rope.nextCharBoundary(6), size_t(10));
        QCOMPARE(rope.nextCharBoundary(10), size_t(11));
        QVERIFY_EXCEPTION_THROWN(rope.nextCharBoundary(11), std::out_of_range);
        QVERIFY_EXCEPTION_THROWN(rope.prevCharBoundary(0), std::out_of_range);
    }

    void editsInsideACharacterAreRejected()
    {
        const Rope rope("a\xC3\xA9z");
        QVERIFY_EXCEPTION_THROWN(rope.inserted(2, "x"), std::invalid_argument);
        QVERIFY_EXCEPTION_THROWN(rope.erased(0, 2), std::invalid_argument);
        QVERIFY_EXCEPTION_THROWN(rope.erased(2, 1), std::invalid_argument);
        QVERIFY_EXCEPTION_THROWN(rope.erased(0, 99), std::out_of_range);
        QVERIFY_EXCEPTION_THROWN(rope.inserted(99, "x"), std::out_of_range);
        QCOMPARE(rope.toString(), std::string("a\xC3\xA9z"));
    }

    void utf16Counting()
    {
        const std::string s = "a\xC3\xA9\xE6\x97\xA5\xF0\x9F\x98\x80z";
        const Rope rope(s);
        QCOMPARE(rope.utf16Distance(0, rope.size()), size_t(6)); // a é 日 + pair + z
        QCOMPARE(rope.utf16Distance(6, 10), size_t(2));          // the emoji is two units
        QCOMPARE(rope.advanceUtf16(0, 0, rope.size()), size_t(0));
        QCOMPARE(rope.advanceUtf16(0, 1, rope.size()), size_t(1));
        QCOMPARE(rope.advanceUtf16(0, 3, rope.size()), size_t(6));
        QCOMPARE(rope.advanceUtf16(0, 4, rope.size()), size_t(6)); // inside the pair: before it
        QCOMPARE(rope.advanceUtf16(0, 5, rope.size()), size_t(10));
        QCOMPARE(rope.advanceUtf16(0, 99, rope.size()), size_t(rope.size()));
        QCOMPARE(rope.advanceUtf16(0, 99, 3), size_t(3)); // limit wins
    }

    void sharesStructureAndSnapshotsStayPut()
    {
        Rope a(std::string(100000, 'x'));
        const Rope snapshot = a;
        Rope b = a.inserted(50000, "HELLO");
        QCOMPARE(a.size(), size_t(100000));
        QCOMPARE(b.size(), size_t(100005));
        QCOMPARE(snapshot.substr(49998, 10), std::string(10, 'x'));
        QCOMPARE(b.substr(49998, 10), std::string("xxHELLOxxx"));
        QVERIFY(a.checkInvariants());
        QVERIFY(b.checkInvariants());
    }

    void bigTextBuildsABalancedTree()
    {
        const Rope rope(std::string(10 * 1024 * 1024, 'q'));
        std::string problem;
        QVERIFY2(rope.checkInvariants(&problem), problem.c_str());
        QCOMPARE(rope.size(), size_t(10 * 1024 * 1024));
        QCOMPARE(rope.chunkCount(), size_t(10 * 1024)); // 1024-byte chunks
        QVERIFY(rope.height() <= 14);
    }

    void appendingForeverStaysBalanced()
    {
        // Typing at the end of a file, the worst case for a naive tree.
        Rope rope;
        for (int i = 0; i < 200000; ++i)
            rope = rope.inserted(rope.size(), "x");
        std::string problem;
        QVERIFY2(rope.checkInvariants(&problem), problem.c_str());
        QCOMPARE(rope.size(), size_t(200000));
        QVERIFY2(rope.height() <= 14, qPrintable(QString::number(rope.height())));
        // Chunks fill up before a new one starts.
        QVERIFY2(rope.chunkCount() <= 200000 / 1024 + 2, qPrintable(QString::number(rope.chunkCount())));
    }

    void prependingForeverStaysBalanced()
    {
        Rope rope;
        for (int i = 0; i < 100000; ++i)
            rope = rope.inserted(0, "y");
        std::string problem;
        QVERIFY2(rope.checkInvariants(&problem), problem.c_str());
        QVERIFY(rope.height() <= 14);
    }

    void deletingEverythingLeavesAnEmptyRope()
    {
        Rope rope(std::string(50000, 'z'));
        rope = rope.erased(0, rope.size());
        QVERIFY(rope.empty());
        QCOMPARE(rope.height(), -1);
        QVERIFY(rope.checkInvariants());
    }

    void chunksAreValidUtf8EvenWhenCutSmall()
    {
        Rope::setChunkSizesForTesting(5, 9);
        std::mt19937 rng(7);
        const std::string text = randomText(rng, 3000);
        const Rope rope(text);
        QVERIFY(rope.checkInvariants());
        size_t position = 0;
        rope.forEachChunk(0, rope.size(), [&](std::string_view piece) {
            if (position > 0)
                QVERIFY(!continuation(piece.front())); // never starts mid-character
            position += piece.size();
        });
        QCOMPARE(position, text.size());
    }

    void fuzzAgainstAString_data()
    {
        QTest::addColumn<int>("target");
        QTest::addColumn<int>("max");
        QTest::addColumn<int>("seeds");
        QTest::addColumn<int>("steps");
        QTest::addColumn<int>("maxInsertChars");
        // Tiny chunks make every edit cross chunk and tree-level boundaries.
        QTest::newRow("tiny chunks") << 5 << 9 << 60 << 600 << 12;
        QTest::newRow("small chunks") << 16 << 40 << 40 << 600 << 60;
        QTest::newRow("default chunks, long inserts") << 1024 << 2048 << 12 << 400 << 3000;
    }

    void fuzzAgainstAString()
    {
        QFETCH(int, target);
        QFETCH(int, max);
        QFETCH(int, seeds);
        QFETCH(int, steps);
        QFETCH(int, maxInsertChars);
        Rope::setChunkSizesForTesting(size_t(target), size_t(max));

        for (int seedIndex = 1; seedIndex <= seeds; ++seedIndex) {
            const unsigned seed = unsigned(seedIndex);
            std::mt19937 rng(seed);
            std::string reference = randomText(rng, rng() % 200);
            Rope rope(reference);
            std::vector<std::pair<Rope, std::string>> kept; // old versions must never change

            for (int step = 0; step < steps; ++step) {
                // Pick an operation.
                const unsigned kind = rng() % 10;
                size_t offset = snapToBoundary(reference, rng() % (reference.size() + 1));
                size_t length = 0;
                if (kind >= 4 && !reference.empty()) { // erase or replace
                    const size_t want = rng() % 3 == 0 ? rng() % (reference.size() + 1) : rng() % 20;
                    const size_t end = snapToBoundary(reference, std::min(reference.size(), offset + want));
                    length = end - offset;
                }
                std::string text;
                if (kind < 8)
                    text = randomText(rng, rng() % (size_t(maxInsertChars) + 1));
                if (kind == 9 && !reference.empty()) { // wipe most of it now and then
                    offset = 0;
                    length = reference.size();
                }

                if (rng() % 25 == 0)
                    kept.emplace_back(rope, reference);

                rope = rope.replaced(offset, length, text);
                reference.replace(offset, length, text);

                std::string problem;
                QVERIFY2(rope.checkInvariants(&problem), qPrintable(describe(problem, seed, step)));
                QVERIFY2(rope.toString() == reference, qPrintable(describe("text differs", seed, step)));
                QCOMPARE(rope.size(), reference.size());
                QCOMPARE(rope.lineCount(), refLineCount(reference));

                // A rope this big must also be shallow.
                QVERIFY2(rope.height() <= 2 * int(std::log2(double(rope.chunkCount() + 1))) + 2,
                         qPrintable(describe("tree too tall", seed, step)));

                // Spot-check every query against the slow version.
                for (int probe = 0; probe < 6; ++probe) {
                    const size_t line = rng() % refLineCount(reference);
                    QVERIFY2(rope.lineStart(line) == refLineStart(reference, line),
                             qPrintable(describe("lineStart", seed, step)));
                    QVERIFY2(rope.lineEnd(line) == refLineEnd(reference, line),
                             qPrintable(describe("lineEnd", seed, step)));

                    const size_t where = rng() % (reference.size() + 1);
                    QVERIFY2(rope.lineOfOffset(where) == refLineOf(reference, where),
                             qPrintable(describe("lineOfOffset", seed, step)));
                    const bool boundary = where == 0 || where == reference.size() || !continuation(reference[where]);
                    QVERIFY2(rope.isCharBoundary(where) == boundary,
                             qPrintable(describe("isCharBoundary", seed, step)));
                    if (!reference.empty() && where < reference.size()) {
                        QVERIFY2(rope.byteAt(where) == reference[where],
                                 qPrintable(describe("byteAt", seed, step)));
                        size_t next = where + 1;
                        while (next < reference.size() && continuation(reference[next]))
                            ++next;
                        QVERIFY2(rope.nextCharBoundary(where) == next,
                                 qPrintable(describe("nextCharBoundary", seed, step)));
                    }
                    if (where > 0) {
                        size_t prev = where - 1;
                        while (prev > 0 && continuation(reference[prev]))
                            --prev;
                        QVERIFY2(rope.prevCharBoundary(where) == prev,
                                 qPrintable(describe("prevCharBoundary", seed, step)));
                    }

                    const size_t from = snapToBoundary(reference, rng() % (reference.size() + 1));
                    const size_t to = snapToBoundary(reference, from + rng() % (reference.size() - from + 1));
                    QVERIFY2(rope.substr(from, to - from) == reference.substr(from, to - from),
                             qPrintable(describe("substr", seed, step)));
                    QVERIFY2(rope.utf16Distance(from, to) == refUtf16(reference, from, to),
                             qPrintable(describe("utf16Distance", seed, step)));

                    // advanceUtf16 and utf16Distance must agree with each other.
                    const size_t units = rng() % (refUtf16(reference, from, to) + 2);
                    const size_t reached = rope.advanceUtf16(from, units, to);
                    QVERIFY2(reached >= from && reached <= to && rope.isCharBoundary(reached),
                             qPrintable(describe("advanceUtf16 range", seed, step)));
                    QVERIFY2(rope.utf16Distance(from, reached) <= units,
                             qPrintable(describe("advanceUtf16 too far", seed, step)));
                    QVERIFY2(reached == to
                                 || rope.utf16Distance(from, rope.nextCharBoundary(reached)) > units,
                             qPrintable(describe("advanceUtf16 too short", seed, step)));
                }
            }

            for (const auto &[oldRope, oldText] : kept) {
                QVERIFY2(oldRope.toString() == oldText, qPrintable(describe("an old version changed", seed, -1)));
                QVERIFY(oldRope.checkInvariants());
            }
        }
    }

    void snapshotsCanBeReadWhileTheOriginalIsEdited()
    {
        Rope rope(std::string(300000, 'a'));
        const Rope snapshot = rope;
        std::atomic<bool> stop{false};
        std::atomic<bool> ok{true};
        std::thread reader([&] {
            while (!stop) {
                if (snapshot.substr(1000, 5000) != std::string(5000, 'a') || snapshot.size() != 300000)
                    ok = false;
            }
        });
        for (int i = 0; i < 20000; ++i)
            rope = rope.inserted((i * 7919) % rope.size(), "b");
        stop = true;
        reader.join();
        QVERIFY(ok);
    }
};

QTEST_APPLESS_MAIN(tst_Rope)
#include "tst_Rope.moc"
