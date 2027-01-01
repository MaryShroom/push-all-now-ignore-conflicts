#include "EditSession.h"
#include "FoldMap.h"
#include "WrapLine.h"

#include <QtTest>

#include <random>

namespace {

// A tiny notation so a test reads like the editor: `|` is a caret, `[ab]` a
// selection with the caret at its end, `{ab}` one with the caret at its start.
// The last selection written is the primary one.
void load(EditSession &s, const std::string &marked)
{
    std::string text;
    std::vector<Selection> items;
    size_t open = 0;
    bool backward = false;
    for (char c : marked) {
        if (c == '|') {
            items.push_back({text.size(), text.size(), std::nullopt});
        } else if (c == '[' || c == '{') {
            open = text.size();
            backward = c == '{';
        } else if (c == ']' || c == '}') {
            items.push_back(backward ? Selection{text.size(), open, std::nullopt} : Selection{open, text.size(), std::nullopt});
        } else {
            text += c;
        }
    }
    s.reset(text);
    if (items.empty())
        items.push_back({0, 0, std::nullopt});
    s.setSelections(SelectionSet(items, items.size() - 1));
    s.buffer().markSaved();
}

std::string show(const EditSession &s)
{
    const std::string text = s.buffer().text();
    std::string out;
    for (size_t i = 0; i <= text.size(); ++i) {
        for (const Selection &sel : s.selections().items()) {
            if (sel.empty() && sel.head == i)
                out += '|';
            else if (!sel.empty() && sel.start() == i)
                out += sel.reversed() ? '{' : '[';
        }
        for (const Selection &sel : s.selections().items()) {
            if (!sel.empty() && sel.end() == i)
                out += sel.reversed() ? '}' : ']';
        }
        if (i < text.size())
            out += text[i];
    }
    return out;
}

// Code has braces, which the notation above uses for selections, so these tests put
// plain carets at given offsets and read the text and the carets back.
void place(EditSession &s, const std::string &text, std::vector<size_t> carets)
{
    s.reset(text);
    std::vector<Selection> items;
    for (size_t c : carets)
        items.push_back({c, c, std::nullopt});
    s.setSelections(SelectionSet(items, items.size() - 1));
    s.buffer().markSaved();
}
std::vector<size_t> carets(const EditSession &s)
{
    std::vector<size_t> out;
    for (const Selection &sel : s.selections().items())
        out.push_back(sel.head);
    return out;
}
QString textOf(const EditSession &s) { return QString::fromStdString(s.buffer().text()); }
// Puts the caret at the end of `text` and types one character.
void typeAtEnd(EditSession &s, const std::string &text, const char *typed)
{
    place(s, text, {text.size()});
    s.insertText(typed);
}

#define SHOWS(session, expected) QCOMPARE(QString::fromStdString(show(session)), QString(expected))

// Rows of the text in `s` with the lines of `map` hidden.
void foldRows(EditSession &s, const FoldMap &map)
{
    s.setRowFinder([&s, &map](size_t offset, long rows, bool *moved) {
        const Rope &rope = s.rope();
        const size_t line = rope.lineOfOffset(offset);
        const size_t count = map.displayCount(rope.lineCount());
        const long target = std::clamp(long(map.displayOfLine(line)) + rows, 0L, long(count) - 1);
        const size_t at = map.lineOfDisplay(size_t(target));
        if (moved)
            *moved = at != line;
        return EditSession::Row{rope.lineStart(at), rope.lineEnd(at), 0};
    });
}

} // namespace

class tst_EditSession : public QObject
{
    Q_OBJECT

private slots:
    void rowMoverSkipsHiddenLines()
    {
        EditSession s;
        load(s, "a\nb|\nc\nd\ne"); // offsets: b ends at 3, the text ends at 9
        FoldMap map;
        map.set({{1, 3}}); // c and d are hidden
        foldRows(s, map);
        s.move(EditSession::Move::Down, false);
        QCOMPARE(s.selections().primary().head, size_t(9)); // line 4, column 1
        s.move(EditSession::Move::Down, false);
        QCOMPARE(s.selections().primary().head, size_t(9)); // the last row: end of it
        s.move(EditSession::Move::Up, false);
        QCOMPARE(s.selections().primary().head, size_t(3)); // back on b, same column
        s.move(EditSession::Move::PageDown, false, 10);
        QCOMPARE(s.selections().primary().head, size_t(9));
        s.move(EditSession::Move::PageUp, false, 10);
        QCOMPARE(s.selections().primary().head, size_t(1)); // the first row: column 1 of line 0
        s.move(EditSession::Move::Up, false);
        QCOMPARE(s.selections().primary().head, size_t(0));
    }

    void rowMoverAppliesToExtendingAndAddingCarets()
    {
        EditSession s;
        load(s, "a\nb|\nc\nd\ne");
        FoldMap map;
        map.set({{1, 3}});
        foldRows(s, map);
        s.move(EditSession::Move::Down, true);
        QCOMPARE(s.selections().primary().start(), size_t(3));
        QCOMPARE(s.selections().primary().end(), size_t(9)); // takes the hidden lines along
        s.move(EditSession::Move::Left, false);
        QVERIFY(s.addCaret(+1));
        QCOMPARE(s.selections().size(), size_t(2));
        QCOMPARE(s.selections().items().back().head, size_t(9));
        QVERIFY(!s.addCaret(+1)); // nothing below the last row
    }

    void notationRoundTrips()
    {
        EditSession s;
        load(s, "ab[cd]e{fg}h|");
        SHOWS(s, "ab[cd]e{fg}h|");
        QCOMPARE(s.selections().size(), size_t(3));
        QCOMPARE(s.selections().primaryIndex(), size_t(2));
    }

    // ---- typing and the history ----

