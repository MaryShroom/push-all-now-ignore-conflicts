#include "RowIndex.h"

#include <algorithm>

void RowIndex::assign(std::vector<uint32_t> wrapCounts)
{
    m_wrap = std::move(wrapCounts);
    for (uint32_t &count : m_wrap)
        count = std::max<uint32_t>(1, count);
    m_hidden.assign(m_wrap.size(), 0);
    m_prefix.assign(m_wrap.size() + 1, 0);
    rebuildFrom(0);
}

void RowIndex::replace(size_t line, size_t oldSpan, const std::vector<uint32_t> &wrapCounts)
{
    line = std::min(line, m_wrap.size());
    oldSpan = std::min(oldSpan, m_wrap.size() - line);
    const auto wrapAt = m_wrap.begin() + long(line);
    const auto hiddenAt = m_hidden.begin() + long(line);
    m_wrap.erase(wrapAt, wrapAt + long(oldSpan));
    m_hidden.erase(hiddenAt, hiddenAt + long(oldSpan));
    m_wrap.insert(m_wrap.begin() + long(line), wrapCounts.begin(), wrapCounts.end());
    for (size_t i = line; i < line + wrapCounts.size(); ++i)
        m_wrap[i] = std::max<uint32_t>(1, m_wrap[i]);
    m_hidden.insert(m_hidden.begin() + long(line), wrapCounts.size(), uint8_t(0));
    m_prefix.resize(m_wrap.size() + 1);
    rebuildFrom(line);
}

void RowIndex::setWrapCount(size_t line, uint32_t count)
{
    count = std::max<uint32_t>(1, count);
    if (m_wrap[line] == count)
        return;
    m_wrap[line] = count;
    rebuildFrom(line);
}

void RowIndex::setHidden(const std::vector<FoldRange> &folds)
{
    std::fill(m_hidden.begin(), m_hidden.end(), uint8_t(0));
    for (const FoldRange &fold : folds) {
        for (size_t l = fold.header + 1; l <= fold.last && l < m_hidden.size(); ++l)
            m_hidden[l] = 1;
    }
    rebuildFrom(0);
}

void RowIndex::rebuildFrom(size_t line)
{
    size_t rows = m_prefix[line];
    for (size_t i = line; i < m_wrap.size(); ++i) {
        m_prefix[i] = rows;
        rows += m_hidden[i] ? 0 : m_wrap[i];
    }
    m_prefix[m_wrap.size()] = rows;
}

size_t RowIndex::lineOfRow(size_t row, size_t *sub) const
{
    if (m_wrap.empty()) {
        if (sub)
            *sub = 0;
        return 0;
    }
    const size_t total = m_prefix.back();
    if (total == 0) // everything hidden cannot happen (line 0 is never hidden), but be safe
        row = 0;
    else
        row = std::min(row, total - 1);
    // The last line whose first row is at or before `row`: of several with the
    // same first row (hidden ones, which take none) that is the one that is shown.
    const auto it = std::upper_bound(m_prefix.begin(), m_prefix.begin() + long(m_wrap.size()), row);
    const size_t line = size_t(it - m_prefix.begin()) - 1;
    if (sub)
        *sub = row - m_prefix[line];
    return line;
}
