#include "UnifiedDiff.h"

#include <QtTest>

#include <string>

using diff::unifiedDiff;

namespace {
std::string lines(int from, int to)
{
    std::string s;
    for (int i = from; i <= to; ++i)
        s += "line " + std::to_string(i) + "\n";
    return s;
}
QString q(const std::string &s) { return QString::fromStdString(s); }
}

class tst_UnifiedDiff : public QObject
{
    Q_OBJECT

private slots:
    void identicalTextsSayNothing()
    {
        const auto r = unifiedDiff(lines(1, 5), lines(1, 5), "a", "b");
        QVERIFY(r.identical);
        QVERIFY(r.text.empty());
        QVERIFY(unifiedDiff("", "", "a", "b").identical);
    }
    void oneChangedLineHasContextAroundIt()
    {
        std::string changed = lines(1, 20);
        changed.replace(changed.find("line 10\n"), 8, "line ten\n");
        const auto r = unifiedDiff(lines(1, 20), changed, "On disk", "Yours");
        QVERIFY(!r.identical);
        QCOMPARE(r.removed, size_t(1));
        QCOMPARE(r.added, size_t(1));
        QCOMPARE(q(r.text),
                 QString("--- On disk\n+++ Yours\n@@ -7,7 +7,7 @@\n line 7\n line 8\n line 9\n-line 10\n+line ten\n"
                         " line 11\n line 12\n line 13\n"));
    }
    void nearbyChangesShareABlockAndFarOnesDoNot()
    {
        std::string b = lines(1, 40);
        b.replace(b.find("line 5\n"), 7, "five\n");
        b.replace(b.find("line 8\n"), 7, "eight\n");
        b.replace(b.find("line 35\n"), 8, "thirty-five\n");
        const auto r = unifiedDiff(lines(1, 40), b, "a", "b");
        int blocks = 0;
        for (size_t p = r.text.find("@@ -"); p != std::string::npos; p = r.text.find("@@ -", p + 1))
            ++blocks;
        QCOMPARE(blocks, 2);
        QCOMPARE(r.removed, size_t(3));
        QCOMPARE(r.added, size_t(3));
    }
    void additionsAndDeletionsAtTheEnds()
    {
        const auto add = unifiedDiff(lines(1, 3), lines(1, 5), "a", "b");
        QCOMPARE(q(add.text), QString("--- a\n+++ b\n@@ -1,3 +1,5 @@\n line 1\n line 2\n line 3\n+line 4\n+line 5\n"));
        const auto del = unifiedDiff(lines(1, 5), lines(3, 5), "a", "b");
        QCOMPARE(del.removed, size_t(2));
        QVERIFY(q(del.text).contains("-line 1\n-line 2\n line 3\n"));
        const auto fromEmpty = unifiedDiff("", lines(1, 2), "a", "b");
        QCOMPARE(q(fromEmpty.text), QString("--- a\n+++ b\n@@ -0,0 +1,2 @@\n+line 1\n+line 2\n"));
        const auto toEmpty = unifiedDiff(lines(1, 2), "", "a", "b");
        QCOMPARE(q(toEmpty.text), QString("--- a\n+++ b\n@@ -1,2 +0,0 @@\n-line 1\n-line 2\n"));
    }
    void aMissingFinalNewlineAloneIsReported()
    {
        const auto r = unifiedDiff("a\nb\n", "a\nb", "x", "y");
        QVERIFY(!r.identical);
        QVERIFY(q(r.text).contains("newline at the end"));
        QCOMPARE(r.added, size_t(0));
    }
    void aLastLineChangeWithoutNewlineShowsTheLine()
    {
        const auto r = unifiedDiff("a\nb", "a\nc", "x", "y");
        QVERIFY(q(r.text).contains("-b\n+c\n"));
    }
    void veryLongOutputIsCut()
    {
        std::string a, b;
        for (int i = 0; i < 40; ++i) {
            a += "same " + std::to_string(i) + "\n";
            b += "same " + std::to_string(i) + "\n";
            for (int k = 0; k < 10; ++k) {
                a += "old " + std::to_string(i) + "\n";
                b += "new " + std::to_string(i) + "\n";
            }
            for (int k = 0; k < 10; ++k) { // far enough apart to be separate blocks
                a += "pad\n";
                b += "pad\n";
            }
        }
        const auto r = unifiedDiff(a, b, "a", "b", 3, 200);
        QVERIFY(r.truncated);
        QVERIFY(q(r.text).endsWith("... more differences not shown\n"));
        QVERIFY(!unifiedDiff(a, b, "a", "b", 3, 100000).truncated);
        // One enormous change is cut too, not shown whole.
        std::string big;
        for (int i = 0; i < 5000; ++i)
            big += "x\n";
        const auto one = unifiedDiff("", big, "a", "b", 3, 300);
        QVERIFY(one.truncated);
        QVERIFY(one.text.size() < 2000);
    }
};

QTEST_APPLESS_MAIN(tst_UnifiedDiff)
#include "tst_UnifiedDiff.moc"
