#include "CellLayout.h"
#include "WrapLine.h"

#include <QtTest>

#include <random>
#include <string>

namespace {

using wrap::Break;

// The rows as strings, to read the expectations.
std::vector<std::string> rowsOf(const std::string &line, size_t columns, int tab = 4)
{
    std::vector<std::string> rows;
    size_t from = 0;
    for (const Break &b : wrap::breaksOf(line, columns, tab)) {
        rows.push_back(line.substr(from, b.byte - from));
        from = b.byte;
    }
    rows.push_back(line.substr(from));
    return rows;
}

using Rows = std::vector<std::string>;

} // namespace

class tst_WrapLine : public QObject
{
    Q_OBJECT

private slots:
    void aLineThatFitsHasNoBreaks()
    {
        QVERIFY(wrap::breaksOf("hello", 5, 4).empty());
        QVERIFY(wrap::breaksOf("", 5, 4).empty());
        QCOMPARE(wrap::rowCount("hello", 5, 4), size_t(1));
        QCOMPARE(wrap::rowCount("", 5, 4), size_t(1));
    }

    void breaksAfterASpaceSoWordsStayWhole()
    {
        QCOMPARE(rowsOf("aaa bbb ccc", 8), (Rows{"aaa bbb ", "ccc"}));
        QCOMPARE(rowsOf("aaa bbbb cc", 8), (Rows{"aaa ", "bbbb cc"}));
    }

    void indentIsTheLeadingBlanksButAtMostHalfARow()
    {
        QCOMPARE(wrap::indentOf("abc", 20, 4), size_t(0));
        QCOMPARE(wrap::indentOf("    abc", 20, 4), size_t(4));
        QCOMPARE(wrap::indentOf("\t\tabc", 40, 4), size_t(8));
        QCOMPARE(wrap::indentOf("  \t x", 40, 4), size_t(5)); // the tab goes to the next stop
        QCOMPARE(wrap::indentOf("          x", 12, 4), size_t(6));
        QCOMPARE(wrap::indentOf("      ", 40, 4), size_t(6)); // nothing but blanks
        QCOMPARE(wrap::indentOf("    abc", 1, 4), size_t(0));
        QCOMPARE(wrap::indentOf("", 10, 4), size_t(0));
    }

    void continuationRowsAreIndentedLikeTheLine()
    {
        // The first row has 12 cells, the others 8 (12 - the indent of 4).
        QCOMPARE(rowsOf("    aaaa bbbb cccc dddd", 12), (Rows{"    aaaa ", "bbbb ", "cccc ", "dddd"}));
        QCOMPARE(wrap::rowCount("    aaaa bbbb cccc dddd", 12, 4), size_t(4));
        // The same words with no indent fill whole rows.
        QCOMPARE(rowsOf("aaaa bbbb cccc dddd", 12), (Rows{"aaaa bbbb ", "cccc dddd"}));
        // Break columns still count from the start of the line.
        const auto breaks = wrap::breaksOf("    aaaa bbbb cccc dddd", 12, 4);
        QCOMPARE(breaks.size(), size_t(3));
        QCOMPARE(breaks[0].column, size_t(9));
        QCOMPARE(breaks[1].column, size_t(14));
    }

    void leadingBlanksAreNotAPlaceToBreak()
    {
        // The long word starts on the first row, right after the indentation.
        QCOMPARE(rowsOf("    abcdefghij", 8), (Rows{"    abcd", "efgh", "ij"}));
    }

    void indentNeverLeavesLessThanHalfARow()
    {
        // 20 blanks in a row of 8: the indent is 4, so every other row holds 4.
        QCOMPARE(rowsOf(std::string(20, ' ') + "abcdefghij", 8), (Rows{"        ", "    ", "    ", "    ", "abcd", "efgh", "ij"}));
    }

    void breaksAfterAHyphen()
    {
        QCOMPARE(rowsOf("abc-defgh", 6), (Rows{"abc-", "defgh"}));
    }

    void aWordLongerThanARowIsCutWhereItOverflows()
    {
        QCOMPARE(rowsOf("abcdefghij", 4), (Rows{"abcd", "efgh", "ij"}));
        QCOMPARE(rowsOf("ab cdefghij", 4), (Rows{"ab ", "cdef", "ghij"}));
    }

    void breakColumnsAreCountedFromTheLineStart()
    {
        const auto breaks = wrap::breaksOf("abcdefghij", 4, 4);
        QCOMPARE(breaks.size(), size_t(2));
        QCOMPARE(breaks[0], (Break{4, 4}));
        QCOMPARE(breaks[1], (Break{8, 8}));
    }

