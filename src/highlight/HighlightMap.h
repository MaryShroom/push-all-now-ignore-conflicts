#pragma once

#include "Token.h"

#include <cstddef>
#include <vector>

struct TextChange;

namespace highlight {

struct Span {
    size_t start = 0;
    size_t end = 0;
    Token token = Token::None;
    bool operator==(const Span &) const = default;
};

// The colored spans of a stretch of a document, kept in step with edits. Spans
// are sorted and do not overlap. Text outside the stretch, and text typed since
// the spans were computed, has no token until a newer result arrives, so
// typing never makes colors jump.
class HighlightMap
{
public:
    // Replaces everything. [rangeStart, rangeEnd) is what the spans cover.
    void set(size_t rangeStart, size_t rangeEnd, std::vector<Span> spans);
    void clear();

    // Moves the spans the way the text moved. Text inside a span that is typed
    // into keeps the span's token.
    void applyChange(size_t offset, size_t oldLength, size_t newLength);

    // Appends the spans that overlap [from, to), cut to it.
    void spansIn(size_t from, size_t to, std::vector<Span> &out) const;

    size_t rangeStart() const { return m_rangeStart; }
    size_t rangeEnd() const { return m_rangeEnd; }
    bool covers(size_t from, size_t to) const { return from >= m_rangeStart && to <= m_rangeEnd; }
    const std::vector<Span> &spans() const { return m_spans; }

private:
    size_t m_rangeStart = 0;
    size_t m_rangeEnd = 0;
    std::vector<Span> m_spans;
};

// Where a position goes when [offset, offset + oldLength) is replaced by
// newLength bytes. A start inside the replaced text lands after the new text,
// an end inside it lands at its start.
size_t mapStart(size_t position, size_t offset, size_t oldLength, size_t newLength);
size_t mapEnd(size_t position, size_t offset, size_t oldLength, size_t newLength);

} // namespace highlight
