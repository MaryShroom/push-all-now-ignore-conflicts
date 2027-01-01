#pragma once

#include "SelectionSet.h"
#include "TextBuffer.h"

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

// Editing as an editor does it: a TextBuffer, the selections in it (any number,
// see SelectionSet), and the commands a keyboard and clipboard map to. No Qt, so
// every behaviour is tested without a window.
//
// - A command acts on every selection at once, so multi-cursor editing is just
//   the case of more than one selection. All the edits of one command are one
//   undo step. Typing, backspace and delete with a single caret coalesce the
//   way TextBuffer says; with several carets each keystroke is its own step.
// - Undo and redo put the selections back as they were before or after the
//   step, not just somewhere near the change.
// - Moving the selections (any move, or setSelections from the mouse) ends the
//   current typing step, so typing in two places is two undo steps.
// - Text is '\n' separated. Offsets are bytes on character boundaries.
class EditSession
{
public:
    explicit EditSession(std::string_view text = {}) : m_buffer(text) {}

    TextBuffer &buffer() { return m_buffer; }
    const TextBuffer &buffer() const { return m_buffer; }
    const Rope &rope() const { return m_buffer.rope(); }
    const SelectionSet &selections() const { return m_selections; }

    // Replaces the text, forgets history, puts one caret at the start.
    void reset(std::string_view text);
    // Used when the view changes the selection (mouse, a program). Offsets are
    // pulled into the text and onto character boundaries.
    void setSelections(SelectionSet selections);

    // How a tab character is measured, and what one level of indentation is.
    void setTabWidth(int width) { m_tabWidth = width < 1 ? 1 : width; }
    int tabWidth() const { return m_tabWidth; }
    // "\t", or some spaces.
    void setIndentUnit(std::string unit) { m_indentUnit = unit.empty() ? std::string("    ") : std::move(unit); }
    const std::string &indentUnit() const { return m_indentUnit; }
    // Smart indentation, for code: Enter after one of `openers` (the last character before
    // the caret on the line) indents one level deeper, and Enter between an opener and its
    // closer puts the closer on a line of its own. Typing a closing bracket on a line
    // that is only indentation takes one level back off. Empty: Enter only keeps the
    // indentation of the line, and nothing is taken off.
    void setIndentOpeners(std::string openers) { m_openers = std::move(openers); }
    const std::string &indentOpeners() const { return m_openers; }
    // What a text indents with: "\t" if its indented lines start with tabs, otherwise the
    // smallest indentation seen (2 to 8 spaces) among the first lines that have one.
    // Empty when no line is indented.
    static std::string detectIndentUnit(const Rope &rope);

    // Up, Down, PageUp, PageDown and addCaret move by rows on screen. A row is
    // not always a line: folding hides lines, and soft wrap cuts a line into
    // several rows. The view says where the rows are: `start` and `end` are the
    // offsets of the first and last place a caret can be on it, and
    // `startColumn` is the column of `start` in its line (0 unless the row is
    // a continuation of a wrapped line). findRow(offset, rows, moved) is the row
    // `rows` below (above, when negative) the row that has `offset`; 0 is that
    // row itself. It stops at the first and last row and then `*moved` is false.
    // Without one, every line is a row.
    struct Row {
        size_t start = 0;
        size_t end = 0;
        size_t startColumn = 0;
        // Cells the row's text is drawn in from the left edge: a wrapped line's
        // continuation rows are indented like the line itself. Up and Down keep
        // the column as it is on screen, so they count this in.
        size_t indent = 0;
    };
    using RowFinder = std::function<Row(size_t offset, long rows, bool *moved)>;
    void setRowFinder(RowFinder finder) { m_rowFinder = std::move(finder); }

    // ---- moving ----
    enum class Move {
        Left,
        Right,
        Up,
        Down,
        WordLeft,
        WordRight,
        LineStart, // first press: first non-blank; again: column 0. On a wrapped
                   // line's continuation row: the start of that row
        LineEnd,   // the end of the row (of the line, without wrap or on its last row)
        DocumentStart,
        DocumentEnd,
        PageUp,   // `lines` lines up
        PageDown,
    };
    // With `extend`, the anchors stay and only the heads move.
    void move(Move how, bool extend, size_t lines = 1);
    void selectAll();
    // Adds a caret one line above the topmost (delta < 0) or below the lowest
    // selection, at the same column. False at the first or last line.
    bool addCaret(int lineDelta);
    // With a caret: selects the word. With a selection: adds the next place
    // that text occurs (wrapping round) as a new selection. False if none.
    bool selectNextOccurrence();

    // ---- editing; each returns whether the text changed ----
    bool insertText(std::string_view text); // typed text: replaces selections
    bool insertNewline();                   // keeps the indentation of the line
    bool backspace();
    bool deleteForward();
    bool deleteWordBackward();
    bool deleteWordForward();
    bool indent();  // Tab
    bool outdent(); // Shift+Tab

    // Replaces several places at once: `start` and `length` are in the text as
    // it is now, the ranges are in ascending order and do not overlap. All of it
    // is one undo step (find and replace all). The selection becomes a caret
    // after the last replacement. False when `edits` is empty.
    struct RangeEdit {
        size_t start = 0;
        size_t length = 0;
        std::string text;
    };
    bool replaceRanges(const std::vector<RangeEdit> &edits);

    // ---- clipboard ----
    struct ClipboardText {
        std::string text;
        // The text is whole lines taken because nothing was selected. Pasting it
        // with nothing selected puts it above the line, not into it.
        bool lines = false;
    };
    ClipboardText copyText() const;
    ClipboardText cut();
    // One selection per piece when there are as many lines as selections, else
    // the whole text at each selection.
    bool paste(std::string_view text, bool lines = false);

    // ---- history ----
    bool undo();
    bool redo();

private:
    struct Intent {
        size_t start = 0;
        size_t length = 0;
        std::string text;
    };
    struct StepSelections {
        SelectionSet before;
        SelectionSet after;
    };

    static size_t mapOffset(const std::vector<Intent> &intents, size_t offset, bool stayBefore);
    SelectionSet cursorsAfter(const std::vector<Intent> &intents) const;
    void commit(const std::vector<Intent> &intents, SelectionSet after);
    void restore(SelectionSet selections);
    size_t wordBoundary(size_t offset, bool forward) const;
    size_t headForMove(const Selection &s, Move how, size_t lines, std::optional<size_t> *goal) const;
    Row findRow(size_t offset, long rows, bool *moved) const;
    size_t offsetInRow(const Row &row, size_t column) const;
    size_t screenColumn(const Row &row, size_t offset) const;
    size_t columnAt(size_t offset) const;
    size_t offsetAtColumn(size_t line, size_t column) const;
    void finishMove(std::vector<Selection> items);

    TextBuffer m_buffer;
    SelectionSet m_selections;
    RowFinder m_rowFinder;
    int m_tabWidth = 4;
    std::string m_indentUnit = "    ";
    std::string m_openers;
    std::unordered_map<uint64_t, StepSelections> m_history;
};
