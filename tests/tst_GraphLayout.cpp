#include "GraphLayout.h"

#include <QtTest>

#include <map>
#include <random>
#include <set>

using graph::Edge;
using graph::Layout;
using graph::Node;
using graph::Row;

namespace {

using Lines = std::set<std::pair<int, int>>; // lane, color

Lines topLines(const Row &row)
{
    Lines lines;
    for (const Edge &e : row.edges) {
        if (e.kind != Edge::Kind::Down)
            lines.insert({e.lane, e.color});
    }
    return lines;
}

Lines bottomLines(const Row &row)
{
    Lines lines;
    for (const Edge &e : row.edges) {
        if (e.kind != Edge::Kind::Up)
            lines.insert({e.lane, e.color});
    }
    return lines;
}

int count(const Row &row, Edge::Kind kind)
{
    int n = 0;
    for (const Edge &e : row.edges)
        n += e.kind == kind ? 1 : 0;
    return n;
}

} // namespace

class tst_GraphLayout : public QObject
{
    Q_OBJECT

private slots:
    void aStraightHistoryStaysInOneLane()
    {
        Layout layout;
        layout.append({"c", {"b"}});
        layout.append({"b", {"a"}});
        layout.append({"a", {}});
        for (const Row &row : layout.rows()) {
            QCOMPARE(row.lane, 0);
            QCOMPARE(row.width, 1);
        }
        QCOMPARE(count(layout.rows()[0], Edge::Kind::Up), 0);
        QCOMPARE(count(layout.rows()[0], Edge::Kind::Down), 1);
        QCOMPARE(count(layout.rows()[1], Edge::Kind::Up), 1);
        QCOMPARE(count(layout.rows()[2], Edge::Kind::Down), 0); // the first commit ends the line
        QCOMPARE(layout.maxWidth(), 1);
    }

    void aBranchAndItsMergeUseTwoLanes()
    {
        //   m  (merge of f and b)
        //   |\.
        //   f |   (feature)
        //   | b   (main)
        //   |/
        //   a
        Layout layout;
        layout.append({"m", {"b", "f"}});
        layout.append({"f", {"a"}});
        layout.append({"b", {"a"}});
        layout.append({"a", {}});
        const auto &rows = layout.rows();
        QVERIFY(rows[0].merge);
        QCOMPARE(rows[0].lane, 0);
        QCOMPARE(count(rows[0], Edge::Kind::Down), 2); // to b in lane 0 and to f in lane 1
        QCOMPARE(rows[1].lane, 1);                     // f is on the second lane
        QCOMPARE(rows[2].lane, 0);
        // a is reached by both: it sits in the lane of its first child in order, and the other joins it.
        QCOMPARE(count(rows[3], Edge::Kind::Up), 1);
        QCOMPARE(layout.maxWidth(), 2);
        // Row 1: f continues down in lane 1 while lane 0 (b) goes through.
        QCOMPARE(count(rows[1], Edge::Kind::Through), 1);
    }

    void aLineJoinsAnExistingLaneWhenTheParentIsAlreadyExpected()
    {
        // x and y are both children of p: the second one's line joins the first one's.
        Layout layout;
        layout.append({"x", {"p"}});
        layout.append({"y", {"p"}});
        layout.append({"p", {}});
        const auto &rows = layout.rows();
        QCOMPARE(rows[0].lane, 0);
        QCOMPARE(rows[1].lane, 1);
        QCOMPARE(count(rows[1], Edge::Kind::Down), 1);
        QCOMPARE(rows[1].edges.back().lane, 0); // y's line goes to p's lane, 0
        QCOMPARE(count(rows[2], Edge::Kind::Up), 1);
        QCOMPARE(rows[2].lane, 0);
    }

    void aFreedLaneIsUsedAgain()
    {
        Layout layout;
        layout.append({"x", {"p"}});
        layout.append({"y", {"p"}}); // lane 1, then joins lane 0
        layout.append({"p", {}});
        layout.append({"z", {"q"}}); // a new tip takes the lowest free lane
        QCOMPARE(layout.rows().back().lane, 0);
        QCOMPARE(layout.maxWidth(), 2);
    }

