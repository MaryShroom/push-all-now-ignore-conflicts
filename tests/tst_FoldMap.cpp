#include "FoldMap.h"
#include "Rope.h"

#include <QtTest>

#include <random>

namespace {

// The slow, obvious version of what FoldMap answers.
struct Reference {
    size_t lines;
    std::vector<bool> hidden;
    explicit Reference(size_t lineCount, const std::vector<FoldRange> &effective)
        : lines(lineCount), hidden(lineCount, false)
    {
        for (const FoldRange &f : effective)
            for (size_t l = f.header + 1; l <= f.last && l < lineCount; ++l)
                hidden[l] = true;
    }
    std::vector<size_t> shown() const
    {
        std::vector<size_t> out;
        for (size_t l = 0; l < lines; ++l)
            if (!hidden[l])
                out.push_back(l);
        return out;
    }
};

} // namespace

class TstFoldMap : public QObject
{
    Q_OBJECT

private slots:
    void emptyMapIsTheIdentity()
    {
        FoldMap map;
        QVERIFY(map.empty());
        QCOMPARE(map.displayCount(10), size_t(10));
        QCOMPARE(map.displayOfLine(7), size_t(7));
        QCOMPARE(map.lineOfDisplay(7), size_t(7));
        QVERIFY(!map.isHidden(3));
        QCOMPARE(map.moveRows(3, false, 2, 10), size_t(5));
        QCOMPARE(map.moveRows(3, true, 5, 10), size_t(0));
        QCOMPARE(map.moveRows(8, false, 5, 10), size_t(9));
    }

    void oneFold()
    {
        FoldMap map;
        map.set({{2, 5}}); // lines 3..5 are hidden
        QCOMPARE(map.hiddenLines(), size_t(3));
        QCOMPARE(map.displayCount(10), size_t(7));
        QCOMPARE(map.displayOfLine(2), size_t(2));
        QCOMPARE(map.displayOfLine(3), size_t(2)); // hidden: its header's row
        QCOMPARE(map.displayOfLine(5), size_t(2));
        QCOMPARE(map.displayOfLine(6), size_t(3));
        QCOMPARE(map.lineOfDisplay(2), size_t(2));
        QCOMPARE(map.lineOfDisplay(3), size_t(6));
        QCOMPARE(map.lineOfDisplay(6), size_t(9));
        QVERIFY(!map.isHidden(2));
        QVERIFY(map.isHidden(3));
        QVERIFY(map.isHidden(5));
        QVERIFY(!map.isHidden(6));
        QCOMPARE(map.hiddenBy(4)->header, size_t(2));
        QVERIFY(map.startingAt(2) != nullptr);
        QVERIFY(map.startingAt(3) == nullptr);
        // Down from the header goes past the hidden lines.
        QCOMPARE(map.moveRows(2, false, 1, 10), size_t(6));
        QCOMPARE(map.moveRows(6, true, 1, 10), size_t(2));
        QCOMPARE(map.moveRows(9, false, 3, 10), size_t(9));
    }

    void nestedAndOverlappingFoldsAreReduced()
    {
        FoldMap map;
        // 2..9 holds 4..6; 8..12 starts inside it; 9..9 is empty
        map.set({{4, 6}, {2, 9}, {8, 12}, {20, 20}, {30, 31}});
        QCOMPARE(map.folds(), (std::vector<FoldRange>{{2, 9}, {30, 31}}));
        // Same header twice: the bigger one wins.
        map.set({{3, 4}, {3, 8}});
        QCOMPARE(map.folds(), (std::vector<FoldRange>{{3, 8}}));
    }

    void foldAtTheEnd()
    {
        FoldMap map;
        map.set({{7, 9}});
        QCOMPARE(map.displayCount(10), size_t(8));
        QCOMPARE(map.moveRows(7, false, 1, 10), size_t(7)); // nowhere to go
        QCOMPARE(map.lineOfDisplay(7), size_t(7));
    }