    void typingReplacesTheSelectionAndLeavesACaret()
    {
        EditSession s;
        load(s, "he[llo] world");
        QVERIFY(s.insertText("y"));
        SHOWS(s, "hey| world");
        QVERIFY(!s.insertText("")); // nothing to insert at a caret
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("hey world"));
    }

    void typingOneStepPerRunAndUndoRestoresTheCaret()
    {
        EditSession s;
        load(s, "ab|");
        for (char c : std::string("xyz"))
            s.insertText(std::string_view(&c, 1));
        SHOWS(s, "abxyz|");
        QVERIFY(s.undo()); // one step for the run
        SHOWS(s, "ab|");
        QVERIFY(!s.buffer().canUndo());
        QVERIFY(s.redo());
        SHOWS(s, "abxyz|");
        QVERIFY(!s.redo());
    }

    void undoRestoresTheSelectionThatWasReplaced()
    {
        EditSession s;
        load(s, "one {two} three");
        s.insertText("2");
        SHOWS(s, "one 2| three");
        QVERIFY(s.undo());
        SHOWS(s, "one {two} three");
        QVERIFY(s.redo());
        SHOWS(s, "one 2| three");
    }

    void movingTheCaretStartsANewUndoStep()
    {
        EditSession s;
        load(s, "|ab");
        s.insertText("1");
        s.move(EditSession::Move::Right, false);
        s.insertText("2");
        SHOWS(s, "1a2|b");
        QVERIFY(s.undo());
        SHOWS(s, "1a|b");
        QVERIFY(s.undo());
        SHOWS(s, "|ab");
    }

    void settingSelectionsFromTheViewAlsoBreaksTyping()
    {
        EditSession s;
        load(s, "|ab");
        s.insertText("1");
        s.setSelections(SelectionSet(Selection{0, 1, std::nullopt}));
        s.setSelections(SelectionSet(Selection{1, 1, std::nullopt})); // back where it was, but the view moved it
        s.insertText("2");
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("12ab"));
        QVERIFY(s.undo()); // the "2" alone: it did not join the "1"
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("1ab"));
        // The view may hand over offsets that are too big or inside a character.
        load(s, "\xC3\xA9x|");
        s.setSelections(SelectionSet(Selection{1, 99, std::nullopt}));
        QCOMPARE(s.selections().primary().anchor, size_t(0));
        QCOMPARE(s.selections().primary().head, size_t(3));
    }

    void undoOfASelectionedStepAfterOtherEditsStillClamps()
    {
        EditSession s;
        load(s, "abc|");
        s.insertText("d");
        s.buffer().breakUndoCoalescing();
        s.insertText("e");
        QVERIFY(s.undo());
        QVERIFY(s.undo());
        SHOWS(s, "abc|");
        QVERIFY(!s.undo());
    }

    // ---- several carets ----

    void everyCaretTypesAndOneUndoPutsThemAllBack()
    {
        EditSession s;
        load(s, "a|b|c|");
        s.insertText("-");
        SHOWS(s, "a-|b-|c-|");
        QVERIFY(s.undo());
        SHOWS(s, "a|b|c|");
        QVERIFY(!s.buffer().canUndo());
        QVERIFY(s.redo());
        SHOWS(s, "a-|b-|c-|");
    }

    void severalCaretsKeepTheirPrimary()
    {
        EditSession s;
        load(s, "|a|b|c"); // the last one is primary
        QCOMPARE(s.selections().primaryIndex(), size_t(2));
        s.insertText("x");
        QCOMPARE(s.selections().primaryIndex(), size_t(2));
        SHOWS(s, "x|ax|bx|c");
    }

    void selectionsAndCaretsMixed()
    {
        EditSession s;
        load(s, "[ab]c|d[ef]");
        s.insertText("_");
        SHOWS(s, "_|c_|d_|");
    }

    void backspaceAcrossManyCaretsAndOverlappingReach()
    {
        EditSession s;
        load(s, "ab|c|d");
        s.backspace();
        SHOWS(s, "a|d"); // the two deletions touch, nothing is deleted twice
        load(s, "abc|d|e");
        s.deleteWordBackward();
        SHOWS(s, "|e");
    }

    // ---- deleting ----

    void backspace()
    {
        EditSession s;
        load(s, "ab|c");
        s.backspace();
        SHOWS(s, "a|c");
        load(s, "a\n|b");
        s.backspace();
        SHOWS(s, "a|b");
        load(s, "|ab");
        QVERIFY(!s.backspace());
        load(s, "x[yz]w");
        s.backspace();
        SHOWS(s, "x|w");
        load(s, "\xE6\x97\xA5|"); // a three-byte character goes whole
        s.backspace();
        SHOWS(s, "|");
        QCOMPARE(s.buffer().size(), size_t(0));
    }

    void deleteForward()
    {
        EditSession s;
        load(s, "a|bc");
        s.deleteForward();
        SHOWS(s, "a|c");
        load(s, "a|\nb");
        s.deleteForward();
        SHOWS(s, "a|b");
        load(s, "ab|");
        QVERIFY(!s.deleteForward());
        load(s, "|\xF0\x9F\x98\x80x"); // an emoji goes whole
        s.deleteForward();
        SHOWS(s, "|x");
    }

    void wordDeletes()
    {
        EditSession s;
        load(s, "foo bar|");
        s.deleteWordBackward();
        SHOWS(s, "foo |");
        s.deleteWordBackward();
        SHOWS(s, "|");
        load(s, "|foo bar");
        s.deleteWordForward();
        SHOWS(s, "| bar");
        load(s, "a\n|b");
        s.deleteWordBackward(); // at a line start it takes the newline
        SHOWS(s, "a|b");
        load(s, "foo(|bar)");
        s.deleteWordBackward(); // punctuation is its own word
        SHOWS(s, "foo|bar)");
    }

    // ---- moving ----

    void leftAndRightCollapseASelectionToItsEdges()
    {
        EditSession s;
        load(s, "ab[cd]ef");
        s.move(EditSession::Move::Left, false);
        SHOWS(s, "ab|cdef");
        load(s, "ab[cd]ef");
        s.move(EditSession::Move::Right, false);
        SHOWS(s, "abcd|ef");
        load(s, "ab{cd}ef");
        s.move(EditSession::Move::Right, false);
        SHOWS(s, "abcd|ef");
        load(s, "a|b");
        s.move(EditSession::Move::Left, false);
        s.move(EditSession::Move::Left, false);
        SHOWS(s, "|ab");
        s.move(EditSession::Move::Right, false);
        s.move(EditSession::Move::Right, false);
        s.move(EditSession::Move::Right, false);
        SHOWS(s, "ab|");
    }

    void extendingKeepsTheAnchor()
    {
        EditSession s;
        load(s, "a|bcd");
        s.move(EditSession::Move::Right, true);
        s.move(EditSession::Move::Right, true);
        SHOWS(s, "a[bc]d");
        s.move(EditSession::Move::Left, true);
        s.move(EditSession::Move::Left, true);
        s.move(EditSession::Move::Left, true);
        SHOWS(s, "{a}bcd");
        QVERIFY(s.selections().primary().reversed());
    }

    void movesStepOverWholeCharacters()
    {
        EditSession s;
        load(s, "|\xC3\xA9\xE6\x97\xA5\xF0\x9F\x98\x80");
        s.move(EditSession::Move::Right, false);
        QCOMPARE(s.selections().primary().head, size_t(2));
        s.move(EditSession::Move::Right, false);
        QCOMPARE(s.selections().primary().head, size_t(5));
        s.move(EditSession::Move::Right, false);
        QCOMPARE(s.selections().primary().head, size_t(9));
        s.move(EditSession::Move::Left, false);
        QCOMPARE(s.selections().primary().head, size_t(5));
    }

    void upAndDownRememberTheColumnAcrossShortLines()
    {
        EditSession s;
        load(s, "abcdef\nab\nabcdef");
        s.setSelections(SelectionSet(Selection{4, 4, std::nullopt}));
        s.move(EditSession::Move::Down, false);
        SHOWS(s, "abcdef\nab|\nabcdef");
        s.move(EditSession::Move::Down, false);
        SHOWS(s, "abcdef\nab\nabcd|ef"); // back to column 4
        s.move(EditSession::Move::Up, false);
        s.move(EditSession::Move::Up, false);
        SHOWS(s, "abcd|ef\nab\nabcdef");
        // A move sideways forgets the wanted column.
        s.move(EditSession::Move::Down, false);
        SHOWS(s, "abcdef\nab|\nabcdef");
        s.move(EditSession::Move::Right, false);
        SHOWS(s, "abcdef\nab\n|abcdef");
        s.move(EditSession::Move::Up, false);
        SHOWS(s, "abcdef\n|ab\nabcdef"); // column 0, not the old column 4
    }

    void upOnTheFirstLineGoesToTheStartAndDownOnTheLastToTheEnd()
    {
        EditSession s;
        load(s, "ab\ncd|");
        s.move(EditSession::Move::Down, false);
        SHOWS(s, "ab\ncd|");
        s.move(EditSession::Move::Up, false);
        s.move(EditSession::Move::Up, false);
        SHOWS(s, "|ab\ncd");
    }

    void columnsCountCellsNotBytes()
    {
        EditSession s;
        // A wide character is two cells, so column 4 on the second line is after "ab" + one wide char...
        load(s, "\xE6\x97\xA5\xE6\x97\xA5xy\n12345678|");
        s.move(EditSession::Move::Up, false);
        // On the first line, cells: 2 + 2 + 1 + 1 = 6, so column 8 is past the end.
        QCOMPARE(s.selections().primary().head, size_t(8));
        s.move(EditSession::Move::Down, false);
        QCOMPARE(s.selections().primary().head, size_t(8 + 1 + 8)); // the goal column 8 comes back
        load(s, "\txy\n12345678|");
        s.setTabWidth(4);
        s.move(EditSession::Move::Up, false);
        SHOWS(s, "\txy|\n12345678"); // tab 4 cells + x + y = column 6
        s.move(EditSession::Move::Up, false);
        SHOWS(s, "|\txy\n12345678");
    }

    void pageMovesBySeveralLines()
    {
        EditSession s;
        load(s, "1\n2\n3\n4\n5\n6|");
        s.move(EditSession::Move::PageUp, false, 3);
        QCOMPARE(s.rope().lineOfOffset(s.selections().primary().head), size_t(2));
        s.move(EditSession::Move::PageDown, true, 10);
        QCOMPARE(s.selections().primary().head, s.buffer().size());
        QCOMPARE(s.selections().primary().anchor, s.rope().lineStart(2) + 1); // where the first move left it
    }

    void homeToggles()
    {
        EditSession s;
        load(s, "  foo|bar");
        s.move(EditSession::Move::LineStart, false);
        SHOWS(s, "  |foobar");
        s.move(EditSession::Move::LineStart, false);
        SHOWS(s, "|  foobar");
        s.move(EditSession::Move::LineStart, false);
        SHOWS(s, "  |foobar");
        s.move(EditSession::Move::LineEnd, false);
        SHOWS(s, "  foobar|");
        s.move(EditSession::Move::DocumentStart, true);
        SHOWS(s, "{  foobar}");
        s.move(EditSession::Move::DocumentEnd, false);
        SHOWS(s, "  foobar|");
    }

    void wordMoves()
    {
        EditSession s;
        load(s, "|foo.bar  baz\nqux");
        const char *forward[] = {"foo|.bar  baz\nqux", "foo.|bar  baz\nqux", "foo.bar|  baz\nqux",
                                 "foo.bar  baz|\nqux", "foo.bar  baz\n|qux", "foo.bar  baz\nqux|"};
        for (const char *expected : forward) {
            s.move(EditSession::Move::WordRight, false);
            SHOWS(s, expected);
        }
        const char *backward[] = {"foo.bar  baz\n|qux", "foo.bar  baz|\nqux", "foo.bar  |baz\nqux",
                                  "foo.|bar  baz\nqux", "foo|.bar  baz\nqux", "|foo.bar  baz\nqux"};
        for (const char *expected : backward) {
            s.move(EditSession::Move::WordLeft, false);
            SHOWS(s, expected);
        }
        QVERIFY(!QString::fromStdString(show(s)).isEmpty());
        load(s, "\xE6\x97\xA5\xE6\x9C\xAC x|"); // non-ASCII letters are word characters
        s.move(EditSession::Move::WordLeft, false);
        s.move(EditSession::Move::WordLeft, false);
        SHOWS(s, "|\xE6\x97\xA5\xE6\x9C\xAC x");
    }

    void selectAllAndCarets()
    {
        EditSession s;
        load(s, "a|b\ncd");
        s.selectAll();
        SHOWS(s, "[ab\ncd]");
        load(s, "ab|cd\nef\nghijkl");
        QVERIFY(s.addCaret(+1));
        SHOWS(s, "ab|cd\nef|\nghijkl"); // short line: caret at its end
        QVERIFY(s.addCaret(+1));
        SHOWS(s, "ab|cd\nef|\ngh|ijkl"); // the wanted column comes back
        QVERIFY(!s.addCaret(+1));
        QVERIFY(!s.addCaret(-1)); // the topmost is on the first line
        QCOMPARE(s.selections().size(), size_t(3));
        s.insertText("!");
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("ab!cd\nef!\ngh!ijkl"));
        load(s, "ab\ncd|");
        QVERIFY(s.addCaret(-1));
        SHOWS(s, "ab|\ncd|"); // column 2 of the line above
    }

    void nextOccurrence()
    {
        EditSession s;
        load(s, "foo bar foo|bar foo");
        QVERIFY(s.selectNextOccurrence()); // a caret: select the word
        SHOWS(s, "foo bar [foobar] foo");
        load(s, "x |foo y foo z foo");
        QVERIFY(s.selectNextOccurrence());
        SHOWS(s, "x [foo] y foo z foo");
        QVERIFY(s.selectNextOccurrence());
        SHOWS(s, "x [foo] y [foo] z foo");
        QVERIFY(s.selectNextOccurrence());
        QVERIFY(!s.selectNextOccurrence()); // all of them are selected
        QCOMPARE(s.selections().size(), size_t(3));
        s.insertText("bar");
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("x bar y bar z bar"));
        // Wraps round to find ones before.
        load(s, "foo a [foo]");
        QVERIFY(s.selectNextOccurrence());
        SHOWS(s, "[foo] a [foo]");
        load(s, "  | ");
        QVERIFY(!s.selectNextOccurrence()); // no word under the caret
    }

    // ---- newline and indentation ----

    void newlineKeepsTheIndentationBeforeTheCaret()
    {
        EditSession s;
        load(s, "    foo|bar");
        s.insertNewline();
        SHOWS(s, "    foo\n    |bar");
        load(s, "\t\tx|");
        s.insertNewline();
        SHOWS(s, "\t\tx\n\t\t|");
        load(s, "  |  x"); // only the part before the caret
        s.insertNewline();
        SHOWS(s, "  \n  |  x");
        load(s, "  a[bc]d");
        s.insertNewline();
        SHOWS(s, "  a\n  |d");
    }

    void elseLinesUpWithItsIf()
    {
        EditSession s;
        s.setIndentOpeners("{([");
        typeAtEnd(s, "if (x)\n    foo();\n    els", "e");
        QCOMPARE(textOf(s), QString("if (x)\n    foo();\nelse"));
        QCOMPARE(carets(s), std::vector<size_t>{size_t(textOf(s).size())});
        // nested, and after an else-if
        typeAtEnd(s, "    if (x)\n        foo();\n    else if (y)\n        bar();\n        els", "e");
        QCOMPARE(textOf(s), QString("    if (x)\n        foo();\n    else if (y)\n        bar();\n    else"));
        // something that is not an if chain is left alone
        typeAtEnd(s, "while (x)\n    els", "e");
        QCOMPARE(textOf(s), QString("while (x)\n    else"));
        // `else` after other text on the line is not touched
        typeAtEnd(s, "if (x)\n    foo(); els", "e");
        QCOMPARE(textOf(s), QString("if (x)\n    foo(); else"));
        typeAtEnd(s, "if (x) {\n} else if (y)\n    foo();\n    els", "e");
        QCOMPARE(textOf(s), QString("if (x) {\n} else if (y)\n    foo();\nelse"));
        // a line already where it belongs stays
        typeAtEnd(s, "if (x) {\n} els", "e");
        QCOMPARE(textOf(s), QString("if (x) {\n} else"));
        typeAtEnd(s, "if (x) {\n    foo();\n}\nels", "e");
        QCOMPARE(textOf(s), QString("if (x) {\n    foo();\n}\nelse"));
        // one undo step takes both the dedent and the letter back
        typeAtEnd(s, "if (x)\n    foo();\n    els", "e");
        QVERIFY(s.undo());
        QCOMPARE(textOf(s), QString("if (x)\n    foo();\n    els"));
    }
    void caseLinesUpWithTheCaseBefore()
    {
        EditSession s;
        s.setIndentOpeners("{([");
        typeAtEnd(s, "switch (x) {\n    case 1:\n        foo();\n        break;\n        case 2", ":");
        QCOMPARE(textOf(s), QString("switch (x) {\n    case 1:\n        foo();\n        break;\n    case 2:"));
        typeAtEnd(s, "switch (x) {\n    case 1:\n        break;\n        default", ":");
        QCOMPARE(textOf(s), QString("switch (x) {\n    case 1:\n        break;\n    default:"));
        // a nested switch's cases are not the ones to line up with
        typeAtEnd(s, "switch (x) {\n    case 1:\n        switch (y) {\n        case 2:\n            break;\n        }\n        case 3", ":");
        QVERIFY(textOf(s).endsWith("\n    case 3:"));
        // the first case, right after the switch, stays where Enter put it
        typeAtEnd(s, "switch (x) {\n    case 1", ":");
        QCOMPARE(textOf(s), QString("switch (x) {\n    case 1:"));
        // a colon elsewhere does nothing special
        typeAtEnd(s, "a ? b", ":");
        QCOMPARE(textOf(s), QString("a ? b:"));
    }
    void elseAndCaseNeedOpeners()
    {
        EditSession s; // no openers: plain text
        typeAtEnd(s, "if (x)\n    foo();\n    els", "e");
        QCOMPARE(textOf(s), QString("if (x)\n    foo();\n    else"));
    }
    void newlineAfterAnOpenerIndentsOneLevel()
    {
        EditSession s;
        s.setIndentOpeners("{([");
        place(s, "if (x) {", {8});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("if (x) {\n    "));
        QCOMPARE(carets(s), std::vector<size_t>{13});
        place(s, "    if (y) {  ", {16}); // spaces after it do not matter, and the indentation is kept
        s.insertNewline();
        QCOMPARE(textOf(s), QString("    if (y) {  \n        "));
        place(s, "f(", {2});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("f(\n    "));
        place(s, "a[", {2});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("a[\n    "));
        // the tab an indent unit of "\t" means
        s.setIndentUnit("\t");
        place(s, "\tx {", {4});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("\tx {\n\t\t"));
        s.setIndentUnit("  ");
        place(s, "x {", {3});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("x {\n  "));
    }
    void newlineOnlyIndentsAfterAnOpenerAtTheCaret()
    {
        EditSession s;
        s.setIndentOpeners("{([");
        place(s, "x = 1;", {6});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("x = 1;\n"));
        place(s, "}", {1}); // a closer is not an opener
        s.insertNewline();
        QCOMPARE(textOf(s), QString("}\n"));
        place(s, "if (x) { y", {10}); // the opener is not what is in front of the caret
        s.insertNewline();
        QCOMPARE(textOf(s), QString("if (x) { y\n"));
        place(s, "{ a", {1}); // text after the caret moves down with it
        s.insertNewline();
        QCOMPARE(textOf(s), QString("{\n     a"));
        place(s, "a {", {3});
        s.setSelections(SelectionSet({Selection{0, 3, std::nullopt}}, 0)); // a selection is replaced, then no opener is before it
        s.insertNewline();
        QCOMPARE(textOf(s), QString("\n"));
    }
    void newlineWithoutOpenersOnlyKeepsTheIndentation()
    {
        EditSession s; // prose, or a file that is not code
        place(s, "  if (x) {", {10});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("  if (x) {\n  "));
    }
    void newlineBetweenABracketPairGivesTheCloserALine()
    {
        EditSession s;
        s.setIndentOpeners("{([");
        place(s, "if (x) {}", {8});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("if (x) {\n    \n}"));
        QCOMPARE(carets(s), std::vector<size_t>{13}); // on the empty line between
        s.undo();
        QCOMPARE(textOf(s), QString("if (x) {}")); // one step
        QCOMPARE(carets(s), std::vector<size_t>{8});
        place(s, "  f() {}", {7});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("  f() {\n      \n  }"));
        QCOMPARE(carets(s), std::vector<size_t>{14});
        place(s, "f()", {2});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("f(\n    \n)"));
        QCOMPARE(carets(s), std::vector<size_t>{7});
        place(s, "{)", {1}); // not a pair
        s.insertNewline();
        QCOMPARE(textOf(s), QString("{\n    )"));
        QCOMPARE(carets(s), std::vector<size_t>{6});
    }
    void newlineWorksAtSeveralCarets()
    {
        EditSession s;
        s.setIndentOpeners("{([");
        place(s, "a {}\nb {", {3, 8});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("a {\n    \n}\nb {\n    "));
        QCOMPARE(carets(s), (std::vector<size_t>{8, 19}));
        s.undo();
        QCOMPARE(textOf(s), QString("a {}\nb {"));
    }
    void pythonColonOpensABlock()
    {
        EditSession s;
        s.setIndentOpeners("{([:");
        place(s, "def f():", {8});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("def f():\n    "));
        place(s, "x = {}", {5});
        s.insertNewline();
        QCOMPARE(textOf(s), QString("x = {\n    \n}")); // a pair, as in C
    }
    void aClosingBracketOnAnIndentLineTakesALevelOff()
    {
        EditSession s;
        s.setIndentOpeners("{([");
        place(s, "if (x) {\n    ", {13});
        s.insertText("}");
        QCOMPARE(textOf(s), QString("if (x) {\n}"));
        QCOMPARE(carets(s), std::vector<size_t>{10});
        place(s, "a {\n        ", {12}); // two levels: one comes off
        s.insertText("}");
        QCOMPARE(textOf(s), QString("a {\n    }"));
        place(s, "a {\n  ", {6}); // less than a level: all of it
        s.insertText(")");
        QCOMPARE(textOf(s), QString("a {\n)"));
        place(s, "a {\n\t\t", {6});
        s.insertText("]");
        QCOMPARE(textOf(s), QString("a {\n\t]"));
        place(s, "a {\n    x", {9}); // text before the caret: a plain character
        s.insertText("}");
        QCOMPARE(textOf(s), QString("a {\n    x}"));
        place(s, "a {\n    ", {8});
        s.insertText("x"); // and only a closer does it
        QCOMPARE(textOf(s), QString("a {\n    x"));
        place(s, "a {\n    ", {8});
        s.insertText("}}"); // typed one at a time: pasting two is just text
        QCOMPARE(textOf(s), QString("a {\n    }}"));
        place(s, "a {\n    ", {8});
        s.undo();
        place(s, "a {\n    ", {8});
        s.insertText("}");
        s.undo();
        QCOMPARE(textOf(s), QString("a {\n    ")); // one undo step
    }
    void aClosingBracketAtSeveralCarets()
    {
        EditSession s;
        s.setIndentOpeners("{([");
        place(s, "a\n    \nb\n    ", {6, 13});
        s.insertText("}");
        QCOMPARE(textOf(s), QString("a\n}\nb\n}"));
        QCOMPARE(carets(s), (std::vector<size_t>{3, 7}));
    }
    void aClosingBracketIsPlainWithoutOpeners()
    {
        EditSession s;
        place(s, "    ", {4});
        s.insertText("}");
        QCOMPARE(textOf(s), QString("    }"));
    }
    void theIndentationAFileHasIsDetected()
    {
        auto detect = [](const std::string &text) {
            EditSession s;
            s.reset(text);
            return EditSession::detectIndentUnit(s.rope());
        };
        QCOMPARE(QString::fromStdString(detect("a\n    b\n        c\n    d\n")), QString("    "));
        QCOMPARE(QString::fromStdString(detect("a\n  b\n    c\n  d\n")), QString("  "));
        QCOMPARE(QString::fromStdString(detect("a\n\tb\n\t\tc\n")), QString("\t"));
        QCOMPARE(QString::fromStdString(detect("a\nb\n")), QString()); // nothing indented: no say
        QCOMPARE(QString::fromStdString(detect("")), QString());
        // the stars of a block comment, and a line lined up under an argument, are not a level
        QCOMPARE(QString::fromStdString(detect("/*\n * x\n */\nf\n    g\n")), QString("    "));
        QCOMPARE(QString::fromStdString(detect("f(a,\n          b)\n    g\n")), QString("    "));
        // tabs and spaces mixed: the more common wins
        QCOMPARE(QString::fromStdString(detect("a\n\tb\n\tc\n    d\n")), QString("\t"));
        QCOMPARE(QString::fromStdString(detect("a\n\tb\n    c\n    d\n")), QString("    "));
        // blank lines of spaces do not count
        QCOMPARE(QString::fromStdString(detect("a\n   \n      \n    b\n")), QString("    "));
    }

    void tabInsertsToTheNextStopOrATab()
    {
        EditSession s;
        load(s, "ab|c");
        s.indent();
        SHOWS(s, "ab  |c"); // 4 wide: from column 2 to 4
        s.setIndentUnit("\t");
        s.indent();
        SHOWS(s, "ab  \t|c");
        s.setIndentUnit("    ");
        load(s, "[ab]c"); // within one line: replaces the selection
        s.indent();
        SHOWS(s, "    |c");
    }

    void tabOnSeveralLinesIndentsThem()
    {
        EditSession s;
        load(s, "a[b\n\ncd\ne]f");
        s.indent();
        SHOWS(s, "    a[b\n\n    cd\n    e]f"); // not the blank line; the selection stays on the same text
        s.outdent();
        SHOWS(s, "a[b\n\ncd\ne]f");
        QVERIFY(!s.outdent());
    }

    void indentIgnoresALineTheSelectionOnlyTouches()
    {
        EditSession s;
        load(s, "[a\nb\n]c");
        s.indent();
        SHOWS(s, "[    a\n    b\n]c");
    }

    void outdentTabsAndPartialSpaces()
    {
        EditSession s;
        load(s, "\tx|\n  y\n      z");
        s.setTabWidth(4);
        s.selectAll();
        s.outdent();
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("x\ny\n  z"));
        load(s, "      |z");
        s.outdent();
        SHOWS(s, "  |z");
    }

    void indentOfSeveralCaretsOnTheSameLine()
    {
        EditSession s;
        load(s, "|a|b\ncd");
        s.indent();
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("    a   b\ncd")); // each caret inserts up to its own tab stop
        QVERIFY(s.undo());
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("ab\ncd"));
    }

    // ---- clipboard ----

    void copyJoinsSelectionsAndFallsBackToLines()
    {
        EditSession s;
        load(s, "[ab]c[de]");
        auto copied = s.copyText();
        QCOMPARE(QString::fromStdString(copied.text), QString("ab\nde"));
        QVERIFY(!copied.lines);
        load(s, "ab|c\nde|f\nghi");
        copied = s.copyText();
        QCOMPARE(QString::fromStdString(copied.text), QString("abc\ndef\n"));
        QVERIFY(copied.lines);
        load(s, "a|b\nc|d\ne");
        s.addCaret(-1);
        load(s, "x|y|z"); // two carets on one line copy that line once
        QCOMPARE(QString::fromStdString(s.copyText().text), QString("xyz\n"));
    }

    void cutTakesSelectionsOrWholeLines()
    {
        EditSession s;
        load(s, "a[bc]d");
        auto cut = s.cut();
        QCOMPARE(QString::fromStdString(cut.text), QString("bc"));
        SHOWS(s, "a|d");
        load(s, "one\nt|wo\nthree");
        cut = s.cut();
        QCOMPARE(QString::fromStdString(cut.text), QString("two\n"));
        QVERIFY(cut.lines);
        SHOWS(s, "one\n|three");
        load(s, "one\ntwo|");
        cut = s.cut(); // the last line takes the newline before it
        QCOMPARE(QString::fromStdString(cut.text), QString("two\n"));
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("one"));
        load(s, "only|");
        s.cut();
        QCOMPARE(s.buffer().size(), size_t(0));
        QVERIFY(s.undo());
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("only"));
    }

    void pasteIntoSelectionsAndAcrossCarets()
    {
        EditSession s;
        load(s, "a[bc]d");
        s.paste("XY");
        SHOWS(s, "aXY|d");
        load(s, "|a|b|c");
        s.paste("1\n2\n3"); // three carets, three lines: one each
        SHOWS(s, "1|a2|b3|c");
        load(s, "|a|b");
        s.paste("1\n2\n3"); // not as many: all of it at each
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("1\n2\n3a1\n2\n3b"));
        load(s, "x|");
        QVERIFY(!s.paste(""));
    }

    void pasteWholeLinesGoesAboveTheLine()
    {
        EditSession s;
        load(s, "one\ntw|o\nthree");
        s.paste("new\n", true);
        SHOWS(s, "one\nnew\ntw|o\nthree");
        QVERIFY(s.undo());
        SHOWS(s, "one\ntw|o\nthree");
        // With a selection it is ordinary text.
        load(s, "one\n[tw]o");
        s.paste("new\n", true);
        SHOWS(s, "one\nnew\n|o");
    }

    // ---- history details ----

    void aMultiEditCommandIsOneUndoStep()
    {
        EditSession s;
        load(s, "a\nb\nc|");
        s.selectAll();
        s.indent();
        QVERIFY(s.undo());
        QCOMPARE(QString::fromStdString(s.buffer().text()), QString("a\nb\nc"));
        QVERIFY(!s.buffer().canUndo());
        SHOWS(s, "[a\nb\nc]");
    }

    void modifiedFlagFollowsUndo()
    {
        EditSession s;
        load(s, "ab|");
        QVERIFY(!s.buffer().isModified());
        s.insertText("c");
        QVERIFY(s.buffer().isModified());
        s.undo();
        QVERIFY(!s.buffer().isModified());
    }

    // ---- a reference model ----

    // Several carets, ASCII only, typing and deleting. The model edits a plain
    // string by hand and must end up with the same text and carets.
    void fuzzCaretsAgainstAReferenceModel()
    {
        for (unsigned seed = 1; seed <= 200; ++seed) {
            std::mt19937 rng(seed);
            std::string text;
            const size_t length = rng() % 20;
            for (size_t i = 0; i < length; ++i)
                text += "ab \n"[rng() % 4];
            EditSession s;
            s.reset(text);
            std::vector<size_t> carets; // the model
            std::vector<Selection> items;
            const size_t count = 1 + rng() % 4;
            for (size_t i = 0; i < count; ++i) {
                const size_t at = rng() % (text.size() + 1);
                items.push_back({at, at, std::nullopt});
            }
            s.setSelections(SelectionSet(items, 0));
            for (const Selection &sel : s.selections().items())
                carets.push_back(sel.head);

            std::vector<std::string> texts{text};
            for (int step = 0; step < 25; ++step) {
                std::string model = s.buffer().text();
                const int op = int(rng() % 5);
                if (op == 0) { // type a character
                    const char c = "xyz"[rng() % 3];
                    s.insertText(std::string_view(&c, 1));
                    for (size_t i = carets.size(); i-- > 0;)
                        model.insert(carets[i], 1, c);
                    for (size_t i = 0; i < carets.size(); ++i)
                        carets[i] += i + 1;
                } else if (op == 1) { // backspace
                    s.backspace();
                    std::vector<size_t> deleted;
                    for (size_t c : carets) {
                        if (c > 0)
                            deleted.push_back(c - 1);
                    }
                    std::sort(deleted.begin(), deleted.end());
                    deleted.erase(std::unique(deleted.begin(), deleted.end()), deleted.end());
                    for (size_t i = deleted.size(); i-- > 0;)
                        model.erase(deleted[i], 1);
                    for (size_t &c : carets)
                        c -= size_t(std::count_if(deleted.begin(), deleted.end(), [&](size_t d) { return d < c; }));
                } else if (op == 2) { // delete forward
                    s.deleteForward();
                    std::vector<size_t> deleted;
                    for (size_t c : carets) {
                        if (c < model.size())
                            deleted.push_back(c);
                    }
                    std::sort(deleted.begin(), deleted.end());
                    deleted.erase(std::unique(deleted.begin(), deleted.end()), deleted.end());
                    for (size_t i = deleted.size(); i-- > 0;)
                        model.erase(deleted[i], 1);
                    for (size_t &c : carets)
                        c -= size_t(std::count_if(deleted.begin(), deleted.end(), [&](size_t d) { return d < c; }));
                } else if (op == 3) { // left
                    s.move(EditSession::Move::Left, false);
                    for (size_t &c : carets)
                        c = c > 0 ? c - 1 : 0;
                } else { // right
                    s.move(EditSession::Move::Right, false);
                    for (size_t &c : carets)
                        c = std::min(c + 1, model.size());
                }
                std::sort(carets.begin(), carets.end());
                carets.erase(std::unique(carets.begin(), carets.end()), carets.end());

                QCOMPARE(QString::fromStdString(s.buffer().text()), QString::fromStdString(model));
                std::vector<size_t> actual;
                for (const Selection &sel : s.selections().items()) {
                    QVERIFY(sel.empty());
                    actual.push_back(sel.head);
                }
                QCOMPARE(actual, carets);
                texts.push_back(model);
            }
            // Undo all the way and redo all the way.
            while (s.undo()) {
            }
            QCOMPARE(QString::fromStdString(s.buffer().text()), QString::fromStdString(texts.front()));
            while (s.redo()) {
            }
            QCOMPARE(QString::fromStdString(s.buffer().text()), QString::fromStdString(texts.back()));
        }
    }

    // "abcdefgh" shown as two rows: "abcd" and, drawn two cells in, "efgh".
    static void showTwoIndentedRows(EditSession &s)
    {
        s.setRowFinder([](size_t offset, long rows, bool *moved) {
            const long current = offset >= 4 ? 1 : 0;
            const long target = std::clamp(current + rows, 0L, 1L);
            if (moved)
                *moved = target != current;
            return target == 0 ? EditSession::Row{0, 3, 0, 0} : EditSession::Row{4, 8, 4, 2};
        });
    }

    void upAndDownKeepTheColumnOnScreenOfIndentedRows()
    {
        EditSession s;
        load(s, "abcdefgh|");
        showTwoIndentedRows(s);
        s.move(EditSession::Move::DocumentStart, false);
        s.move(EditSession::Move::Right, false); // on screen column 1
        s.move(EditSession::Move::Down, false);
        QCOMPARE(s.selections().primary().head, size_t(4)); // left of the indent: the row's start
        s.move(EditSession::Move::DocumentStart, false);
        for (int i = 0; i < 3; ++i)
            s.move(EditSession::Move::Right, false); // column 3
        s.move(EditSession::Move::Down, false);
        QCOMPARE(s.selections().primary().head, size_t(5)); // 3 - 2 = one cell into "efgh"
        s.move(EditSession::Move::DocumentStart, false);
        for (int i = 0; i < 5; ++i)
            s.move(EditSession::Move::Right, false); // offset 5, with no goal column yet
        s.move(EditSession::Move::Up, false);        // screen column 3
        QCOMPARE(s.selections().primary().head, size_t(3));
        s.move(EditSession::Move::Down, false); // the goal column of 3 is kept: back to offset 5
        QCOMPARE(s.selections().primary().head, size_t(5));
    }

    void homeAndEndGoToTheEndsOfTheRow()
    {
        EditSession s;
        load(s, "abcdefghij|");
        // Rows of 4 cells: abcd | efgh | ij
        s.setRowFinder([&s](size_t offset, long rows, bool *moved) {
            const std::vector<EditSession::Row> all{{0, 3, 0}, {4, 7, 4}, {8, 10, 8}};
            size_t current = 0;
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].start <= offset)
                    current = i;
            const long target = std::clamp(long(current) + rows, 0L, 2L);
            if (moved)
                *moved = size_t(target) != current;
            return all[size_t(target)];
        });
        auto at = [&](size_t offset) {
            s.selectAll();
            s.move(EditSession::Move::DocumentStart, false);
            for (size_t i = 0; i < offset; ++i)
                s.move(EditSession::Move::Right, false);
        };
        at(6);
        s.move(EditSession::Move::LineStart, false);
        QCOMPARE(s.selections().primary().head, size_t(4));
        s.move(EditSession::Move::LineStart, false); // stays: it is the start of the row
        QCOMPARE(s.selections().primary().head, size_t(4));
        at(5);
        s.move(EditSession::Move::LineEnd, false);
        QCOMPARE(s.selections().primary().head, size_t(7));
        at(9);
        s.move(EditSession::Move::LineEnd, false); // the last row ends where the line does
        QCOMPARE(s.selections().primary().head, size_t(10));
        at(9);
        s.move(EditSession::Move::LineStart, false);
        QCOMPARE(s.selections().primary().head, size_t(8));
        // The first row keeps the first-non-blank behavior.
        at(2);
        s.move(EditSession::Move::LineStart, false);
        QCOMPARE(s.selections().primary().head, size_t(0));
        // With a selection extending.
        at(5);
        s.move(EditSession::Move::LineEnd, true);
        QCOMPARE(s.selections().primary().start(), size_t(5));
        QCOMPARE(s.selections().primary().end(), size_t(7));
    }

    void wrappedRowsMoveByRow()
    {
        EditSession s;
        load(s, "abcdefghij\nxy|");
        // Rows of 4 cells: abcd | efgh | ij | xy
        s.setRowFinder([&s](size_t offset, long rows, bool *moved) {
            const Rope &rope = s.rope();
            struct R { size_t start, end, column; };
            std::vector<R> all;
            for (size_t line = 0; line < rope.lineCount(); ++line) {
                const size_t ls = rope.lineStart(line);
                const std::string text = rope.substr(ls, rope.lineEnd(line) - ls);
                const auto breaks = wrap::breaksOf(text, 4, 4);
                size_t from = 0;
                size_t col = 0;
                for (const auto &b : breaks) {
                    all.push_back({ls + from, ls + b.byte - 1, col});
                    from = b.byte;
                    col = b.column;
                }
                all.push_back({ls + from, ls + text.size(), col});
            }
            size_t current = 0;
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].start <= offset)
                    current = i;
            const long target = std::clamp(long(current) + rows, 0L, long(all.size()) - 1);
            if (moved)
                *moved = size_t(target) != current;
            return EditSession::Row{all[size_t(target)].start, all[size_t(target)].end, all[size_t(target)].column};
        });
        s.selectAll();
        s.move(EditSession::Move::DocumentStart, false);
        s.move(EditSession::Move::Right, false);
        s.move(EditSession::Move::Right, false); // column 2 of row 0
        s.move(EditSession::Move::Down, false);
        QCOMPARE(s.selections().primary().head, size_t(6)); // g
        s.move(EditSession::Move::Down, false);
        QCOMPARE(s.selections().primary().head, size_t(10)); // end of "ij": clamped to the row
        s.move(EditSession::Move::Down, false);
        QCOMPARE(s.selections().primary().head, size_t(13)); // "xy": column 2 is its end
        s.move(EditSession::Move::Down, false);              // last row: end of it
        QCOMPARE(s.selections().primary().head, size_t(13));
        s.move(EditSession::Move::Up, false);
        QCOMPARE(s.selections().primary().head, size_t(10));
        s.move(EditSession::Move::PageUp, false, 10);
        QCOMPARE(s.selections().primary().head, size_t(2));
        QVERIFY(s.addCaret(+1));
        QCOMPARE(s.selections().items().back().head, size_t(6));
    }

    void aVeryLongLineIsReadInWindows()
    {
        EditSession s;
        const std::string word(30000, 'a');
        load(s, word + " end\nshort");
        // Put the caret in the middle of the long word.
        s.move(EditSession::Move::LineStart, false);
        for (int i = 0; i < 25000; ++i)
            s.move(EditSession::Move::Right, false);
        QCOMPARE(s.selections().primary().head, size_t(25000));
        s.move(EditSession::Move::WordRight, false);
        QCOMPARE(s.selections().primary().head, size_t(30000));
        s.move(EditSession::Move::WordLeft, false);
        const size_t back = s.selections().primary().head;
        QVERIFY(back < 30000 && back >= 30000 - 9000); // the start of the word is out of the window
        // The goal column survives Down and Up across a line that is much shorter.
        load(s, std::string(50000, 'b') + "\nxy");
        s.move(EditSession::Move::LineStart, false);
        for (int i = 0; i < 40000; ++i)
            s.move(EditSession::Move::Right, false);
        s.move(EditSession::Move::Down, false);
        QCOMPARE(s.selections().primary().head, size_t(50000 + 1 + 2));
        s.move(EditSession::Move::Up, false);
        QCOMPARE(s.selections().primary().head, size_t(40000));
    }
};

QTEST_APPLESS_MAIN(tst_EditSession)
#include "tst_EditSession.moc"