    void branchColorsAreKeptDownTheLane()
    {
        Layout layout;
        layout.append({"c", {"b"}});
        layout.append({"b", {"a"}});
        layout.append({"a", {}});
        QCOMPARE(layout.rows()[0].color, layout.rows()[1].color);
        QCOMPARE(layout.rows()[1].color, layout.rows()[2].color);
        layout.append({"t", {"u"}}); // a new tip: another color
        QVERIFY(layout.rows()[3].color != layout.rows()[0].color);
    }

    void pagesCanBeAddedLater()
    {
        // The same rows whether added in one go or after a pause.
        std::vector<Node> nodes = {{"d", {"b", "c"}}, {"c", {"a"}}, {"b", {"a"}}, {"a", {}}};
        Layout whole;
        for (const Node &n : nodes)
            whole.append(n);
        Layout paged;
        paged.append(nodes[0]);
        paged.append(nodes[1]);
        paged.append(nodes[2]);
        paged.append(nodes[3]);
        QCOMPARE(paged.rows().size(), whole.rows().size());
        for (size_t i = 0; i < whole.rows().size(); ++i) {
            QCOMPARE(paged.rows()[i].lane, whole.rows()[i].lane);
            QVERIFY(paged.rows()[i].edges == whole.rows()[i].edges);
        }
    }

    void clearStartsOver()
    {
        Layout layout;
        layout.append({"b", {"a"}});
        layout.clear();
        QCOMPARE(layout.size(), size_t(0));
        QCOMPARE(layout.append({"x", {}}).lane, 0);
        QCOMPARE(layout.maxWidth(), 1);
    }

    void randomHistoriesAreConsistent()
    {
        std::mt19937 rng(2024);
        for (int round = 0; round < 400; ++round) {
            // Commit i can only have parents with a larger index: newest first.
            const int n = 1 + int(rng() % 60);
            std::vector<Node> nodes(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) {
                nodes[size_t(i)].id = "c" + std::to_string(i);
                if (i == n - 1)
                    continue;
                const int parents = (rng() % 4 == 0 && i + 2 < n) ? 2 : 1;
                std::set<int> chosen;
                // Mostly the next commit or one close by, so lanes get reused.
                chosen.insert(i + 1 + int(rng() % std::min(4, n - i - 1)));
                if (parents == 2)
                    chosen.insert(i + 1 + int(rng() % std::min(6, n - i - 1)));
                for (int p : chosen)
                    nodes[size_t(i)].parents.push_back("c" + std::to_string(p));
                if (rng() % 15 == 0)
                    nodes[size_t(i)].parents.clear(); // an extra root
            }
            Layout layout;
            for (const Node &node : nodes)
                layout.append(node);
            const auto &rows = layout.rows();
            QCOMPARE(rows.size(), size_t(n));
            for (size_t r = 0; r < rows.size(); ++r) {
                const Row &row = rows[r];
                QVERIFY(row.lane >= 0 && row.width > row.lane);
                QCOMPARE(count(row, Edge::Kind::Down), int(nodes[r].parents.size()));
                // Lines that cross the row sit in different lanes, and not in the dot's.
                std::set<int> through;
                for (const Edge &e : row.edges) {
                    QVERIFY(e.lane >= 0 && e.lane < row.width);
                    if (e.kind == Edge::Kind::Through) {
                        QVERIFY(through.insert(e.lane).second);
                        QVERIFY(e.lane != row.lane);
                    }
                }
                // What leaves the bottom of one row arrives at the top of the next.
                if (r + 1 < rows.size())
                    QVERIFY2(bottomLines(row) == topLines(rows[r + 1]), qPrintable(QString("round %1 row %2").arg(round).arg(r)));
            }
            QVERIFY(layout.maxWidth() >= 1);
        }
    }
};

QTEST_APPLESS_MAIN(tst_GraphLayout)
#include "tst_GraphLayout.moc"
