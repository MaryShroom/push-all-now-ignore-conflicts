#include "HighlightMap.h"

#include <algorithm>

namespace highlight {

size_t mapStart(size_t position, size_t offset, size_t oldLength, size_t newLength)
{
    if (position < offset)
        return position;
    if (position >= offset + oldLength)
        return position - oldLength + newLength;
    return offset + newLength;
}

size_t mapEnd(size_t position, size_t offset, size_t oldLength, size_t newLength)
{
    if (position <= offset)
        return position;
    if (position >= offset + oldLength)
        return position - oldLength + newLength;
    return offset;
}

void HighlightMap::set(size_t rangeStart, size_t rangeEnd, std::vector<Span> spans)
{
    m_rangeStart = rangeStart;
    m_rangeEnd = rangeEnd;
    m_spans = std::move(spans);
}

void HighlightMap::clear()
{
    m_rangeStart = m_rangeEnd = 0;
    m_spans.clear();
}

void HighlightMap::applyChange(size_t offset, size_t oldLength, size_t newLength)
{
    m_rangeStart = mapStart(m_rangeStart, offset, oldLength, newLength);
    m_rangeEnd = mapEnd(m_rangeEnd, offset, oldLength, newLength);
    if (m_rangeEnd < m_rangeStart)
        m_rangeEnd = m_rangeStart;
    // Spans that end at or before the edit do not move: skip them.
    auto first = std::lower_bound(m_spans.begin(), m_spans.end(), offset,
                                  [](const Span &span, size_t value) { return span.end <= value; });
    bool dropped = false;
    for (auto it = first; it != m_spans.end(); ++it) {
        it->start = mapStart(it->start, offset, oldLength, newLength);
        it->end = mapEnd(it->end, offset, oldLength, newLength);
        dropped |= it->end <= it->start;
    }
    if (dropped) {
        m_spans.erase(std::remove_if(first, m_spans.end(), [](const Span &s) { return s.end <= s.start; }),
                      m_spans.end());
    }
}

void HighlightMap::spansIn(size_t from, size_t to, std::vector<Span> &out) const
{
    auto it = std::lower_bound(m_spans.begin(), m_spans.end(), from,
                               [](const Span &span, size_t value) { return span.end <= value; });
    for (; it != m_spans.end() && it->start < to; ++it)
        out.push_back(Span{std::max(it->start, from), std::min(it->end, to), it->token});
}

} // namespace highlight
