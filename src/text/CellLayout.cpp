#include "CellLayout.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace cell {

Decoded decode(std::string_view text, size_t index)
{
    const auto lead = static_cast<unsigned char>(text[index]);
    if (lead < 0x80)
        return {lead, 1};

    size_t length = 0;
    char32_t codePoint = 0;
    if ((lead & 0xE0) == 0xC0) {
        length = 2;
        codePoint = lead & 0x1F;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3;
        codePoint = lead & 0x0F;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4;
        codePoint = lead & 0x07;
    } else {
        return {0xFFFD, 1}; // a stray continuation byte or an impossible lead byte
    }
    if (index + length > text.size())
        return {0xFFFD, 1};
    for (size_t k = 1; k < length; ++k) {
        const auto next = static_cast<unsigned char>(text[index + k]);
        if ((next & 0xC0) != 0x80)
            return {0xFFFD, 1};
        codePoint = (codePoint << 6) | (next & 0x3F);
    }
    const bool overlong = (length == 2 && codePoint < 0x80) || (length == 3 && codePoint < 0x800)
        || (length == 4 && codePoint < 0x10000);
    const bool surrogate = codePoint >= 0xD800 && codePoint <= 0xDFFF;
    if (overlong || surrogate || codePoint > 0x10FFFF)
        return {0xFFFD, 1};
    return {codePoint, length};
}

namespace {
struct Range {
    char32_t first;
    char32_t last;
};

constexpr Range kZeroWidth[] = {
    {0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD}, {0x0610, 0x061A}, {0x064B, 0x065F},
    {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF}, {0x200B, 0x200F}, {0x202A, 0x202E}, {0x2060, 0x2064},
    {0x20D0, 0x20FF}, {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0xFEFF, 0xFEFF}, {0xE0100, 0xE01EF},
};

constexpr Range kWide[] = {
    {0x1100, 0x115F},   {0x2E80, 0x303E},   {0x3041, 0x33FF},   {0x3400, 0x4DBF},
    {0x4E00, 0x9FFF},   {0xA000, 0xA4CF},   {0xAC00, 0xD7A3},   {0xF900, 0xFAFF},
    {0xFE30, 0xFE6F},   {0xFF00, 0xFF60},   {0xFFE0, 0xFFE6},   {0x1F300, 0x1F64F},
    {0x1F680, 0x1F6FF}, {0x1F900, 0x1F9FF}, {0x20000, 0x3FFFD},
};

template <size_t N>
bool inRanges(const Range (&ranges)[N], char32_t codePoint)
{
    for (const Range &range : ranges) {
        if (codePoint >= range.first && codePoint <= range.last)
            return true;
    }
    return false;
}
} // namespace

int width(char32_t codePoint)
{
    if (codePoint < 0x300)
        return 1; // the common case: ASCII, Latin, control characters
    if (inRanges(kZeroWidth, codePoint))
        return 0;
    if (inRanges(kWide, codePoint))
        return 2;
    return 1;
}

char32_t displayCharacter(char32_t codePoint)
{
    if (codePoint < 0x20 && codePoint != '\t')
        return 0x2400 + codePoint;
    if (codePoint == 0x7F)
        return 0x2421;
    if (codePoint >= 0x80 && codePoint <= 0x9F)
        return 0xFFFD;
    return codePoint;
}

namespace {

// True when the eight bytes at `p` are all printable ASCII (0x20 to 0x7E): each
// is one cell, whatever the column. Long lines are mostly such text, and
// skipping it eight bytes at a time is what keeps a line of megabytes cheap.
inline bool printableAscii8(const char *p)
{
    uint64_t x;
    std::memcpy(&x, p, 8);
    constexpr uint64_t ones = ~uint64_t(0) / 255;
    const uint64_t below = (x - ones * 0x20) & ~x & (ones * 128);       // some byte < 0x20
    const uint64_t above = ((x + ones * (127 - 0x7E)) | x) & (ones * 128); // some byte > 0x7E
    return (below | above) == 0;
}

} // namespace

size_t lineColumns(std::string_view line, int tabWidth, size_t startColumn)
{
    size_t column = startColumn;
    for (size_t i = 0; i < line.size();) {
        if (i + 8 <= line.size() && printableAscii8(line.data() + i)) {
            column += 8;
            i += 8;
            continue;
        }
        const Decoded d = decode(line, i);
        column += advance(d.codePoint, column, tabWidth);
        i += d.length;
    }
    return column;
}

size_t columnOfByte(std::string_view line, size_t byteIndex, int tabWidth, size_t startColumn)
{
    size_t column = startColumn;
    const size_t end = std::min(line.size(), byteIndex);
    for (size_t i = 0; i < end;) {
        if (i + 8 <= end && printableAscii8(line.data() + i)) {
            column += 8;
            i += 8;
            continue;
        }
        const Decoded d = decode(line, i);
        column += advance(d.codePoint, column, tabWidth);
        i += d.length;
    }
    return column;
}

size_t byteOfColumn(std::string_view line, size_t column, int tabWidth, size_t startColumn)
{
    size_t position = startColumn;
    for (size_t i = 0; i < line.size();) {
        // Eight one-cell characters that end before the column: skip them.
        if (i + 8 <= line.size() && column >= position + 8 && printableAscii8(line.data() + i)) {
            position += 8;
            i += 8;
            continue;
        }
        const Decoded d = decode(line, i);
        const size_t cells = advance(d.codePoint, position, tabWidth);
        if (column < position + cells)
            return i;
        position += cells;
        i += d.length;
    }
    return line.size();
}

} // namespace cell
