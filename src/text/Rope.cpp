#include "Rope.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>

// Leaves hold the text. Every other node has exactly two children. Nodes never
// change once built, which is what lets Ropes share them.
struct RopeNode {
    std::string text; // leaves only; never empty
    std::shared_ptr<const RopeNode> left;
    std::shared_ptr<const RopeNode> right;
    size_t bytes = 0;
    size_t newlines = 0;
    int height = 0; // leaf = 0

    bool isLeaf() const { return !left; }
};

namespace {

using Ptr = std::shared_ptr<const RopeNode>;

size_t g_chunkTarget = 1024; // size of the chunks a fresh text is cut into
size_t g_chunkMax = 2048;    // a chunk is never made larger than this

bool isContinuation(unsigned char byte)
{
    return (byte & 0xC0) == 0x80;
}

size_t bytesOf(const Ptr &node) { return node ? node->bytes : 0; }
int heightOf(const Ptr &node) { return node ? node->height : -1; }

Ptr makeLeaf(std::string text)
{
    if (text.empty())
        return nullptr;
    auto node = std::make_shared<RopeNode>();
    node->bytes = text.size();
    node->newlines = static_cast<size_t>(std::count(text.begin(), text.end(), '\n'));
    node->text = std::move(text);
    return node;
}

Ptr makeNode(Ptr left, Ptr right)
{
    auto node = std::make_shared<RopeNode>();
    node->bytes = left->bytes + right->bytes;
    node->newlines = left->newlines + right->newlines;
    node->height = std::max(left->height, right->height) + 1;
    node->left = std::move(left);
    node->right = std::move(right);
    return node;
}

// Joins two balanced trees whose heights differ by at most 2 into one balanced
// tree, with the usual AVL rotations.
Ptr balanceNode(Ptr a, Ptr b)
{
    const int ha = a->height;
    const int hb = b->height;
    if (ha > hb + 1) {
        if (a->left->height >= a->right->height)
            return makeNode(a->left, makeNode(a->right, std::move(b)));
        return makeNode(makeNode(a->left, a->right->left),
                        makeNode(a->right->right, std::move(b)));
    }
    if (hb > ha + 1) {
        if (b->right->height >= b->left->height)
            return makeNode(makeNode(std::move(a), b->left), b->right);
        return makeNode(makeNode(std::move(a), b->left->left),
                        makeNode(b->left->right, b->right));
    }
    return makeNode(std::move(a), std::move(b));
}

// Puts two balanced trees one after the other. O(difference in height).
Ptr concat(Ptr left, Ptr right)
{
    if (!left)
        return right;
    if (!right)
        return left;
    if (left->isLeaf() && right->isLeaf() && left->bytes + right->bytes <= g_chunkMax)
        return makeLeaf(left->text + right->text);

    const int hl = left->height;
    const int hr = right->height;
    if (hl > hr + 1) {
        Ptr joined = concat(left->right, std::move(right));
        return balanceNode(left->left, std::move(joined));
    }
    if (hr > hl + 1) {
        Ptr joined = concat(std::move(left), right->left);
        return balanceNode(std::move(joined), right->right);
    }
    return makeNode(std::move(left), std::move(right));
}

// Cuts the tree in two at a byte offset (a character boundary).
std::pair<Ptr, Ptr> split(const Ptr &node, size_t offset)
{
    if (!node)
        return {};
    if (offset == 0)
        return {nullptr, node};
    if (offset >= node->bytes)
        return {node, nullptr};
    if (node->isLeaf())
        return {makeLeaf(node->text.substr(0, offset)), makeLeaf(node->text.substr(offset))};

    const size_t leftBytes = node->left->bytes;
    if (offset < leftBytes) {
        auto [a, b] = split(node->left, offset);
        return {std::move(a), concat(std::move(b), node->right)};
    }
    if (offset == leftBytes)
        return {node->left, node->right};
    auto [a, b] = split(node->right, offset - leftBytes);
    return {concat(node->left, std::move(a)), std::move(b)};
}

Ptr buildBalanced(const std::vector<Ptr> &leaves, size_t lo, size_t hi)
{
    if (hi - lo == 1)
        return leaves[lo];
    const size_t mid = lo + (hi - lo) / 2;
    return makeNode(buildBalanced(leaves, lo, mid), buildBalanced(leaves, mid, hi));
}

Ptr fromText(std::string_view text)
{
    std::vector<Ptr> leaves;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = std::min(pos + g_chunkTarget, text.size());
        if (end < text.size()) {
            // Do not cut a character in two.
            size_t cut = end;
            while (cut > pos && isContinuation(static_cast<unsigned char>(text[cut])))
                --cut;
            if (cut > pos)
                end = cut;
        }
        leaves.push_back(makeLeaf(std::string(text.substr(pos, end - pos))));
        pos = end;
    }
    if (leaves.empty())
        return nullptr;
    return buildBalanced(leaves, 0, leaves.size());
}

