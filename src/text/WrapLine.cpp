#include "WrapLine.h"

#include "CellLayout.h"

namespace wrap {
namespace {

bool breakAllowedAfter(char32_t c, int cells)
{
    return c == ' ' || c == '\t' || c == '-' || cells == 2;
}

// Shared by both entry points. `out` may be null: only count.
size_t scan(std::string_view line, size_t columns, int tabWidth, std::vector<Break> *out)
{
    if (columns == 0)
        columns = 1;
    size_t rows = 1;
    size_t rowStartByte = 0;
    size_t rowStartColumn = 0;
    size_t column = 0;
    bool haveCandidate = false;
    size_t candidateByte = 0;
    size_t candidateColumn = 0;

    auto startRow = [&](size_t byte, size_t col) {
        if (out)
            out->push_back({byte, col});
        ++rows;
        rowStartByte = byte;
        rowStartColumn = col;
        haveCandidate = false;
    };

    size_t i = 0;
    while (i < line.size()) {
        const cell::Decoded d = cell::decode(line, i);
        const size_t cells = cell::advance(d.codePoint, column, tabWidth);
        if (cells == 0) { // rides on the character before it
            i += d.length;
            continue;
        }
        if (column + cells - rowStartColumn > columns) {
            if (haveCandidate && candidateByte > rowStartByte) {
                const size_t byte = candidateByte;
                const size_t col = candidateColumn;
                startRow(byte, col);
                i = byte; // look at what came after the break again, on the new row
                column = col;
                continue;
            }
            if (column > rowStartColumn) { // cut the word here
                startRow(i, column);
                continue;
            }
            // Alone on its row and still too wide: let it be.
        }
        i += d.length;
        column += cells;
        if (breakAllowedAfter(d.codePoint, int(cells))) {
            haveCandidate = true;
            candidateByte = i;
            candidateColumn = column;
        }
    }
    return rows;
}

} // namespace

std::vector<Break> breaksOf(std::string_view line, size_t columns, int tabWidth)
{
    std::vector<Break> out;
    scan(line, columns, tabWidth, &out);
    return out;
}

size_t rowCount(std::string_view line, size_t columns, int tabWidth)
{
    return scan(line, columns, tabWidth, nullptr);
}

} // namespace wrap
