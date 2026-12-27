#pragma once

#include "FoldMap.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// Which rows on screen belong to which lines, when a line can take several
// rows (soft wrap) and folded lines take none. Rows count from 0 at the top of
// the text. No Qt.
//
// Every line has a wrap count (rows it takes when it is shown, at least 1)
// and may be hidden by a fold. A prefix sum over the lines answers both ways:
// the first row of a line, and the line and which of its rows a row is.
// Changing the count of one line costs a pass over the lines after it, which is
// a few milliseconds for a million lines; a keystroke only does that when the
// number of rows or lines changed.
class RowIndex
{
public:
    // All lines at once, none hidden.
    void assign(std::vector<uint32_t> wrapCounts);
    // `oldSpan` lines starting at `line` are replaced by lines with these counts.
    // Lines after the span keep their hidden flags; the new ones are shown.
    void replace(size_t line, size_t oldSpan, const std::vector<uint32_t> &wrapCounts);
    // The lines that folds hide (header + 1 .. last of each).
    void setHidden(const std::vector<FoldRange> &folds);

    size_t lines() const { return m_wrap.size(); }
    size_t rows() const { return m_prefix.back(); }
    uint32_t wrapCount(size_t line) const { return m_wrap[line]; }
    bool hidden(size_t line) const { return m_hidden[line] != 0; }
    // Rows before the line. A hidden line has the row the next shown line has.
    size_t firstRow(size_t line) const { return m_prefix[line]; }
    // The shown line that has `row`, and which of its rows that is. A row past
    // the end is clamped to the last row.
    size_t lineOfRow(size_t row, size_t *sub = nullptr) const;
    // Sets the wrap count of one line (when only that line changed).
    void setWrapCount(size_t line, uint32_t count);

private:
    void rebuildFrom(size_t line);

    std::vector<uint32_t> m_wrap;
    std::vector<uint8_t> m_hidden;
    std::vector<size_t> m_prefix{0}; // m_prefix[i]: rows of lines [0, i); one longer than m_wrap
};
