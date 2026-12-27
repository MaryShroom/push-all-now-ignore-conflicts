#include "RopeCells.h"

#include "CellLayout.h"

namespace cell {

size_t columnOfOffset(const Rope &rope, size_t lineStart, size_t offset, int tabWidth)
{
    size_t column = 0;
    if (offset > lineStart) {
        rope.forEachChunk(lineStart, offset - lineStart, [&](std::string_view chunk) {
            column = lineColumns(chunk, tabWidth, column);
        });
    }
    return column;
}

size_t lineColumnsOf(const Rope &rope, size_t line, int tabWidth)
{
    return columnOfOffset(rope, rope.lineStart(line), rope.lineEnd(line), tabWidth);
}

size_t offsetOfColumn(const Rope &rope, size_t lineStart, size_t lineEnd, size_t column, int tabWidth)
{
    size_t position = 0;
    size_t found = lineEnd;
    bool done = false;
    if (lineEnd > lineStart) {
        size_t chunkStart = lineStart;
        rope.forEachChunk(lineStart, lineEnd - lineStart, [&](std::string_view chunk) {
            if (!done) {
                const size_t at = byteOfColumn(chunk, column, tabWidth, position);
                if (at < chunk.size()) {
                    found = chunkStart + at;
                    done = true;
                } else {
                    position = lineColumns(chunk, tabWidth, position);
                }
            }
            chunkStart += chunk.size();
        });
    }
    return found;
}

} // namespace cell