// The common case, typing and backspacing: the edit sits inside one chunk and
// the chunk stays within its size limit. Then only the path down to that chunk
// is copied and the tree's shape does not change. Returns null if not possible.
Ptr editInsideOneLeaf(const Ptr &node, size_t offset, size_t length, std::string_view text)
{
    if (node->isLeaf()) {
        if (offset + length > node->bytes)
            return nullptr;
        const size_t newSize = node->bytes - length + text.size();
        if (newSize == 0 || newSize > g_chunkMax)
            return nullptr;
        std::string content;
        content.reserve(newSize);
        content.append(node->text, 0, offset);
        content.append(text);
        content.append(node->text, offset + length, std::string::npos);
        return makeLeaf(std::move(content));
    }

    const size_t leftBytes = node->left->bytes;
    if (offset + length <= leftBytes) {
        Ptr child = editInsideOneLeaf(node->left, offset, length, text);
        return child ? makeNode(std::move(child), node->right) : nullptr;
    }
    if (offset >= leftBytes) {
        Ptr child = editInsideOneLeaf(node->right, offset - leftBytes, length, text);
        return child ? makeNode(node->left, std::move(child)) : nullptr;
    }
    return nullptr; // the range crosses two chunks
}

void visit(const RopeNode &node, size_t offset, size_t length,
           const std::function<void(std::string_view)> &fn)
{
    if (length == 0)
        return;
    if (node.isLeaf()) {
        fn(std::string_view(node.text).substr(offset, length));
        return;
    }
    const size_t leftBytes = node.left->bytes;
    if (offset < leftBytes) {
        const size_t take = std::min(length, leftBytes - offset);
        visit(*node.left, offset, take, fn);
        visit(*node.right, 0, length - take, fn);
    } else {
        visit(*node.right, offset - leftBytes, length, fn);
    }
}

[[noreturn]] void outOfRange(const char *what)
{
    throw std::out_of_range(what);
}

std::string checkNode(const RopeNode &node, size_t &leaves)
{
    if (node.isLeaf()) {
        ++leaves;
        if (node.right)
            return "leaf has a right child";
        if (node.text.empty())
            return "empty leaf";
        if (node.text.size() > g_chunkMax)
            return "leaf is over the size limit";
        if (node.bytes != node.text.size())
            return "leaf byte count is wrong";
        if (node.newlines != static_cast<size_t>(std::count(node.text.begin(), node.text.end(), '\n')))
            return "leaf newline count is wrong";
        if (node.height != 0)
            return "leaf height is not 0";
        return {};
    }
    if (!node.right)
        return "inner node has one child";
    if (!node.text.empty())
        return "inner node has text";
    if (std::string problem = checkNode(*node.left, leaves); !problem.empty())
        return problem;
    if (std::string problem = checkNode(*node.right, leaves); !problem.empty())
        return problem;
    if (node.bytes != node.left->bytes + node.right->bytes)
        return "inner byte count is wrong";
    if (node.newlines != node.left->newlines + node.right->newlines)
        return "inner newline count is wrong";
    if (node.height != std::max(node.left->height, node.right->height) + 1)
        return "inner height is wrong";
    if (std::abs(node.left->height - node.right->height) > 1)
        return "tree is out of balance";
    return {};
}

} // namespace

Rope::Rope(std::string_view text) : m_root(fromText(text)) {}

void Rope::setChunkSizesForTesting(size_t target, size_t max)
{
    g_chunkTarget = std::max<size_t>(target, 4); // room for one 4-byte character
    g_chunkMax = std::max(max, g_chunkTarget);
}

void Rope::resetChunkSizes()
{
    g_chunkTarget = 1024;
    g_chunkMax = 2048;
}

size_t Rope::size() const { return bytesOf(m_root); }
size_t Rope::newlineCount() const { return m_root ? m_root->newlines : 0; }

char Rope::byteAt(size_t offset) const
{
    if (offset >= size())
        outOfRange("Rope::byteAt");
    const RopeNode *node = m_root.get();
    while (!node->isLeaf()) {
        const size_t leftBytes = node->left->bytes;
        if (offset < leftBytes) {
            node = node->left.get();
        } else {
            offset -= leftBytes;
            node = node->right.get();
        }
    }
    return node->text[offset];
}

void Rope::forEachChunk(size_t offset, size_t length,
                        const std::function<void(std::string_view)> &fn) const
{
    if (offset > size() || length > size() - offset)
        outOfRange("Rope::forEachChunk");
    if (m_root)
        visit(*m_root, offset, length, fn);
}

std::string Rope::substr(size_t offset, size_t length) const
{
    std::string out;
    out.reserve(length <= size() ? length : 0);
    forEachChunk(offset, length, [&out](std::string_view piece) { out.append(piece); });
    return out;
}

