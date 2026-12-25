#include "SelectionSet.h"

#include <QtTest>

#include <random>

namespace {
Selection sel(size_t anchor, size_t head) { return Selection{anchor, head, std::nullopt}; }
} // namespace

class tst_SelectionSet : public QObject
{
    Q_OBJECT

private slots:
    void startsAsOneCaretAtTheStart()
    {
        SelectionSet set;
        QCOMPARE(set.size(), size_t(1));
        QVERIFY(set.isSingle());
        QCOMPARE(set.primary().head, size_t(0));
        QVERIFY(set.primary().empty());
        QVERIFY(!set.hasRange());
        SelectionSet fromEmpty(std::vector<Selection>{}, 3);
        QCOMPARE(fromEmpty.size(), size_t(1));
    }

    void selectionDirection()
    {
        const Selection forward = sel(2, 5);
        const Selection backward = sel(5, 2);
        QCOMPARE(forward.start(), size_t(2));
        QCOMPARE(forward.end(), size_t(5));
        QVERIFY(!forward.reversed());
        QCOMPARE(backward.start(), size_t(2));
        QCOMPARE(backward.end(), size_t(5));
        QVERIFY(backward.reversed());
        QVERIFY(sel(3, 3).empty());
    }

    void sortsAndKeepsThePrimary()
    {
        SelectionSet set({sel(10, 10), sel(2, 4), sel(6, 6)}, 0); // the caret at 10 is primary
        QCOMPARE(set.size(), size_t(3));
        QCOMPARE(set[0].start(), size_t(2));
        QCOMPARE(set[1].start(), size_t(6));
        QCOMPARE(set[2].start(), size_t(10));
        QCOMPARE(set.primaryIndex(), size_t(2));
        QCOMPARE(set.primary().head, size_t(10));
    }

    void overlappingSelectionsMerge()
    {
        SelectionSet set({sel(1, 5), sel(3, 8)}, 1);
        QCOMPARE(set.size(), size_t(1));
        QCOMPARE(set[0].start(), size_t(1));
        QCOMPARE(set[0].end(), size_t(8));
        QCOMPARE(set.primaryIndex(), size_t(0));
    }

    void touchingRangesStaySeparateButCaretsAreAbsorbed()
    {
        SelectionSet touching({sel(1, 3), sel(3, 6)}, 0);
        QCOMPARE(touching.size(), size_t(2));
        SelectionSet caretAtEdge({sel(1, 3), sel(3, 3)}, 0);
        QCOMPARE(caretAtEdge.size(), size_t(1));
        SelectionSet caretAtStart({sel(3, 3), sel(3, 6)}, 0);
        QCOMPARE(caretAtStart.size(), size_t(1));
        SelectionSet caretInside({sel(1, 9), sel(4, 4)}, 0);
        QCOMPARE(caretInside.size(), size_t(1));
        QCOMPARE(caretInside[0].end(), size_t(9));
        SelectionSet twoCarets({sel(4, 4), sel(4, 4)}, 1);
        QCOMPARE(twoCarets.size(), size_t(1));
        QCOMPARE(twoCarets.primaryIndex(), size_t(0));
    }

    void mergedSelectionTakesThePrimarysDirection()
    {
        SelectionSet backwardPrimary({sel(1, 4), sel(8, 3)}, 1);
        QCOMPARE(backwardPrimary.size(), size_t(1));
        QVERIFY(backwardPrimary[0].reversed());
        QCOMPARE(backwardPrimary[0].start(), size_t(1));
        QCOMPARE(backwardPrimary[0].end(), size_t(8));
        SelectionSet forwardPrimary({sel(1, 4), sel(8, 3)}, 0);
        QVERIFY(!forwardPrimary[0].reversed());
    }

    void addMakesItPrimaryByDefault()
    {
        SelectionSet set(sel(0, 0));
        set.add(sel(5, 7));
        QCOMPARE(set.size(), size_t(2));
        QCOMPARE(set.primary().start(), size_t(5));
        set.add(sel(9, 9), false);
        QCOMPARE(set.size(), size_t(3));
        QCOMPARE(set.primary().start(), size_t(5));
        set.add(sel(6, 12)); // swallows the 5..7 and 9 ones
        QCOMPARE(set.size(), size_t(2));
        QCOMPARE(set.primary().start(), size_t(5));
        QCOMPARE(set.primary().end(), size_t(12));
    }

    void keepOnlyPrimary()
    {
        SelectionSet set({sel(1, 1), sel(5, 5), sel(9, 9)}, 1);
        set.keepOnlyPrimary();
        QVERIFY(set.isSingle());
        QCOMPARE(set.primary().head, size_t(5));
    }

    void goalColumnSurvivesOnlyUntouched()
    {
        Selection a = sel(2, 2);
        a.goalColumn = 7;
        SelectionSet set({a, sel(9, 9)}, 0);
        QCOMPARE(set[0].goalColumn.value_or(99), size_t(7));
        // Absorbing another caret into a range drops a goal that no longer describes it.
        SelectionSet merged({a, sel(0, 5)}, 0);
        QVERIFY(!merged[0].goalColumn.has_value());
    }

    void firstEndingAtOrAfterFindsTheRightOne()
    {
        SelectionSet set({sel(2, 4), sel(8, 8), sel(12, 15)}, 0);
        QCOMPARE(set.firstEndingAtOrAfter(0), size_t(0));
        QCOMPARE(set.firstEndingAtOrAfter(4), size_t(0));
        QCOMPARE(set.firstEndingAtOrAfter(5), size_t(1));
        QCOMPARE(set.firstEndingAtOrAfter(8), size_t(1));
        QCOMPARE(set.firstEndingAtOrAfter(9), size_t(2));
        QCOMPARE(set.firstEndingAtOrAfter(16), size_t(3));
    }

    void clampPullsOffsetsIntoTheText()
    {
        SelectionSet set({sel(2, 50), sel(60, 70)}, 1);
        set.clamp(10, [](size_t o) { return o; });
        // 2..10, and the second one became a caret at 10, which the first one absorbs.
        QCOMPARE(set.size(), size_t(1));
        QCOMPARE(set[0].start(), size_t(2));
        QCOMPARE(set[0].end(), size_t(10));
        // The fix-up runs on every offset.
        SelectionSet snapped(sel(3, 7));
        snapped.clamp(10, [](size_t o) { return o - o % 2; });
        QCOMPARE(snapped[0].anchor, size_t(2));
        QCOMPARE(snapped[0].head, size_t(6));
    }

    void fuzzNormalisedInvariants()
    {
        for (unsigned seed = 1; seed <= 300; ++seed) {
            std::mt19937 rng(seed);
            std::vector<Selection> items;
            const size_t n = 1 + rng() % 8;
            for (size_t i = 0; i < n; ++i)
                items.push_back(sel(rng() % 30, rng() % 30));
            const size_t primary = rng() % n;
            const size_t primaryStart = items[primary].start();
            SelectionSet set(items, primary);
            QVERIFY(set.size() >= 1);
            QVERIFY(set.primaryIndex() < set.size());
            for (size_t i = 0; i + 1 < set.size(); ++i) {
                QVERIFY2(set[i].end() <= set[i + 1].start(), "overlap");
                QVERIFY2(set[i].end() < set[i + 1].start() || (!set[i].empty() && !set[i + 1].empty()), "caret not absorbed");
            }
            // The primary selection still covers where the primary one was.
            QVERIFY(set.primary().start() <= primaryStart && primaryStart <= set.primary().end());
        }
    }
};

QTEST_APPLESS_MAIN(tst_SelectionSet)
#include "tst_SelectionSet.moc"