    void wideCharactersAreNeverSplit()
    {
        // Each is two cells: three fit a 6-cell row, and a 5-cell row holds two.
        const std::string han = "\xE4\xB8\xAD\xE6\x96\x87\xE5\xAD\x97\xE7\xAC\xA6"; // 中文字符
        QCOMPARE(rowsOf(han, 6), (Rows{"\xE4\xB8\xAD\xE6\x96\x87\xE5\xAD\x97", "\xE7\xAC\xA6"}));
        QCOMPARE(rowsOf(han, 5), (Rows{"\xE4\xB8\xAD\xE6\x96\x87", "\xE5\xAD\x97\xE7\xAC\xA6"}));
    }

    void aWideCharacterThatDoesNotFitMovesToTheNextRow()
    {
        QCOMPARE(rowsOf("abc\xE4\xB8\xAD", 4), (Rows{"abc", "\xE4\xB8\xAD"}));
    }

    void combiningMarksStayWithTheirCharacter()
    {
        // e + U+0301 four times: four cells, with a mark after each.
        const std::string text = "e\xCC\x81" "e\xCC\x81" "e\xCC\x81" "e\xCC\x81";
        QCOMPARE(rowsOf(text, 2), (Rows{"e\xCC\x81" "e\xCC\x81", "e\xCC\x81" "e\xCC\x81"}));
    }

    void tabsDependOnTheirColumn()
    {
        // "ab" then a tab to column 4, then "cd": exactly 6 columns.
        QCOMPARE(wrap::rowCount("ab\tcd", 6, 4), size_t(1));
        QCOMPARE(wrap::rowCount("ab\tcd", 5, 4), size_t(2));
        QCOMPARE(rowsOf("ab\tcd", 5), (Rows{"ab\t", "cd"}));
    }

    void aCharacterWiderThanTheRowSitsAlone()
    {
        // A tab is 8 cells; the row is 3.
        QCOMPARE(rowsOf("\t\tx", 3, 8), (Rows{"\t", "\t", "x"}));
        // Columns of 0 are treated as 1, not an endless loop.
        QCOMPARE(wrap::rowCount("abc", 0, 4), size_t(3));
    }

    void invalidBytesAreOneCellEach()
    {
        QCOMPARE(wrap::rowCount("\xFF\xFF\xFF", 2, 4), size_t(2));
    }

    void rowCountAgreesWithBreaksAndRowsAreNeverTooWide()
    {
        std::mt19937 rng(12345);
        static const char *const pieces[] = {"a", "b", "word", " ", "  ", "-", "\t", "\xE4\xB8\xAD", "e\xCC\x81",
                                             "\xF0\x9F\x98\x80", "\xFF", "long_identifier_name"};
        for (int round = 0; round < 3000; ++round) {
            std::string line;
            const int n = int(rng() % 30);
            for (int i = 0; i < n; ++i)
                line += pieces[rng() % std::size(pieces)];
            const size_t columns = 1 + rng() % 12;
            const int tab = 1 + int(rng() % 8);
            const auto breaks = wrap::breaksOf(line, columns, tab);
            QCOMPARE(wrap::rowCount(line, columns, tab), breaks.size() + 1);

            size_t previousByte = 0;
            size_t previousColumn = 0;
            for (const Break &b : breaks) {
                QVERIFY2(b.byte > previousByte, line.c_str());
                QVERIFY(b.byte < line.size() + 1);
                // The break is where the text really is at that column.
                QCOMPARE(cell::columnOfByte(line, b.byte, tab), b.column);
                // A row is not wider than the width, unless it is one character.
                const std::string_view row(line.data() + previousByte, b.byte - previousByte);
                const size_t width = cell::lineColumns(row, tab, previousColumn) - previousColumn;
                if (width > columns) {
                    size_t characters = 0;
                    for (size_t i = 0; i < row.size(); i += cell::decode(row, i).length)
                        if (cell::advance(cell::decode(row, i).codePoint, 0, tab) > 0)
                            ++characters;
                    QCOMPARE(characters, size_t(1));
                }
                previousByte = b.byte;
                previousColumn = b.column;
            }
            // Breaks fall on character starts, never inside one.
            for (const Break &b : breaks) {
                if (b.byte < line.size())
                    QVERIFY((uint8_t(line[b.byte]) & 0xC0) != 0x80 || line[b.byte] == char(0xFF));
            }
        }
    }
};

QTEST_APPLESS_MAIN(tst_WrapLine)
#include "tst_WrapLine.moc"
