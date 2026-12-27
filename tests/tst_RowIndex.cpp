#include "RowIndex.h"

#include <QtTest>

#include <random>

namespace {

// The slow, obvious version.
struct Reference {
    std::vector<uint32_t> wrap;
    std::vector<bool> hidden;
    size_t firstRow(size_t line) const
    {
        size_t rows = 0;
        for (size_t l = 0; l < line; ++l)
            rows += hidden[l] ? 0 : wrap[l];
        return rows;
    }
    size_t rows() const { return firstRow(wrap.size()); }
    size_t lineOfRow(size_t row, size_t *sub) const
    {
        row = std::min(row, rows() - 1);
        for (size_t l = 0; l < wrap.size(); ++l) {
            if (hidden[l])
                continue;
            if (row < wrap[l]) {
                *sub = row;
                return l;
            }
            row -= wrap[l];
        }
        return 0;
    }
    void setHidden(const std::vector<FoldRange> &folds)
    {
        hidden.assign(wrap.size(), false);
        for (const FoldRange &f : folds)
            for (size_t l = f.header + 1; l <= f.last && l < wrap.size(); ++l)
                hidden[l] = true;
    }
};

void compare(const RowIndex &index, const Reference &ref)
{
    QCOMPARE(index.lines(), ref.wrap.size());
    QCOMPARE(index.rows(), ref.rows());
    for (size_t l = 0; l <= ref.wrap.size(); ++l) {
        if (l < ref.wrap.size())
            QCOMPARE(index.hidden(l), bool(ref.hidden[l]));
        QCOMPARE(index.firstRow(l), ref.firstRow(l));
    }
    for (size_t row = 0; row < ref.rows(); ++row) {
        size_t sub = 99, refSub = 98;
        const size_t line = index.lineOfRow(row, &sub);
        const size_t refLine = ref.lineOfRow(row, &refSub);
        QCOMPARE(line, refLine);
        QCOMPARE(sub, refSub);
    }
}

} // namespace

class tst_RowIndex : public QObject
{
    Q_OBJECT

private slots:
    void emptyIndexIsValid()
    {
        RowIndex index;
        QCOMPARE(index.lines(), size_t(0));
        QCOMPARE(index.rows(), size_t(0));
        size_t sub = 5;
        QCOMPARE(index.lineOfRow(3, &sub), size_t(0));
        QCOMPARE(sub, size_t(0));
        index.setHidden({});
        QCOMPARE(index.rows(), size_t(0));
    }

    void countsRowsAndMapsBothWays()
    {
        RowIndex index;
        index.assign({1, 3, 1, 2});
        QCOMPARE(index.rows(), size_t(7));
        QCOMPARE(index.firstRow(2), size_t(4));
        size_t sub = 0;
        QCOMPARE(index.lineOfRow(0, &sub), size_t(0));
        QCOMPARE(index.lineOfRow(3, &sub), size_t(1));
        QCOMPARE(sub, size_t(2));
        QCOMPARE(index.lineOfRow(6, &sub), size_t(3));
        QCOMPARE(sub, size_t(1));
        // Past the end is the last row.
        QCOMPARE(index.lineOfRow(100, &sub), size_t(3));
        QCOMPARE(sub, size_t(1));
    }

    void aCountOfZeroIsOne()
    {
        RowIndex index;
        index.assign({0, 0});
        QCOMPARE(index.rows(), size_t(2));
    }

    void hiddenLinesTakeNoRows()
    {
        RowIndex index;
        index.assign({1, 2, 2, 1, 1});
        index.setHidden({{0, 2}});
        QCOMPARE(index.rows(), size_t(3));
        size_t sub = 0;
        QCOMPARE(index.lineOfRow(1, &sub), size_t(3));
        QCOMPARE(sub, size_t(0));
        // Unfolding gives the rows back.
        index.setHidden({});
        QCOMPARE(index.rows(), size_t(7));
        QVERIFY(!index.hidden(1));
    }

    void setWrapCountChangesOneLine()
    {
        RowIndex index;
        index.assign({1, 1, 1});
        index.setWrapCount(1, 4);
        QCOMPARE(index.rows(), size_t(6));
        QCOMPARE(index.firstRow(2), size_t(5));
    }

    void matchesTheReferenceUnderRandomChanges()
    {
        std::mt19937 rng(777);
        for (int round = 0; round < 300; ++round) {
            Reference ref;
            RowIndex index;
            const size_t n = 1 + rng() % 15;
            for (size_t i = 0; i < n; ++i)
                ref.wrap.push_back(1 + rng() % 4);
            ref.hidden.assign(n, false);
            index.assign(ref.wrap);
            compare(index, ref);
            for (int step = 0; step < 12; ++step) {
                switch (rng() % 3) {
                case 0: { // replace a span
                    const size_t line = rng() % (ref.wrap.size() + 1);
                    const size_t old = rng() % (ref.wrap.size() - line + 1);
                    std::vector<uint32_t> fresh;
                    const size_t k = rng() % 4;
                    for (size_t i = 0; i < k; ++i)
                        fresh.push_back(1 + rng() % 4);
                    if (ref.wrap.size() - old + k == 0)
                        fresh.push_back(1); // keep a line
                    ref.wrap.erase(ref.wrap.begin() + long(line), ref.wrap.begin() + long(line + old));
                    ref.wrap.insert(ref.wrap.begin() + long(line), fresh.begin(), fresh.end());
                    ref.hidden.erase(ref.hidden.begin() + long(line), ref.hidden.begin() + long(line + old));
                    ref.hidden.insert(ref.hidden.begin() + long(line), fresh.size(), false);
                    index.replace(line, old, fresh);
                    break;
                }
                case 1: { // set the hidden lines
                    std::vector<FoldRange> folds;
                    size_t at = 0;
                    while (at + 1 < ref.wrap.size() && rng() % 2) {
                        const size_t header = at + rng() % 3;
                        if (header + 1 >= ref.wrap.size())
                            break;
                        const size_t last = std::min(ref.wrap.size() - 1, header + 1 + rng() % 3);
                        folds.push_back({header, last});
                        at = last + 1;
                    }
                    ref.setHidden(folds);
                    index.setHidden(folds);
                    break;
                }
                default: { // one line changes
                    const size_t line = rng() % ref.wrap.size();
                    const uint32_t count = 1 + rng() % 5;
                    ref.wrap[line] = count;
                    index.setWrapCount(line, count);
                    break;
                }
                }
                if (ref.rows() == 0)
                    break;
                compare(index, ref);
            }
        }
    }
};

QTEST_APPLESS_MAIN(tst_RowIndex)
#include "tst_RowIndex.moc"
