#include "LineDiff.h"

#include <algorithm>

namespace diff {

std::vector<uint64_t> lineHashes(const Rope &rope)
{
    constexpr uint64_t kBasis = 1469598103934665603ull; // FNV-1a
    constexpr uint64_t kPrime = 1099511628211ull;
    std::vector<uint64_t> hashes;
    uint64_t hash = kBasis;
    rope.forEachChunk(0, rope.size(), [&](std::string_view chunk) {
        for (const char c : chunk) {
            if (c == '\n') {
                hashes.push_back(hash);
                hash = kBasis;
            } else {
                hash = (hash ^ static_cast<unsigned char>(c)) * kPrime;
            }
        }
    });
    hashes.push_back(hash); // the last line has no newline after it
    return hashes;
}

namespace {

// Myers' O(ND) algorithm on a[0, n) and b[0, m), which have no common first or last
// element. Fills `hunks` (offsets are relative to the arrays) and returns true,
// or returns false when more than maxEdits edits are needed.
bool myers(const uint64_t *a, int n, const uint64_t *b, int m, int maxEdits, std::vector<Hunk> &hunks)
{
    if (n == 0 || m == 0) {
        if (n || m)
            hunks.push_back(Hunk{0, size_t(n), 0, size_t(m)});
        return true;
    }
    const int limit = std::min(n + m, maxEdits);
    const int offset = limit + 1;
    std::vector<int> v(size_t(2 * limit + 3), 0);
    std::vector<std::vector<int>> trace; // v as it was at the start of each round

    int found = -1;
    for (int d = 0; d <= limit && found < 0; ++d) {
        trace.push_back(v);
        for (int k = -d; k <= d; k += 2) {
            int x;
            if (k == -d || (k != d && v[size_t(offset + k - 1)] < v[size_t(offset + k + 1)]))
                x = v[size_t(offset + k + 1)]; // down: an insertion
            else
                x = v[size_t(offset + k - 1)] + 1; // right: a deletion
            int y = x - k;
            while (x < n && y < m && a[x] == b[y]) {
                ++x;
                ++y;
            }
            v[size_t(offset + k)] = x;
            if (x >= n && y >= m) {
                found = d;
                break;
            }
        }
    }
    if (found < 0)
        return false;

    // Walk back from the end to the start, collecting the edits.
    struct Edit {
        int x, y;
        bool insertion;
    };
    std::vector<Edit> edits; // last to first
    int x = n, y = m;
    for (int d = found; d > 0; --d) {
        const std::vector<int> &previous = trace[size_t(d)]; // v after round d - 1
        const int k = x - y;
        int previousK;
        if (k == -d || (k != d && previous[size_t(offset + k - 1)] < previous[size_t(offset + k + 1)]))
            previousK = k + 1;
        else
            previousK = k - 1;
        const int previousX = previous[size_t(offset + previousK)];
        const int previousY = previousX - previousK;
        // The run of equal lines after the edit, up to (x, y), is skipped.
        if (previousK == k + 1)
            edits.push_back({previousX, previousY, true});  // b[previousY] was inserted
        else
            edits.push_back({previousX, previousY, false}); // a[previousX] was deleted
        x = previousX;
        y = previousY;
    }

    // Group neighbouring edits into hunks.
    std::reverse(edits.begin(), edits.end());
    for (const Edit &e : edits) {
        if (!hunks.empty()) {
            Hunk &last = hunks.back();
            if (last.oldStart + last.oldCount == size_t(e.x) && last.newStart + last.newCount == size_t(e.y)) {
                if (e.insertion)
                    ++last.newCount;
                else
                    ++last.oldCount;
                continue;
            }
        }
        hunks.push_back(Hunk{size_t(e.x), e.insertion ? size_t(0) : size_t(1), size_t(e.y), e.insertion ? size_t(1) : size_t(0)});
    }
    return true;
}

} // namespace

std::vector<Hunk> diffLines(const std::vector<uint64_t> &before, const std::vector<uint64_t> &after, size_t maxEdits)
{
    size_t prefix = 0;
    while (prefix < before.size() && prefix < after.size() && before[prefix] == after[prefix])
        ++prefix;
    size_t suffix = 0;
    while (suffix < before.size() - prefix && suffix < after.size() - prefix &&
           before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix])
        ++suffix;
    const size_t n = before.size() - prefix - suffix;
    const size_t m = after.size() - prefix - suffix;

    std::vector<Hunk> hunks;
    if (!myers(before.data() + prefix, int(n), after.data() + prefix, int(m), int(std::min<size_t>(maxEdits, 1u << 20)), hunks)) {
        hunks.clear();
        hunks.push_back(Hunk{0, n, 0, m});
    }
    for (Hunk &hunk : hunks) {
        hunk.oldStart += prefix;
        hunk.newStart += prefix;
    }
    return hunks;
}

std::vector<ChangeMark> changeMarks(const std::vector<Hunk> &hunks)
{
    std::vector<ChangeMark> marks;
    for (const Hunk &h : hunks) {
        const size_t common = std::min(h.oldCount, h.newCount);
        if (common > 0)
            marks.push_back({h.newStart, common, ChangeKind::Modified});
        if (h.newCount > common)
            marks.push_back({h.newStart + common, h.newCount - common, ChangeKind::Added});
        if (h.oldCount > common)
            marks.push_back({h.newStart + h.newCount, 0, ChangeKind::Deleted});
    }
    return marks;
}

} // namespace diff
