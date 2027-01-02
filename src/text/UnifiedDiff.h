#pragma once

#include <cstddef>
#include <string>

namespace diff {

struct Unified {
    std::string text;       // "--- / +++ / @@" form, ready to show; empty when identical
    bool identical = false; // nothing differs, not even the newline at the end
    bool truncated = false; // cut at maxLines
    size_t removed = 0;     // lines only in `before`
    size_t added = 0;       // lines only in `after`
};

// The differences between two UTF-8 texts as a unified diff: `before` lines are
// marked "-", `after` lines "+", with `context` unchanged lines around each change.
// Meant for showing to a person, not for `git apply`.
Unified unifiedDiff(const std::string &before, const std::string &after, const std::string &beforeName,
                    const std::string &afterName, size_t context = 3, size_t maxLines = 20000);

} // namespace diff
