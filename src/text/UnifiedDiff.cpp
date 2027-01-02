#include "UnifiedDiff.h"

#include "LineDiff.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace diff {

namespace {

std::vector<std::string_view> splitLines(const std::string &text)
{
    std::vector<std::string_view> lines;
    size_t start = 0;
    while (start < text.size()) {
        const size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            lines.emplace_back(text.data() + start, text.size() - start);
            break;
        }
        lines.emplace_back(text.data() + start, end - start);
        start = end + 1;
    }
    return lines;
}

std::vector<uint64_t> hashes(const std::vector<std::string_view> &lines)
{
    std::vector<uint64_t> out;
    out.reserve(lines.size());
    for (std::string_view line : lines)
        out.push_back(std::hash<std::string_view>{}(line));
    return out;
}

std::string range(size_t start, size_t count)
{
    // Lines are numbered from 1; an empty range names the line before it.
    return std::to_string(count == 0 ? start : start + 1) + "," + std::to_string(count);
}

} // namespace

Unified unifiedDiff(const std::string &before, const std::string &after, const std::string &beforeName,
                    const std::string &afterName, size_t context, size_t maxLines)
{
    Unified result;
    const std::vector<std::string_view> a = splitLines(before);
    const std::vector<std::string_view> b = splitLines(after);
    const std::vector<uint64_t> ha = hashes(a);
    const std::vector<uint64_t> hb = hashes(b);

    std::vector<Hunk> hunks = diffLines(ha, hb);
    // The hashes could collide; a hunk that is only that is no change.
    std::erase_if(hunks, [&](const Hunk &h) {
        if (h.oldCount != h.newCount)
            return false;
        for (size_t i = 0; i < h.oldCount; ++i) {
            if (a[h.oldStart + i] != b[h.newStart + i])
                return false;
        }
        return true;
    });

    const bool newlineBefore = !before.empty() && before.back() == '\n';
    const bool newlineAfter = !after.empty() && after.back() == '\n';
    if (hunks.empty()) {
        if (newlineBefore == newlineAfter) {
            result.identical = true;
            return result;
        }
        result.text = "--- " + beforeName + "\n+++ " + afterName + "\n"
            + (newlineAfter ? "Only the newline at the end of the file was added.\n"
                            : "Only the newline at the end of the file was removed.\n");
        return result;
    }

    std::string out = "--- " + beforeName + "\n+++ " + afterName + "\n";
    size_t lines = 2;
    size_t i = 0;
    while (i < hunks.size()) {
        // Hunks whose context would touch or overlap share one "@@" block.
        size_t last = i;
        while (last + 1 < hunks.size() &&
               hunks[last + 1].oldStart - (hunks[last].oldStart + hunks[last].oldCount) <= 2 * context)
            ++last;
        const size_t startOld = hunks[i].oldStart >= context ? hunks[i].oldStart - context : 0;
        const size_t endOld = std::min(a.size(), hunks[last].oldStart + hunks[last].oldCount + context);
        const size_t startNew = hunks[i].newStart - (hunks[i].oldStart - startOld);

        std::string body;
        size_t oldLines = 0, newLines = 0, pos = startOld;
        auto emit = [&](char mark, std::string_view line) {
            if (lines >= maxLines) { // even one huge change stops here
                result.truncated = true;
                return;
            }
            body += mark;
            body.append(line);
            body += '\n';
            ++lines;
        };
        for (size_t h = i; h <= last; ++h) {
            for (; pos < hunks[h].oldStart; ++pos, ++oldLines, ++newLines)
                emit(' ', a[pos]);
            for (size_t k = 0; k < hunks[h].oldCount; ++k, ++oldLines, ++result.removed)
                emit('-', a[hunks[h].oldStart + k]);
            for (size_t k = 0; k < hunks[h].newCount; ++k, ++newLines, ++result.added)
                emit('+', b[hunks[h].newStart + k]);
            pos = hunks[h].oldStart + hunks[h].oldCount;
        }
        for (; pos < endOld; ++pos, ++oldLines, ++newLines)
            emit(' ', a[pos]);
        out += "@@ -" + range(startOld, oldLines) + " +" + range(startNew, newLines) + " @@\n";
        ++lines;
        out += body;
        i = last + 1;
        if (lines >= maxLines) {
            result.truncated = result.truncated || i < hunks.size();
            break;
        }
    }
    if (result.truncated)
        out += "... more differences not shown\n";
    result.text = std::move(out);
    return result;
}

} // namespace diff
