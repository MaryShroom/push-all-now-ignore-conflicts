#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

struct RopeNode;

// Text stored as a balanced tree of small chunks (a rope), as bytes of UTF-8.
//
// - A Rope is an immutable value. Editing returns a new Rope that shares
//   almost all of its nodes with the old one, so an edit costs O(log n) and
//   copying a Rope is O(1). That makes cheap snapshots: hand a copy to another
//   thread (to parse it, say) and keep typing.
// - Reading a Rope from several threads at once is safe, as long as nobody
//   changes the Rope object they all read. Copy it per thread.
// - Every node knows how many bytes and newlines lie below it, so finding line
//   N, or the line of byte K, is O(log n) with no separate line table to keep
//   in step.
// - Offsets and lengths are in bytes. Edits must start and end on UTF-8
//   character boundaries, so a character is never torn. Text is expected to be
//   valid UTF-8, but nothing breaks if it is not: a byte of the form 10xxxxxx
//   simply never counts as the start of a character.
// - Lines end at '\n' only. '\r' is an ordinary character here, so convert
//   line endings (and remember them) before text goes in.
// - Out-of-range arguments throw std::out_of_range, and an offset inside a
//   character throws std::invalid_argument.
class Rope
{
public:
    Rope() = default;
    explicit Rope(std::string_view text);

    size_t size() const;
    bool empty() const { return size() == 0; }
    size_t newlineCount() const;
    // Always at least 1: empty text is one empty line, and text that ends in a
    // newline ends in an empty last line.
    size_t lineCount() const { return newlineCount() + 1; }

    // Reading
    char byteAt(size_t offset) const;
    std::string substr(size_t offset, size_t length) const;
    std::string toString() const { return substr(0, size()); }
    // Calls visit with consecutive pieces of the range. Pieces are views into
    // the rope's own storage: they are valid while this Rope (or a copy) lives.
    void forEachChunk(size_t offset, size_t length,
                      const std::function<void(std::string_view)> &visit) const;

    // Lines (0-based). lineEnd() is the offset of the '\n' that ends the line,
    // or size() for the last line, so the text of a line is [lineStart, lineEnd).
    size_t lineStart(size_t line) const;
    size_t lineEnd(size_t line) const;
    size_t lineOfOffset(size_t offset) const; // offset may be size()

    // UTF-8. An offset is a boundary when it is 0, size(), or the first byte
    // of a character.
    bool isCharBoundary(size_t offset) const;
    size_t prevCharBoundary(size_t offset) const; // offset must be > 0
    size_t nextCharBoundary(size_t offset) const; // offset must be < size()

    // UTF-16 code units, which is what QString, LSP and most UIs count in.
    // from..to is a range of bytes starting on a character boundary.
    size_t utf16Distance(size_t from, size_t to) const;
    // The byte offset reached by moving `units` UTF-16 units on from `from`, but
    // not past `limit`. If that lands inside a surrogate pair the offset before
    // the character is returned.
    size_t advanceUtf16(size_t from, size_t units, size_t limit) const;

    // Editing. Each returns the changed copy and leaves this Rope as it was.
    Rope replaced(size_t offset, size_t length, std::string_view text) const;
    Rope inserted(size_t offset, std::string_view text) const { return replaced(offset, 0, text); }
    Rope erased(size_t offset, size_t length) const { return replaced(offset, length, {}); }

    // Chunk sizes. Tests shrink them so small texts still span many chunks.
    // Call it before making any Rope, and never from two threads.
    static void setChunkSizesForTesting(size_t target, size_t max);
    static void resetChunkSizes();

    // For tests: tree height (-1 when empty), chunk count, and a check of every
    // rule the tree relies on. On failure returns false and says why.
    int height() const;
    size_t chunkCount() const;
    bool checkInvariants(std::string *problem = nullptr) const;

private:
    explicit Rope(std::shared_ptr<const RopeNode> root) : m_root(std::move(root)) {}

    std::shared_ptr<const RopeNode> m_root;
};
