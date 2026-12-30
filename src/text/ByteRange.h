#pragma once

#include <cstddef>

// A stretch of the document: bytes [start, end).
struct ByteRange {
    size_t start = 0;
    size_t end = 0;
    bool operator==(const ByteRange &) const = default;
};
