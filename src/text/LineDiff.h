#pragma once

#include "Rope.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace diff {

// A hash of every line of the text, in order. A text with n newlines has n + 1
// lines, the last one possibly empty, like Rope's.
std::vector<uint64_t> lineHashes(const Rope &rope);

// Old lines [oldStart, oldStart + oldCount) became new lines
// [newStart, newStart + newCount). Either count can be zero (a pure insertion
// or deletion), never both.
struct Hunk {
    size_t oldStart = 0;
    size_t oldCount = 0;
    size_t newStart = 0;
    size_t newCount = 0;
    bool operator==(const Hunk &) const = default;
};

// The line changes from `before` to `after`, in order, found with Myers'
// algorithm after trimming what the two share at both ends. A very different
// pair (more than maxEdits lines added and removed) gives one hunk for
// everything in between instead of the exact answer.
std::vector<Hunk> diffLines(const std::vector<uint64_t> &before, const std::vector<uint64_t> &after,
                            size_t maxEdits = 1000);

enum class ChangeKind { Added, Modified, Deleted };

// What to show in a gutter. Added and Modified cover `lineCount` lines of the
// new text from `firstLine`. Deleted has lineCount 0 and says that lines were
// removed just above `firstLine` (which is the line count, for the end of the text).
struct ChangeMark {
    size_t firstLine = 0;
    size_t lineCount = 0;
    ChangeKind kind = ChangeKind::Added;
    bool operator==(const ChangeMark &) const = default;
};

// Sorted by firstLine. Where a hunk replaces old lines with new ones, the first
// lines are Modified, extra new lines Added, and extra old lines a Deleted mark below them.
std::vector<ChangeMark> changeMarks(const std::vector<Hunk> &hunks);

} // namespace diff
