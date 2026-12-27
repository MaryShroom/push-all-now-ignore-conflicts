#pragma once

#include "Rope.h"

#include <cstddef>
#include <vector>

// A stretch of lines that can be folded: the lines after `header` up to and
// including `last` are hidden while it is folded. `header` stays on screen.
struct FoldRange {
    size_t header = 0;
    size_t last = 0;
    bool operator==(const FoldRange &) const = default;
};

// Which lines are hidden by folds, and how that turns buffer lines into rows
// on screen (display rows) and back. No Qt.
//
// Folds may be given nested or overlapping: a fold that starts inside another
// one is not on screen, so it is ignored for as long as the outer one is
// folded. What is left is sorted and cannot overlap, and a prefix count of
// hidden lines makes every question a binary search.
class FoldMap
{
public:
    // `folds` in any order. Ranges with no hidden line (last <= header) are dropped.
    void set(std::vector<FoldRange> folds);

    bool empty() const { return m_folds.empty(); }
    // The folds that count, sorted by header.
    const std::vector<FoldRange> &folds() const { return m_folds; }

    size_t hiddenLines() const { return m_hiddenBefore.back(); }
    // Rows on screen for a text of `lineCount` lines.
    size_t displayCount(size_t lineCount) const;
    // The row of a line. A hidden line has the row of the header that hides it.
    size_t displayOfLine(size_t line) const;
    // The line shown on a row. Never a hidden line.
    size_t lineOfDisplay(size_t row) const;
    bool isHidden(size_t line) const { return hiddenBy(line) != nullptr; }
    // The fold that hides `line`, if any.
    const FoldRange *hiddenBy(size_t line) const;
    // The fold whose header is `line`, if any.
    const FoldRange *startingAt(size_t line) const;
    // `steps` rows up or down from `line`, as a line. Stays put at either end.
    size_t moveRows(size_t line, bool up, size_t steps, size_t lineCount) const;

private:
    std::vector<FoldRange> m_folds;
    std::vector<size_t> m_hiddenBefore{0}; // [i]: lines hidden by folds [0, i); one longer than m_folds
};

// Foldable ranges by indentation, for text that has no grammar: a line that is
// followed by more indented lines can fold them (blank lines do not count and
// do not end a range). Sorted by header; nested ranges are included.
std::vector<FoldRange> foldsByIndentation(const Rope &rope, int tabWidth);
