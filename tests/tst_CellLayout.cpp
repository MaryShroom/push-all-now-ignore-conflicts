#include "CellLayout.h"
#include "RopeCells.h"

#include <QtTest>

#include <random>
#include <string>

class tst_CellLayout : public QObject
{
    Q_OBJECT

private slots:
    void decodesAscii()
    {
        const auto d = cell::decode("abc", 1);
        QCOMPARE(d.codePoint, char32_t('b'));
        QCOMPARE(d.length, size_t(1));
    }

    void decodesMultiByte()
    {
        QCOMPARE(cell::decode("\xC3\xA9", 0).codePoint, char32_t(0xE9));
        QCOMPARE(cell::decode("\xC3\xA9", 0).length, size_t(2));
        QCOMPARE(cell::decode("\xE4\xB8\xAD", 0).codePoint, char32_t(0x4E2D));
        QCOMPARE(cell::decode("\xE4\xB8\xAD", 0).length, size_t(3));
        QCOMPARE(cell::decode("\xF0\x9F\x98\x80", 0).codePoint, char32_t(0x1F600));
        QCOMPARE(cell::decode("\xF0\x9F\x98\x80", 0).length, size_t(4));
    }

    void invalidBytesAreOneReplacementCharacterEach()
    {
        const char *bad[] = {
            "\x80",             // stray continuation
            "\xC3",             // truncated
            "\xC0\x80",         // overlong
            "\xE0\x80\x80",     // overlong
            "\xED\xA0\x80",     // surrogate
            "\xF4\x90\x80\x80", // above U+10FFFF
            "\xFF",
        };
        for (const char *text : bad) {
            const auto d = cell::decode(text, 0);
            QCOMPARE(d.codePoint, char32_t(0xFFFD));
            QCOMPARE(d.length, size_t(1));
        }
    }

    void decodeNeverReadsPastTheEnd()
    {
        const std::string text = "\xE4\xB8"; // cut in the middle
        const auto d = cell::decode(text, 0);
        QCOMPARE(d.codePoint, char32_t(0xFFFD));
        QCOMPARE(d.length, size_t(1));
    }

    void widths()
    {
        QCOMPARE(cell::width('a'), 1);
        QCOMPARE(cell::width(0xE9), 1);
        QCOMPARE(cell::width(0x4E2D), 2);    // CJK
        QCOMPARE(cell::width(0xAC00), 2);    // Hangul
        QCOMPARE(cell::width(0xFF21), 2);    // fullwidth A
        QCOMPARE(cell::width(0x1F600), 2);   // emoji
        QCOMPARE(cell::width(0x0301), 0);    // combining acute
        QCOMPARE(cell::width(0x200B), 0);    // zero-width space
        QCOMPARE(cell::width(0xFE0F), 0);    // variation selector
        QCOMPARE(cell::width(0x6F22), 2);    // CJK, middle of the block
        QCOMPARE(cell::width(0x9FA5), 2);    // CJK, near the end of the block
        QCOMPARE(cell::width(0x3042), 2);    // hiragana
        QCOMPARE(cell::width(0x3400), 2);    // CJK extension A
        QCOMPARE(cell::width(0x20000), 2);   // CJK extension B
        QCOMPARE(cell::width(0x1F680), 2);   // rocket
        QCOMPARE(cell::width(0x1F9D0), 2);   // supplemental symbols
        QCOMPARE(cell::width(0x0E01), 1);    // Thai letter
        QCOMPARE(cell::width(0x01), 1);      // control
        QCOMPARE(cell::width(0xFFFD), 1);
    }

    void tabsGoToTheNextStop()
    {
        QCOMPARE(cell::advance('\t', 0, 4), size_t(4));
        QCOMPARE(cell::advance('\t', 1, 4), size_t(3));
        QCOMPARE(cell::advance('\t', 3, 4), size_t(1));
        QCOMPARE(cell::advance('\t', 4, 4), size_t(4));
        QCOMPARE(cell::advance('\t', 5, 8), size_t(3));
    }

