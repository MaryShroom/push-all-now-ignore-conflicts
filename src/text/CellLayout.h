#pragma once

#include <cstddef>
#include <string_view>

// How text maps onto a grid of equal cells, the way a terminal or a monospace
// editor lays it out. No Qt, so it is easy to test.
//
// - Most characters take one cell. East Asian wide characters and emoji take
//   two. Combining marks and zero-width characters take none: they ride on the
//   character before them.
// - A tab moves to the next multiple of the tab width.
// - Control characters take one cell (they are drawn as a visible symbol).
// - Invalid UTF-8 is read one byte at a time and counts as U+FFFD, one cell.
// - A "line" is the text of one line without its '\n'. Columns count cells.
namespace cell {

struct Decoded {
    char32_t codePoint = 0;
    size_t length = 0; // bytes used, at least 1
};

// Reads the character at byte `index`, which must be inside `text`.
Decoded decode(std::string_view text, size_t index);

// Cells taken by a code point: 0, 1 or 2. Tabs are not handled here.
int width(char32_t codePoint);

// Cells taken by a character that starts at `column`.
inline size_t advance(char32_t codePoint, size_t column, int tabWidth)
{
    if (codePoint == '\t')
        return static_cast<size_t>(tabWidth) - column % static_cast<size_t>(tabWidth);
    return static_cast<size_t>(width(codePoint));
}

// The symbol to draw for a character: control characters become their visible
// "control picture" (U+2400 block), everything else is itself.
char32_t displayCharacter(char32_t codePoint);

// Total cells of a line. For a piece that does not start the line (a row of
// wrapped text), `startColumn` is the column its first character is at, which
// matters for tabs; the result is then the column after the last character.
size_t lineColumns(std::string_view line, int tabWidth, size_t startColumn = 0);

// The column where the character at `byteIndex` starts. A byteIndex at or past
// the end gives lineColumns().
size_t columnOfByte(std::string_view line, size_t byteIndex, int tabWidth, size_t startColumn = 0);

// The byte index of the character that covers `column`. For a column inside a
// wide character or a tab that is the character's start. Past the end of the
// line it is line.size().
size_t byteOfColumn(std::string_view line, size_t column, int tabWidth, size_t startColumn = 0);

} // namespace cell
