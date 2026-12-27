#pragma once

#include "Rope.h"

#include <cstddef>

// Columns (see CellLayout.h) of text that is in a Rope, read in place, so a
// line of many megabytes costs a pass over it and no copy.
namespace cell {

// The column at `offset`, for a line that starts at `lineStart`.
size_t columnOfOffset(const Rope &rope, size_t lineStart, size_t offset, int tabWidth);
// Cells of the whole line.
size_t lineColumnsOf(const Rope &rope, size_t line, int tabWidth);
// The offset of the character that covers `column`, for a line that starts at
// `lineStart` and ends at `lineEnd`; `lineEnd` when the line is shorter.
size_t offsetOfColumn(const Rope &rope, size_t lineStart, size_t lineEnd, size_t column, int tabWidth);

} // namespace cell
