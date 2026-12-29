#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

// Soft wrap of one line of text onto rows of at most `columns` cells. No Qt.
//
// A row ends before a character that does not fit. If the row has a place where
// a break is allowed (after a space or tab, after a hyphen, after a wide East
// Asian character) the row ends there, so words stay whole; if the word is
// longer than a row, it is cut where it overflows. Continuation rows are
// indented as far as the line itself is (its leading spaces and tabs, at most
// half a row), so wrapped text stays under the text it belongs to; they hold
// that many cells fewer. Combining marks stay with
// their character, and a wide character is never split. A character wider than
// the row (a tab on a very narrow row) sits alone on it.
namespace wrap {

// The start of a continuation row: the byte in the line and its column (counted
// from the start of the line, as tabs need).
struct Break {
    size_t byte = 0;
    size_t column = 0;
    bool operator==(const Break &) const = default;
};

// How many cells a continuation row of `line` is indented: the width of its
// leading blanks, at most columns / 2.
size_t indentOf(std::string_view line, size_t columns, int tabWidth);

// The breaks of `line` (no newline in it), in order. A line that fits has none.
std::vector<Break> breaksOf(std::string_view line, size_t columns, int tabWidth);

// How many rows the line takes: breaksOf(...).size() + 1, without the vector.
size_t rowCount(std::string_view line, size_t columns, int tabWidth);

} // namespace wrap