    void controlCharactersAreDrawnAsPictures()
    {
        QCOMPARE(cell::displayCharacter('a'), char32_t('a'));
        QCOMPARE(cell::displayCharacter('\t'), char32_t('\t'));
        QCOMPARE(cell::displayCharacter(0x01), char32_t(0x2401));
        QCOMPARE(cell::displayCharacter(0x1B), char32_t(0x241B));
        QCOMPARE(cell::displayCharacter(0x7F), char32_t(0x2421));
        QCOMPARE(cell::displayCharacter(0x85), char32_t(0xFFFD));
        QCOMPARE(cell::displayCharacter(0x4E2D), char32_t(0x4E2D));
    }

    void lineColumns()
    {
        QCOMPARE(cell::lineColumns("", 4), size_t(0));
        QCOMPARE(cell::lineColumns("abc", 4), size_t(3));
        QCOMPARE(cell::lineColumns("\tx", 4), size_t(5));
        QCOMPARE(cell::lineColumns("a\tx", 4), size_t(5));
        QCOMPARE(cell::lineColumns("\xE4\xB8\xAD" "x", 4), size_t(3));
        QCOMPARE(cell::lineColumns("e\xCC\x81x", 4), size_t(2)); // e + combining acute, x
        QCOMPARE(cell::lineColumns("\xFF\xFF", 4), size_t(2));
    }

    void columnOfByte()
    {
        const std::string line = "a\t\xE4\xB8\xAD" "b"; // a, tab, wide, b
        QCOMPARE(cell::columnOfByte(line, 0, 4), size_t(0));
        QCOMPARE(cell::columnOfByte(line, 1, 4), size_t(1)); // the tab starts at column 1
        QCOMPARE(cell::columnOfByte(line, 2, 4), size_t(4)); // the wide character
        QCOMPARE(cell::columnOfByte(line, 5, 4), size_t(6)); // b
        QCOMPARE(cell::columnOfByte(line, 6, 4), size_t(7)); // the end
        QCOMPARE(cell::columnOfByte(line, 99, 4), size_t(7)); // past the end
    }

    void byteOfColumn()
    {
        const std::string line = "a\t\xE4\xB8\xAD" "b";
        QCOMPARE(cell::byteOfColumn(line, 0, 4), size_t(0));
        QCOMPARE(cell::byteOfColumn(line, 1, 4), size_t(1));
        QCOMPARE(cell::byteOfColumn(line, 2, 4), size_t(1)); // inside the tab: its start
        QCOMPARE(cell::byteOfColumn(line, 3, 4), size_t(1));
        QCOMPARE(cell::byteOfColumn(line, 4, 4), size_t(2));
        QCOMPARE(cell::byteOfColumn(line, 5, 4), size_t(2)); // inside the wide character
        QCOMPARE(cell::byteOfColumn(line, 6, 4), size_t(5));
        QCOMPARE(cell::byteOfColumn(line, 7, 4), size_t(6));
        QCOMPARE(cell::byteOfColumn(line, 500, 4), size_t(6));
    }

    void combiningMarksStayWithTheirBase()
    {
        const std::string line = "e\xCC\x81x"; // é as two code points
        QCOMPARE(cell::columnOfByte(line, 0, 4), size_t(0));
        QCOMPARE(cell::columnOfByte(line, 3, 4), size_t(1));
        QCOMPARE(cell::byteOfColumn(line, 1, 4), size_t(3)); // column 1 is x, not the mark
    }

    void roundTripOnEveryCharacterStart()
    {
        const std::string line = "x\t\xE4\xB8\xAD\xF0\x9F\x98\x80y\xFFz\x01";
        for (size_t i = 0; i < line.size();) {
            const auto d = cell::decode(line, i);
            const size_t column = cell::columnOfByte(line, i, 4);
            // A character with no width (none here) would not round trip; all of these have width.
            QCOMPARE(cell::byteOfColumn(line, column, 4), i);
            i += d.length;
        }
    }

