#include "Screen.h"

#include <QtTest>

using namespace term;

namespace {
std::string rowText(const Screen &s, int row)
{
    std::string out;
    for (int c = 0; c < s.cols(); ++c) {
        const Cell &cell = s.cell(row, c);
        if (cell.width == 0)
            continue;
        char32_t ch = cell.ch;
        if (ch < 0x80)
            out += char(ch);
        else
            out += '?';
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}
} // namespace

namespace {
struct Copied {
    std::vector<std::pair<std::string, std::string>> calls;
};
void listen(Screen &s, Copied &c)
{
    s.onClipboard = [&c](const std::string &targets, std::string &&text) { c.calls.emplace_back(targets, std::move(text)); };
}
} // namespace

class tst_TermScreen : public QObject
{
    Q_OBJECT
private slots:
    void textAndNewline()
    {
        Screen s(10, 3);
        s.feed("ab\r\ncd");
        QCOMPARE(rowText(s, 0), std::string("ab"));
        QCOMPARE(rowText(s, 1), std::string("cd"));
        QCOMPARE(s.cursorRow(), 1);
        QCOMPARE(s.cursorCol(), 2);
    }
    void wrapsAtTheEdge()
    {
        Screen s(5, 3);
        s.feed("abcdefg");
        QCOMPARE(rowText(s, 0), std::string("abcde"));
        QCOMPARE(rowText(s, 1), std::string("fg"));
        QVERIFY(s.line(s.scrollbackSize()).wrapped);
        QCOMPARE(s.text(s.scrollbackSize(), 0, s.scrollbackSize() + 1, 1), std::string("abcdefg"));
    }
    void scrollsIntoScrollback()
    {
        Screen s(5, 2);
        s.feed("1\r\n2\r\n3\r\n4");
        QCOMPARE(s.scrollbackSize(), size_t(2));
        QCOMPARE(rowText(s, 0), std::string("3"));
        QCOMPARE(rowText(s, 1), std::string("4"));
        QCOMPARE(s.lineCount(), size_t(4));
        QCOMPARE(s.line(0).cells[0].ch, char32_t('1'));
    }
    void scrollbackLimit()
    {
        Screen s(5, 2, 3);
        for (int i = 0; i < 20; ++i)
            s.feed("x\r\n");
        QCOMPARE(s.scrollbackSize(), size_t(3));
    }
    void cursorMovement()
    {
        Screen s(10, 5);
        s.feed("\x1b[3;4HX");
        QCOMPARE(s.cell(2, 3).ch, char32_t('X'));
        s.feed("\x1b[2AY"); // up 2 from col 4
        QCOMPARE(s.cell(0, 4).ch, char32_t('Y'));
        s.feed("\x1b[1;1H\x1b[2BZ");
        QCOMPARE(s.cell(2, 0).ch, char32_t('Z'));
        s.feed("\x1b[5C\x1b[2DW");
        QCOMPARE(s.cell(2, 4).ch, char32_t('W'));
        s.feed("\x1b[10GV");
        QCOMPARE(s.cell(2, 9).ch, char32_t('V'));
        s.feed("\x1b[1d" "U");
        QCOMPARE(s.cell(0, 9).ch, char32_t('U'));
    }
    void saveRestoreCursor()
    {
        Screen s(10, 5);
        s.feed("\x1b[2;3H\x1b" "7\x1b[5;5H\x1b" "8X");
        QCOMPARE(s.cell(1, 2).ch, char32_t('X'));
    }
    void erase()
    {
        Screen s(6, 2);
        s.feed("abcdef\r\nghijkl");
        s.feed("\x1b[1;3H\x1b[K");
        QCOMPARE(rowText(s, 0), std::string("ab"));
        s.feed("\x1b[2;3H\x1b[1K");
        QCOMPARE(rowText(s, 1), std::string("   jkl"));
        s.feed("\x1b[2J");
        QCOMPARE(rowText(s, 0), std::string());
        QCOMPARE(rowText(s, 1), std::string());
    }
    void eraseChars()
    {
        Screen s(6, 1);
        s.feed("abcdef\x1b[1;2H\x1b[2X");
        QCOMPARE(rowText(s, 0), std::string("a  def"));
    }
    void insertDeleteChars()
    {
        Screen s(6, 1);
        s.feed("abcdef\x1b[1;2H\x1b[2@");
        QCOMPARE(rowText(s, 0), std::string("a  bcd"));
        s.feed("\x1b[2P");
        QCOMPARE(rowText(s, 0), std::string("abcd"));
    }
    void insertDeleteLines()
    {
        Screen s(3, 4);
        s.feed("a\r\nb\r\nc\r\nd\x1b[2;1H\x1b[L");
        QCOMPARE(rowText(s, 1), std::string());
        QCOMPARE(rowText(s, 2), std::string("b"));
        QCOMPARE(rowText(s, 3), std::string("c"));
        s.feed("\x1b[M");
        QCOMPARE(rowText(s, 1), std::string("b"));
        QCOMPARE(rowText(s, 2), std::string("c"));
        QCOMPARE(s.scrollbackSize(), size_t(0)); // deleted lines are not scrolled off
    }
    void deleteLineAtTopIsNotScrolledOff()
    {
        Screen s(3, 3);
        s.feed("a\r\nb\r\nc\x1b[H\x1b[M");
        QCOMPARE(s.scrollbackSize(), size_t(0));
        QCOMPARE(rowText(s, 0), std::string("b"));
    }
    void alternateScreenHasNoScrollback()
    {
        Screen s(3, 2);
        s.feed("\x1b[?1049h1\r\n2\r\n3\r\n4");
        QCOMPARE(s.scrollbackSize(), size_t(0));
        s.feed("\x1b[?1049l");
        QCOMPARE(s.scrollbackSize(), size_t(0)); // nothing leaked into the main screen's history
    }
    void sgrColours()
    {
        Screen s(10, 1);
        s.feed("\x1b[31;1mA\x1b[0mB\x1b[38;5;200;48;5;17mC\x1b[38;2;1;2;3mD\x1b[0m\x1b[38:2::9:8:7mE");
        QCOMPARE(s.cell(0, 0).attr.fg, Color::index(1));
        QVERIFY(s.cell(0, 0).attr.flags & Bold);
        QCOMPARE(s.cell(0, 1).attr, Attr{});
        QCOMPARE(s.cell(0, 2).attr.fg, Color::index(200));
        QCOMPARE(s.cell(0, 2).attr.bg, Color::index(17));
        QCOMPARE(s.cell(0, 3).attr.fg, Color::rgb(1, 2, 3));
        QCOMPARE(s.cell(0, 4).attr.fg, Color::rgb(9, 8, 7));
    }
    void sgrBrightAndFlags()
    {
        Screen s(10, 1);
        s.feed("\x1b[91;102;3;4;7;9mA\x1b[23;24;27;29mB");
        QCOMPARE(s.cell(0, 0).attr.fg, Color::index(9));
        QCOMPARE(s.cell(0, 0).attr.bg, Color::index(10));
        QCOMPARE(int(s.cell(0, 0).attr.flags), int(Italic | Underline | Inverse | Strike));
        QCOMPARE(int(s.cell(0, 1).attr.flags), 0);
        QCOMPARE(s.cell(0, 1).attr.fg, Color::index(9));
    }
    void backgroundColourErase()
    {
        Screen s(4, 1);
        s.feed("\x1b[44m\x1b[2K");
        QCOMPARE(s.cell(0, 2).attr.bg, Color::index(4));
    }
    void scrollRegion()
    {
        Screen s(3, 4);
        s.feed("a\r\nb\r\nc\r\nd\x1b[2;3r\x1b[3;1H\n");
        QCOMPARE(rowText(s, 0), std::string("a"));
        QCOMPARE(rowText(s, 1), std::string("c"));
        QCOMPARE(rowText(s, 2), std::string());
        QCOMPARE(rowText(s, 3), std::string("d"));
        QCOMPARE(s.scrollbackSize(), size_t(0)); // a region below the top does not feed scrollback
    }
    void reverseIndex()
    {
        Screen s(3, 3);
        s.feed("a\r\nb\x1b[1;1H\x1bM");
        QCOMPARE(rowText(s, 0), std::string());
        QCOMPARE(rowText(s, 1), std::string("a"));
        QCOMPARE(rowText(s, 2), std::string("b"));
    }
    void alternateScreen()
    {
        Screen s(5, 2);
        s.feed("main\x1b[?1049h\x1b[HALT");
        QVERIFY(s.altScreen());
        QCOMPARE(rowText(s, 0), std::string("ALT"));
        QCOMPARE(s.scrollbackSize(), size_t(0));
        s.feed("\x1b[?1049l");
        QVERIFY(!s.altScreen());
        QCOMPARE(rowText(s, 0), std::string("main"));
        QCOMPARE(s.cursorCol(), 4);
    }
    void tabs()
    {
        Screen s(20, 1);
        s.feed("a\tb\t\tc");
        QCOMPARE(s.cell(0, 8).ch, char32_t('b'));
        QCOMPARE(s.cell(0, 19).ch, char32_t('c'));
        s.feed("\r\x1b[Z");
        QCOMPARE(s.cursorCol(), 0);
    }
    void utf8SplitAcrossFeeds()
    {
        Screen s(5, 1);
        s.feed("\xc3");
        s.feed("\xa9");
        QCOMPARE(s.cell(0, 0).ch, char32_t(0xe9));
        s.feed("\xe2\x82");
        s.feed("\xac");
        QCOMPARE(s.cell(0, 1).ch, char32_t(0x20ac));
    }
    void badUtf8GivesReplacement()
    {
        Screen s(5, 1);
        s.feed("\xff" "a");
        QCOMPARE(s.cell(0, 0).ch, char32_t(0xfffd));
        QCOMPARE(s.cell(0, 1).ch, char32_t('a'));
    }
    void wideCharacters()
    {
        Screen s(6, 1);
        s.feed("a\xe4\xb8\xad" "b"); // a 中 b
        QCOMPARE(int(s.cell(0, 1).width), 2);
        QCOMPARE(int(s.cell(0, 2).width), 0);
        QCOMPARE(s.cell(0, 3).ch, char32_t('b'));
        QCOMPARE(charWidth(U'a'), 1);
        QCOMPARE(charWidth(0x4e2d), 2);
        QCOMPARE(charWidth(0x0301), 0);
    }
    void wideCharacterWrapsWhole()
    {
        Screen s(3, 2);
        s.feed("ab\xe4\xb8\xad");
        QCOMPARE(rowText(s, 0), std::string("ab"));
        QCOMPARE(int(s.cell(1, 0).width), 2);
    }
    void replies()
    {
        Screen s(10, 5);
        std::string got;
        s.onReply = [&](const std::string &r) { got += r; };
        s.feed("\x1b[3;4H\x1b[6n");
        QCOMPARE(got, std::string("\x1b[3;4R"));
        got.clear();
        s.feed("\x1b[5n");
        QCOMPARE(got, std::string("\x1b[0n"));
        got.clear();
        s.feed("\x1b[c");
        QVERIFY(got.rfind("\x1b[?", 0) == 0);
        QVERIFY(got.back() == 'c');
    }
    void titleAndBell()
    {
        Screen s(10, 1);
        int titles = 0, bells = 0;
        s.onTitleChanged = [&] { ++titles; };
        s.onBell = [&] { ++bells; };
        s.feed("\x1b]0;hello\x07\x07");
        QCOMPARE(s.title(), std::string("hello"));
        s.feed("\x1b]2;two\x1b\\");
        QCOMPARE(s.title(), std::string("two"));
        QCOMPARE(titles, 2);
        QCOMPARE(bells, 1); // the BEL ending the OSC is not a bell
    }
    void ignoresUnknownStrings()
    {
        Screen s(10, 1);
        s.feed("\x1bPq#0;2;0;0;0\x1b\\" "x\x1b_hidden\x1b\\y");
        QCOMPARE(rowText(s, 0), std::string("xy"));
    }
    void hyperlinks()
    {
        Screen s(20, 2);
        s.feed("\x1b]8;;https://example.com/a\x07link\x1b]8;;\x07 x\x1b]8;id=1;https://example.com/a\x1b\\y\x1b]8;;\x1b\\");
        QVERIFY(s.cell(0, 0).link != 0);
        QCOMPARE(s.cell(0, 3).link, s.cell(0, 0).link);
        QCOMPARE(s.cell(0, 4).link, uint32_t(0)); // ended by the empty address
        QCOMPARE(s.cell(0, 5).link, uint32_t(0));
        QCOMPARE(s.linkTarget(s.cell(0, 0).link), std::string("https://example.com/a"));
        QCOMPARE(s.cell(0, 6).link, s.cell(0, 0).link); // the same address is the same link
        QCOMPARE(s.cell(0, 7).link, uint32_t(0));
        QCOMPARE(s.linkTarget(0), std::string());
        QCOMPARE(s.linkTarget(999), std::string());
    }
    void hyperlinkDoesNotSurviveErase()
    {
        Screen s(10, 1);
        s.feed("\x1b]8;;http://x.org\x07" "abc\x1b]8;;\x07\x1b[2K");
        QCOMPARE(s.cell(0, 1).link, uint32_t(0));
    }
    void hyperlinkOnWideCharacterCoversBothHalves()
    {
        Screen s(6, 1);
        s.feed("\x1b]8;;http://x.org\x07\xe4\xb8\xad\x1b]8;;\x07");
        QCOMPARE(s.cell(0, 0).link, s.cell(0, 1).link);
        QVERIFY(s.cell(0, 0).link != 0);
    }
    void badHyperlinksAreIgnored()
    {
        Screen s(10, 1);
        s.feed("\x1b]8;;http://x.org/\x01evil\x07" "a");
        QCOMPARE(s.cell(0, 0).link, uint32_t(0)); // a control character in the address
        s.feed(std::string("\x1b]8;;http://x.org/") + std::string(3000, 'a') + "\x07" "b");
        QCOMPARE(s.cell(0, 1).link, uint32_t(0)); // far too long
        s.feed("\x1b]8;nonsense\x07" "c");
        QCOMPARE(s.cell(0, 2).link, uint32_t(0));
    }
    void resetEndsTheLink()
    {
        Screen s(10, 1);
        s.feed("\x1b]8;;http://x.org\x07\x1b" "ca");
        QCOMPARE(s.cell(0, 0).link, uint32_t(0));
    }
    // ---- OSC 52
    void clipboardIsSet()
    {
        Screen s(20, 2);
        Copied c;
        listen(s, c);
        s.feed("\x1b]52;c;aGVsbG8=\x07");
        s.feed("\x1b]52;p;aGk\x1b\\"); // no padding, ST ending
        s.feed("\x1b]52;;YQpi\x07");    // no target named
        s.feed("\x1b]52;cp;aMOpbGxv\x07");
        QCOMPARE(c.calls.size(), size_t(4));
        QVERIFY(c.calls[0] == std::make_pair(std::string("c"), std::string("hello")));
        QVERIFY(c.calls[1] == std::make_pair(std::string("p"), std::string("hi")));
        QVERIFY(c.calls[2] == std::make_pair(std::string(), std::string("a\nb")));
        QVERIFY(c.calls[3] == std::make_pair(std::string("cp"), std::string("h\xc3\xa9llo")));
        QCOMPARE(s.cell(0, 0).ch, U' '); // nothing was drawn
    }
    void clipboardIsNeverRead()
    {
        Screen s(20, 2);
        Copied c;
        listen(s, c);
        std::string reply;
        s.onReply = [&reply](const std::string &r) { reply += r; };
        s.feed("\x1b]52;c;?\x07");
        QVERIFY(c.calls.empty());
        QVERIFY(reply.empty()); // a program learns nothing about what was copied
    }
    void badClipboardRequestsAreIgnored()
    {
        Screen s(20, 2);
        Copied c;
        listen(s, c);
        s.feed("\x1b]52;c;aGVs!bG8=\x07");  // not base64
        s.feed("\x1b]52;c;a\x07");           // a lone sextet
        s.feed("\x1b]52;c;aGVsbG8=aGk=\x07"); // data after the padding
        s.feed("\x1b]52;c;aGVsbG8==\x07");   // too much padding for the length
        s.feed("\x1b]52;c;aGVsb\x07");        // whole bytes and a lone sextet
        s.feed("\x1b]52;c;aGVs====\x07");    // more padding than base64 has
        s.feed("\x1b]52;c;\x07");            // nothing to copy
        s.feed("\x1b]52;c\x07");             // no data field at all
        s.feed("\x1b]52;c;\x18" "aGk=\x07"); // cancelled
        QVERIFY(c.calls.empty());
        s.feed("\x1b]52;c;aGk=\x07"); // and a good one still works afterwards
        QCOMPARE(c.calls.size(), size_t(1));
    }
    void clipboardSizeIsLimited()
    {
        Screen s(20, 2);
        Copied c;
        listen(s, c);
        const std::string ok(900000, 'A'); // decodes to 675000 zero bytes... nothing but NULs, still text
        s.feed("\x1b]52;c;" + ok + "\x07");
        QCOMPARE(c.calls.size(), size_t(1));
        QCOMPARE(c.calls[0].second.size(), size_t(675000));
        const std::string tooBig(1500000, 'A');
        s.feed("\x1b]52;c;" + tooBig + "\x07");
        QCOMPARE(c.calls.size(), size_t(1)); // cut off, so dropped rather than half copied
        s.feed("\x1b]52;c;aGk=\x07");      // the screen is still in sync
        QCOMPARE(c.calls.size(), size_t(2));
    }
    void bigTitlesAreStillCut()
    {
        Screen s(20, 2);
        s.feed("\x1b]0;" + std::string(10000, 'x') + "\x07");
        QVERIFY(s.title().size() <= 4096);
    }
    void lineDrawing()
    {
        Screen s(4, 1);
        s.feed("\x1b(0lqk\x1b(Bq");
        QCOMPARE(s.cell(0, 0).ch, char32_t(0x250c));
        QCOMPARE(s.cell(0, 1).ch, char32_t(0x2500));
        QCOMPARE(s.cell(0, 2).ch, char32_t(0x2510));
        QCOMPARE(s.cell(0, 3).ch, char32_t('q'));
    }
    void modes()
    {
        Screen s(5, 2);
        s.feed("\x1b[?1h\x1b[?2004h\x1b[?1004h\x1b[?1006h\x1b[?1002h\x1b=");
        QVERIFY(s.appCursorKeys());
        QVERIFY(s.bracketedPaste());
        QVERIFY(s.focusEvents());
        QVERIFY(s.mouseSgr());
        QVERIFY(s.appKeypad());
        QCOMPARE(int(s.mouseMode()), int(MouseMode::Drag));
        s.feed("\x1b[?1l\x1b[?2004l\x1b[?1002l\x1b>");
        QVERIFY(!s.appCursorKeys());
        QVERIFY(!s.bracketedPaste());
        QVERIFY(!s.appKeypad());
        QCOMPARE(int(s.mouseMode()), int(MouseMode::None));
        s.feed("\x1b[?25l");
        QVERIFY(!s.cursorVisible());
        s.feed("\x1b[?25h");
        QVERIFY(s.cursorVisible());
        s.feed("\x1b[5 q");
        QCOMPARE(int(s.cursorStyle()), int(CursorStyle::Bar));
    }
    void noAutowrap()
    {
        Screen s(3, 2);
        s.feed("\x1b[?7labcde");
        QCOMPARE(rowText(s, 0), std::string("abe"));
        QCOMPARE(rowText(s, 1), std::string());
    }
    void fullReset()
    {
        Screen s(5, 2);
        s.feed("abc\x1b[31m\x1b[?1h\x1b" "c");
        QCOMPARE(rowText(s, 0), std::string());
        QVERIFY(!s.appCursorKeys());
        s.feed("x");
        QCOMPARE(s.cell(0, 0).attr, Attr{});
    }
    void resizeKeepsContent()
    {
        Screen s(5, 3);
        s.feed("a\r\nb\r\nc\r\nd");
        QCOMPARE(s.scrollbackSize(), size_t(1));
        s.resize(5, 2); // shrinking pushes the top into scrollback
        QCOMPARE(s.scrollbackSize(), size_t(2));
        QCOMPARE(rowText(s, 1), std::string("d"));
        s.resize(5, 4); // growing pulls it back
        QCOMPARE(s.scrollbackSize(), size_t(0));
        QCOMPARE(rowText(s, 0), std::string("a"));
        QCOMPARE(rowText(s, 3), std::string("d"));
        s.resize(3, 4);
        QCOMPARE(s.cols(), 3);
        QCOMPARE(int(s.line(0).cells.size()), 3);
    }
    void textExtraction()
    {
        Screen s(10, 3);
        s.feed("hello  \r\nworld");
        QCOMPARE(s.text(0, 0, 1, 4), std::string("hello\nworld"));
        QCOMPARE(s.text(0, 1, 0, 3), std::string("ell"));
    }
    void survivesGarbage()
    {
        Screen s(7, 3);
        unsigned seed = 12345;
        std::string junk;
        for (int i = 0; i < 200000; ++i) {
            seed = seed * 1103515245u + 12345u;
            junk += char((seed >> 16) & 0xff);
        }
        s.feed(junk);
        s.feed("\x1b[999999999;999999999H\x1b[999999999@\x1b[999999999L\x1b[999999999S");
        s.resize(1, 1);
        s.resize(200, 80);
        s.feed(junk);
        QVERIFY(s.cursorRow() >= 0 && s.cursorRow() < s.rows());
        QVERIFY(s.cursorCol() >= 0 && s.cursorCol() < s.cols());
    }
    void generationMoves()
    {
        Screen s(5, 1);
        const auto g = s.generation();
        s.feed("a");
        QVERIFY(s.generation() != g);
    }
};

QTEST_APPLESS_MAIN(tst_TermScreen)
#include "tst_TermScreen.moc"