    void fuzzAgainstReference()
    {
        std::mt19937 rng(99);
        for (int round = 0; round < 2000; ++round) {
            const size_t lines = 1 + rng() % 40;
            std::vector<FoldRange> input;
            const int count = int(rng() % 8);
            for (int i = 0; i < count; ++i) {
                const size_t header = rng() % lines;
                const size_t last = std::min(lines - 1, header + rng() % 8);
                input.push_back({header, last});
            }
            FoldMap map;
            map.set(input);
            const Reference ref(lines, map.folds());
            const std::vector<size_t> shown = ref.shown();
            QCOMPARE(map.displayCount(lines), shown.size());
            for (size_t row = 0; row < shown.size(); ++row) {
                QCOMPARE(map.lineOfDisplay(row), shown[row]);
                QCOMPARE(map.displayOfLine(shown[row]), row);
            }
            for (size_t line = 0; line < lines; ++line) {
                QCOMPARE(map.isHidden(line), bool(ref.hidden[line]));
                const size_t row = map.displayOfLine(line);
                QVERIFY(row < shown.size());
                // a hidden line has its header's row
                if (ref.hidden[line])
                    QCOMPARE(shown[row], map.hiddenBy(line)->header);
                else
                    QCOMPARE(shown[row], line);
                for (size_t steps : {size_t(1), size_t(3)}) {
                    const size_t down = map.moveRows(line, false, steps, lines);
                    const size_t up = map.moveRows(line, true, steps, lines);
                    QCOMPARE(down, shown[std::min(shown.size() - 1, row + steps)]);
                    QCOMPARE(up, shown[row > steps ? row - steps : 0]);
                }
            }
        }
    }

    void indentationFolds_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QList<int>>("expected"); // header, last, header, last, ...
        using V = QList<int>;
        QTest::newRow("empty") << "" << V{};
        QTest::newRow("flat") << "a\nb\nc\n" << V{};
        QTest::newRow("one block") << "a\n  b\n  c\nd\n" << V{0, 2};
        QTest::newRow("nested") << "a\n  b\n    c\n  d\ne\n" << V{0, 3, 1, 2};
        QTest::newRow("blank lines inside and after")
            << "a\n  b\n\n  c\n\n\nd\n" << V{0, 3};
        QTest::newRow("no newline at the end") << "a\n  b" << V{0, 1};
        QTest::newRow("tabs") << "a\n\tb\n\tc\nd" << V{0, 2};
        QTest::newRow("dedent two levels") << "a\n  b\n    c\nd\n  e\n" << V{0, 2, 1, 2, 3, 4};
        QTest::newRow("only blank is indented") << "a\n   \nb\n" << V{};
        QTest::newRow("crlf") << "a\r\n  b\r\nc\r\n" << V{0, 1};
        QTest::newRow("starts indented") << "  a\n    b\n  c\n" << V{0, 1};
    }
    void indentationFolds()
    {
        QFETCH(QString, text);
        QFETCH(QList<int>, expected);
        const QByteArray utf8 = text.toUtf8();
        const auto folds = foldsByIndentation(Rope(std::string_view(utf8.constData(), size_t(utf8.size()))), 4);
        QList<int> got;
        for (const FoldRange &f : folds)
            got << int(f.header) << int(f.last);
        QCOMPARE(got, expected);
    }

    void indentationFoldsAcrossChunksAndAtScale()
    {
        // Many small edits make a rope of many chunks; the answer must not depend on them.
        std::string text;
        Rope rope;
        std::mt19937 rng(5);
        for (int i = 0; i < 400; ++i) {
            const char *piece = rng() % 3 == 0 ? "\n" : rng() % 2 ? "  " : "x";
            const size_t at = rng() % (text.size() + 1);
            text.insert(at, piece);
            rope = rope.inserted(at, piece);
        }
        QCOMPARE(foldsByIndentation(rope, 4), foldsByIndentation(Rope(text), 4));

        std::string big;
        for (int i = 0; i < 100000; ++i)
            big += (i % 10 == 0 ? "head\n" : "    body\n");
        QElapsedTimer timer;
        timer.start();
        const auto folds = foldsByIndentation(Rope(big), 4);
        QCOMPARE(folds.size(), size_t(10000));
        QVERIFY2(timer.elapsed() < 2000, "folding by indentation took too long");
    }
};

QTEST_APPLESS_MAIN(TstFoldMap)
#include "tst_FoldMap.moc"
