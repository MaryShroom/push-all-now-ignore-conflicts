#include "FoldMap.h"

#include <algorithm>

void FoldMap::set(std::vector<FoldRange> folds)
{
    std::erase_if(folds, [](const FoldRange &f) { return f.last <= f.header; });
    std::sort(folds.begin(), folds.end(), [](const FoldRange &a, const FoldRange &b) {
        return a.header != b.header ? a.header < b.header : a.last > b.last;
    });
    m_folds.clear();
    for (const FoldRange &fold : folds) {
        // Starts on a line that an earlier fold hides, or on its header (the bigger one came first).
        if (!m_folds.empty() && fold.header <= m_folds.back().last)
            continue;
        m_folds.push_back(fold);
    }
    m_hiddenBefore.assign(m_folds.size() + 1, 0);
    for (size_t i = 0; i < m_folds.size(); ++i)
        m_hiddenBefore[i + 1] = m_hiddenBefore[i] + (m_folds[i].last - m_folds[i].header);
}

size_t FoldMap::displayCount(size_t lineCount) const
{
    // A fold cannot hide more than the text has; callers clamp, this is only safety.
    return lineCount - std::min(lineCount, hiddenLines());
}

size_t FoldMap::displayOfLine(size_t line) const
{
    // The first fold whose header is not before the line.
    const auto it = std::lower_bound(m_folds.begin(), m_folds.end(), line,
                                     [](const FoldRange &f, size_t l) { return f.header < l; });
    const size_t i = size_t(it - m_folds.begin());
    if (i > 0 && m_folds[i - 1].last >= line) // hidden: shown as its header
        return m_folds[i - 1].header - m_hiddenBefore[i - 1];
    return line - m_hiddenBefore[i];
}

size_t FoldMap::lineOfDisplay(size_t row) const
{
    // The last fold whose header is on a row at or before `row`.
    size_t low = 0;
    size_t high = m_folds.size();
    while (low < high) {
        const size_t mid = (low + high) / 2;
        const size_t headerRow = m_folds[mid].header - m_hiddenBefore[mid];
        if (headerRow <= row)
            low = mid + 1;
        else
            high = mid;
    }
    if (low == 0)
        return row;
    const size_t j = low - 1;
    const size_t headerRow = m_folds[j].header - m_hiddenBefore[j];
    if (headerRow == row)
        return m_folds[j].header;
    return row + m_hiddenBefore[j + 1];
}

const FoldRange *FoldMap::hiddenBy(size_t line) const
{
    const auto it = std::lower_bound(m_folds.begin(), m_folds.end(), line,
                                     [](const FoldRange &f, size_t l) { return f.header < l; });
    if (it == m_folds.begin())
        return nullptr;
    const FoldRange &before = *(it - 1);
    return before.last >= line ? &before : nullptr;
}

const FoldRange *FoldMap::startingAt(size_t line) const
{
    const auto it = std::lower_bound(m_folds.begin(), m_folds.end(), line,
                                     [](const FoldRange &f, size_t l) { return f.header < l; });
    return it != m_folds.end() && it->header == line ? &*it : nullptr;
}

size_t FoldMap::moveRows(size_t line, bool up, size_t steps, size_t lineCount) const
{
    if (lineCount == 0)
        return 0;
    const size_t rows = displayCount(lineCount);
    const size_t row = displayOfLine(line);
    size_t target;
    if (up)
        target = row > steps ? row - steps : 0;
    else
        target = std::min(rows - 1, row + steps); // rows >= 1 when there are lines
    return lineOfDisplay(target);
}

namespace {

struct Open {
    size_t header;
    size_t indent;
};

} // namespace

std::vector<FoldRange> foldsByIndentation(const Rope &rope, int tabWidth)
{
    const size_t tab = size_t(std::max(1, tabWidth));
    std::vector<FoldRange> out;
    std::vector<Open> stack;
    bool haveLast = false;
    size_t lastNonBlank = 0;

    // State of the line being read.
    size_t line = 0;
    size_t indent = 0;
    bool inIndent = true;
    bool blank = true;

    auto endLine = [&] {
        if (!blank) {
            while (!stack.empty() && stack.back().indent >= indent) {
                if (haveLast && lastNonBlank > stack.back().header)
                    out.push_back({stack.back().header, lastNonBlank});
                stack.pop_back();
            }
            stack.push_back({line, indent});
            lastNonBlank = line;
            haveLast = true;
        }
        ++line;
        indent = 0;
        inIndent = true;
        blank = true;
    };

    rope.forEachChunk(0, rope.size(), [&](std::string_view chunk) {
        for (const char c : chunk) {
            if (c == '\n') {
                endLine();
            } else if (inIndent && c == ' ') {
                ++indent;
            } else if (inIndent && c == '\t') {
                indent += tab - indent % tab;
            } else if (c == '\r') {
                // a stray carriage return is blank space
            } else {
                inIndent = false;
                blank = false;
            }
        }
    });
    endLine(); // the last line has no newline after it
    while (!stack.empty()) {
        if (haveLast && lastNonBlank > stack.back().header)
            out.push_back({stack.back().header, lastNonBlank});
        stack.pop_back();
    }
    std::sort(out.begin(), out.end(), [](const FoldRange &a, const FoldRange &b) { return a.header < b.header; });
    return out;
}
