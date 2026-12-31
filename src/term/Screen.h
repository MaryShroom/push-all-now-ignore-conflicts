#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

// A terminal screen: the grid of cells a program draws on, the scrollback, and
// the parser that turns the bytes a program writes (text and escape sequences
// of the xterm family) into changes to that grid. No widgets and no Qt, so all
// of it can be tested by feeding bytes in and reading cells out.
namespace term {

struct Color {
    enum class Kind : uint8_t { Default, Index, Rgb };
    Kind kind = Kind::Default;
    uint8_t r = 0; // the palette index for Kind::Index
    uint8_t g = 0;
    uint8_t b = 0;
    bool operator==(const Color &) const = default;
    static Color index(int i) { return Color{Kind::Index, uint8_t(i), 0, 0}; }
    static Color rgb(int r, int g, int b) { return Color{Kind::Rgb, uint8_t(r), uint8_t(g), uint8_t(b)}; }
};

enum AttrFlag : uint16_t {
    Bold = 1,
    Dim = 2,
    Italic = 4,
    Underline = 8,
    Inverse = 16,
    Strike = 32,
    Blink = 64,
    Hidden = 128,
};

struct Attr {
    Color fg;
    Color bg;
    uint16_t flags = 0;
    bool operator==(const Attr &) const = default;
};

struct Cell {
    char32_t ch = U' ';
    Attr attr;
    uint8_t width = 1; // 2: the left half of a wide character; 0: its right half
    uint32_t link = 0; // OSC 8 hyperlink: 0 none, else linkTarget(link)
    bool operator==(const Cell &) const = default;
};

struct Line {
    std::vector<Cell> cells;
    bool wrapped = false; // the text goes on in the next line (it was wrapped, not ended)
};

enum class CursorStyle { Block, Underline, Bar };
enum class MouseMode { None, Press, Drag, Motion }; // 1000, 1002, 1003

// Columns a character takes up: 0 (combining), 1 or 2 (wide). An approximation
// of wcwidth covering the common scripts and emoji.
int charWidth(char32_t cp);

class Screen
{
public:
    explicit Screen(int cols = 80, int rows = 24, size_t scrollbackLimit = 10000);

    // Bytes from the program. Safe with anything, including a sequence cut in
    // two between calls.
    void feed(const char *data, size_t size);
    void feed(const std::string &s) { feed(s.data(), s.size()); }

    void resize(int cols, int rows);
    int cols() const { return m_cols; }
    int rows() const { return m_rows; }

    // The grid as it is shown (row 0 at the top).
    const Cell &cell(int row, int col) const;
    // Scrollback plus the grid as one list of lines: 0 is the oldest. The
    // alternate screen has no scrollback.
    size_t lineCount() const { return scrollbackSize() + size_t(m_rows); }
    const Line &line(size_t index) const;
    size_t scrollbackSize() const { return m_alt ? 0 : m_scrollback.size(); }
    void clearScrollback() { m_scrollback.clear(); ++m_generation; }

    int cursorRow() const { return m_cursor.row; }
    int cursorCol() const { return m_cursor.col; }
    bool cursorVisible() const { return m_cursorVisible; }
    CursorStyle cursorStyle() const { return m_cursorStyle; }

    // What the program has switched on.
    bool appCursorKeys() const { return m_appCursorKeys; }
    bool appKeypad() const { return m_appKeypad; }
    bool bracketedPaste() const { return m_bracketedPaste; }
    bool focusEvents() const { return m_focusEvents; }
    MouseMode mouseMode() const { return m_mouseMode; }
    bool mouseSgr() const { return m_mouseSgr; }
    bool altScreen() const { return m_alt; }

    const std::string &title() const { return m_title; }
    // The address of a hyperlink a program wrote (OSC 8); empty for 0 or unknown.
    const std::string &linkTarget(uint32_t id) const;
    // Bumped by every change to what is shown; a view repaints when it moves.
    uint64_t generation() const { return m_generation; }

    // The text from (row, col) to (row, col), both ends included, rows counted as
    // in line(). Trailing blanks of a line are dropped and a line that was
    // wrapped is joined to the next without a line break.
    std::string text(size_t fromLine, int fromCol, size_t toLine, int toCol) const;