    void startColumnShiftsTabs()
    {
        // A tab at column 2 reaches 4; at column 4 it reaches 8.
        QCOMPARE(cell::lineColumns("\tx", 4, 2), size_t(5));
        QCOMPARE(cell::lineColumns("\tx", 4, 4), size_t(9));
        QCOMPARE(cell::lineColumns("\tx", 4), size_t(5));
        QCOMPARE(cell::columnOfByte("ab\tc", 3, 4, 3), size_t(8));
        QCOMPARE(cell::byteOfColumn("ab\tc", 8, 4, 3), size_t(3));
        QCOMPARE(cell::byteOfColumn("ab", 4, 4, 3), size_t(1));
    }

    // ---- the fast path for runs of plain ASCII ----

    static size_t slowColumns(const std::string &text, int tab, size_t column = 0)
    {
        for (size_t i = 0; i < text.size();) {
            const cell::Decoded d = cell::decode(text, i);
            column += cell::advance(d.codePoint, column, tab);
            i += d.length;
        }
        return column;
    }

    static std::string randomText(std::mt19937 &rng, size_t pieces)
    {
        static const char *const bits[] = {"abcdefgh", "0123456789012345678", " ", "\t", "\x01", "\x7f", "\xE4\xB8\xAD",
                                           "e\xCC\x81", "\xF0\x9F\x98\x80", "\xFF", "~~~~~~~~~~~~~~~~~", "\xC3\xA9"};
        std::string text;
        for (size_t i = 0; i < pieces; ++i)
            text += bits[rng() % std::size(bits)];
        return text;
    }

    void fastPathAgreesWithTheCharacterLoop()
    {
        std::mt19937 rng(99);
        for (int round = 0; round < 2000; ++round) {
            const std::string text = randomText(rng, rng() % 40);
            const int tab = 1 + int(rng() % 8);
            const size_t start = rng() % 5;
            QCOMPARE(cell::lineColumns(text, tab, start), slowColumns(text, tab, start));
            // Columns at every character start, and the way back.
            size_t column = start;
            for (size_t i = 0; i < text.size();) {
                QCOMPARE(cell::columnOfByte(text, i, tab, start), column);
                const cell::Decoded d = cell::decode(text, i);
                const size_t cells = cell::advance(d.codePoint, column, tab);
                if (cells > 0) {
                    QCOMPARE(cell::byteOfColumn(text, column, tab, start), i);
                    QCOMPARE(cell::byteOfColumn(text, column + cells - 1, tab, start), i);
                }
                column += cells;
                i += d.length;
            }
            QCOMPARE(cell::byteOfColumn(text, column + 3, tab, start), text.size());
        }
    }

    void ropeColumnsAgreeAcrossChunks()
    {
        Rope::setChunkSizesForTesting(7, 16);
        std::mt19937 rng(5);
        for (int round = 0; round < 300; ++round) {
            const std::string line = randomText(rng, 1 + rng() % 60);
            const std::string text = "first\n" + line + "\nlast";
            const Rope rope(text);
            const int tab = 1 + int(rng() % 6);
            const size_t start = 6;
            const size_t end = start + line.size();
            QCOMPARE(cell::lineColumnsOf(rope, 1, tab), slowColumns(line, tab));
            for (size_t i = 0; i < line.size();) {
                QCOMPARE(cell::columnOfOffset(rope, start, start + i, tab), cell::columnOfByte(line, i, tab));
                i += cell::decode(line, i).length;
            }
            for (size_t column = 0; column < slowColumns(line, tab) + 3; ++column)
                QCOMPARE(cell::offsetOfColumn(rope, start, end, column, tab), start + cell::byteOfColumn(line, column, tab));
        }
        Rope::resetChunkSizes();
    }
};

QTEST_APPLESS_MAIN(tst_CellLayout)
#include "tst_CellLayout.moc"