size_t Rope::lineStart(size_t line) const
{
    if (line >= lineCount())
        outOfRange("Rope::lineStart");
    if (line == 0)
        return 0;

    // The offset just after the line-th newline.
    size_t remaining = line;
    size_t base = 0;
    const RopeNode *node = m_root.get();
    while (!node->isLeaf()) {
        if (remaining <= node->left->newlines) {
            node = node->left.get();
        } else {
            remaining -= node->left->newlines;
            base += node->left->bytes;
            node = node->right.get();
        }
    }
    size_t index = 0;
    for (; remaining > 0; --remaining) {
        const void *hit = std::memchr(node->text.data() + index, '\n', node->text.size() - index);
        index = static_cast<size_t>(static_cast<const char *>(hit) - node->text.data()) + 1;
    }
    return base + index;
}

size_t Rope::lineEnd(size_t line) const
{
    if (line + 1 < lineCount())
        return lineStart(line + 1) - 1;
    if (line >= lineCount())
        outOfRange("Rope::lineEnd");
    return size();
}

size_t Rope::lineOfOffset(size_t offset) const
{
    if (offset > size())
        outOfRange("Rope::lineOfOffset");
    size_t line = 0;
    const RopeNode *node = m_root.get();
    while (node && !node->isLeaf()) {
        if (offset <= node->left->bytes) {
            node = node->left.get();
        } else {
            line += node->left->newlines;
            offset -= node->left->bytes;
            node = node->right.get();
        }
    }
    if (node)
        line += static_cast<size_t>(std::count(node->text.begin(), node->text.begin() + offset, '\n'));
    return line;
}

bool Rope::isCharBoundary(size_t offset) const
{
    if (offset > size())
        return false;
    if (offset == 0 || offset == size())
        return true;
    return !isContinuation(static_cast<unsigned char>(byteAt(offset)));
}

size_t Rope::prevCharBoundary(size_t offset) const
{
    if (offset == 0 || offset > size())
        outOfRange("Rope::prevCharBoundary");
    size_t pos = offset - 1;
    while (pos > 0 && isContinuation(static_cast<unsigned char>(byteAt(pos))))
        --pos;
    return pos;
}

size_t Rope::nextCharBoundary(size_t offset) const
{
    if (offset >= size())
        outOfRange("Rope::nextCharBoundary");
    size_t pos = offset + 1;
    while (pos < size() && isContinuation(static_cast<unsigned char>(byteAt(pos))))
        ++pos;
    return pos;
}

size_t Rope::utf16Distance(size_t from, size_t to) const
{
    if (from > to || to > size())
        outOfRange("Rope::utf16Distance");
    size_t units = 0;
    forEachChunk(from, to - from, [&units](std::string_view piece) {
        for (const char c : piece) {
            const auto byte = static_cast<unsigned char>(c);
            if (!isContinuation(byte))
                units += byte >= 0xF0 ? 2 : 1; // a 4-byte character is a surrogate pair
        }
    });
    return units;
}

size_t Rope::advanceUtf16(size_t from, size_t units, size_t limit) const
{
    if (from > limit || limit > size())
        outOfRange("Rope::advanceUtf16");
    size_t counted = 0;
    size_t position = from;
    size_t result = limit;
    bool found = false;
    forEachChunk(from, limit - from, [&](std::string_view piece) {
        for (const char c : piece) {
            const auto byte = static_cast<unsigned char>(c);
            if (!found && !isContinuation(byte)) {
                const size_t width = byte >= 0xF0 ? 2 : 1;
                if (counted + width > units) {
                    result = position;
                    found = true;
                } else {
                    counted += width;
                }
            }
            ++position;
        }
    });
    return result;
}

Rope Rope::replaced(size_t offset, size_t length, std::string_view text) const
{
    if (offset > size() || length > size() - offset)
        outOfRange("Rope::replaced");
    if (!isCharBoundary(offset) || !isCharBoundary(offset + length))
        throw std::invalid_argument("Rope::replaced: offset is inside a character");
    if (length == 0 && text.empty())
        return *this;

    if (!m_root)
        return Rope(fromText(text));
    if (Ptr local = editInsideOneLeaf(m_root, offset, length, text))
        return Rope(std::move(local));

    auto [before, rest] = split(m_root, offset);
    auto [removed, after] = split(rest, length);
    return Rope(concat(concat(std::move(before), fromText(text)), std::move(after)));
}

int Rope::height() const { return heightOf(m_root); }

size_t Rope::chunkCount() const
{
    size_t leaves = 0;
    if (m_root)
        (void)checkNode(*m_root, leaves);
    return leaves;
}

bool Rope::checkInvariants(std::string *problem) const
{
    if (!m_root)
        return true;
    size_t leaves = 0;
    const std::string found = checkNode(*m_root, leaves);
    if (!found.empty() && problem)
        *problem = found;
    return found.empty();
}