    // Answers for the program (cursor position reports and so on): written back
    // to the pty.
    std::function<void(const std::string &)> onReply;
    std::function<void()> onTitleChanged;
    std::function<void()> onBell;
    // A program asked for text to be put on the clipboard (OSC 52). `targets` is what it
    // named ("c" clipboard, "p" / "s" selection, empty for the default); `text` is
    // UTF-8, at most 1 MiB. Reading the clipboard back is not supported.
    std::function<void(const std::string &targets, std::string &&text)> onClipboard;

private:
    struct Saved {
        int row = 0;
        int col = 0;
        Attr attr;
        bool wrapNext = false;
        bool origin = false;
        int charset = 0;
        char g0 = 'B';
        char g1 = 'B';
    };
    struct Cursor {
        int row = 0;
        int col = 0;
    };

    // parser
    enum class State { Ground, Escape, EscapeIntermediate, Csi, CsiIgnore, Osc, StringIgnore, StringIgnoreEsc, OscEsc, Charset };
    void feedByte(unsigned char c);
    void ground(unsigned char c);
    void control(unsigned char c);
    void escape(unsigned char c);
    void csiByte(unsigned char c);
    void dispatchCsi(unsigned char final);
    void dispatchOsc();
    void dispatchClipboard(size_t firstSemicolon);
    void sgr();
    void setMode(bool on);
    void setPrivateMode(int mode, bool on);
    void reply(const std::string &s) const;
    int param(size_t i, int fallback) const;

    // grid
    Line &gridLine(int row) { return m_rowsData[size_t(row)]; }
    const Line &gridLine(int row) const { return m_rowsData[size_t(row)]; }
    Line blankLine() const;
    Cell blankCell() const;
    void put(char32_t cp);
    void lineFeed();
    void reverseIndex();
    void carriageReturn() { m_cursor.col = 0; m_wrapNext = false; }
    void scrollUp(int top, int bottom, int n);
    void scrollDown(int top, int bottom, int n);
    void moveTo(int row, int col);
    void eraseCells(int row, int from, int to); // [from, to)
    void eraseInDisplay(int mode);
    void eraseInLine(int mode);
    void insertLines(int n);
    void deleteLines(int n);
    void insertChars(int n);
    void deleteChars(int n);
    void tab(int n);
    void backTab(int n);
    void saveCursor();
    void restoreCursor();
    void enterAlt(bool saveCursorToo);
    void leaveAlt(bool restoreCursorToo);
    void fixWideAt(int row, int col);
    void reset();
    int originTop() const { return m_origin ? m_top : 0; }
    int originBottom() const { return m_origin ? m_bottom : m_rows - 1; }
    void touch() { ++m_generation; }

    int m_cols;
    int m_rows;
    size_t m_scrollbackLimit;
    std::vector<Line> m_rowsData;     // the grid shown
    std::vector<Line> m_otherRows;    // the other of main / alternate
    std::deque<Line> m_scrollback;    // main screen only
    bool m_alt = false;
    bool m_noScrollback = false; // set while deleting lines, which are not scrolled off

    Cursor m_cursor;
    bool m_wrapNext = false;
    Attr m_attr;
    uint32_t m_link = 0;                    // the OSC 8 link new text belongs to
    std::vector<std::string> m_links;       // id - 1 -> address
    int m_top = 0;
    int m_bottom = 0;
    std::vector<bool> m_tabs;
    Saved m_saved;       // DECSC / DECRC
    Saved m_savedMain;   // cursor kept while the alternate screen is up
    char m_g0 = 'B';
    char m_g1 = 'B';
    int m_charset = 0;   // 0: G0, 1: G1
    bool m_origin = false;
    bool m_autoWrap = true;
    bool m_insertMode = false;
    bool m_cursorVisible = true;
    CursorStyle m_cursorStyle = CursorStyle::Block;
    bool m_appCursorKeys = false;
    bool m_appKeypad = false;
    bool m_bracketedPaste = false;
    bool m_focusEvents = false;
    MouseMode m_mouseMode = MouseMode::None;
    bool m_mouseSgr = false;
    char32_t m_lastChar = 0;
    std::string m_title;
    uint64_t m_generation = 0;

    // parser state
    State m_state = State::Ground;
    uint32_t m_utf8 = 0;
    int m_utf8Left = 0;
    std::vector<int> m_params;       // -1: left out
    std::vector<bool> m_colon;       // separator before param i was ':'
    bool m_paramOpen = false;
    char m_csiPrefix = 0;            // '?', '>', '<', '='
    char m_csiIntermediate = 0;
    char m_charsetSlot = 0;          // '(' or ')'
    std::string m_osc;
    bool m_oscOverflow = false; // the string did not fit and was cut
};

} // namespace term
