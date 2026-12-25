#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <vector>

// One selection: the text between `anchor` (where it started) and `head` (the
// end that moves, where the caret is drawn). They are equal for a plain caret,
// and `head` may be before `anchor` when selecting backwards. Offsets are bytes
// on character boundaries, like everywhere in text/.
struct Selection {
    size_t anchor = 0;
    size_t head = 0;
    // The column (in cells) that up and down try to keep while crossing short
    // lines. Set by vertical moves and nothing else. Not part of ==.
    std::optional<size_t> goalColumn;

    size_t start() const { return std::min(anchor, head); }
    size_t end() const { return std::max(anchor, head); }
    bool empty() const { return anchor == head; }
    bool reversed() const { return head < anchor; }
    bool operator==(const Selection &other) const { return anchor == other.anchor && head == other.head; }
};

// Any number of selections, one of them the primary. This is the model for
// multi-cursor editing, and single-cursor is just the case of one.
//
// The set is always normalised, so everything that reads it can rely on:
// - at least one selection;
// - sorted by position, none overlapping another;
// - a caret that touches or lies inside another selection is absorbed by it,
//   and two carets in the same place become one. Two non-empty selections that
//   only touch stay separate.
// When selections merge, the result keeps the direction of the primary one if
// it was involved, and the primary index follows its selection.
class SelectionSet
{
public:
    SelectionSet() : m_items(1) {}
    explicit SelectionSet(Selection only) : m_items{only} {}
    // `primary` indexes `items` as given. An empty list becomes one caret at 0.
    SelectionSet(std::vector<Selection> items, size_t primary);

    size_t size() const { return m_items.size(); }
    bool isSingle() const { return m_items.size() == 1; }
    const Selection &operator[](size_t index) const { return m_items[index]; }
    const std::vector<Selection> &items() const { return m_items; }
    size_t primaryIndex() const { return m_primary; }
    const Selection &primary() const { return m_items[m_primary]; }
    bool hasRange() const; // any selection that is not just a caret

    // Adds a selection (absorbing what it overlaps). It becomes the primary one
    // unless told otherwise.
    void add(Selection selection, bool makePrimary = true);
    // Drops all but the primary selection.
    void keepOnlyPrimary();
    // Pulls every offset to at most `size`, then lets `onBoundary` fix each
    // offset that falls inside a character (it should move it to a boundary).
    template<class Fix>
    void clamp(size_t size, Fix &&onBoundary);

    // Index of the first selection that ends at or after `offset`, or size().
    size_t firstEndingAtOrAfter(size_t offset) const;

    bool operator==(const SelectionSet &other) const { return m_primary == other.m_primary && m_items == other.m_items; }

private:
    void normalize(std::vector<Selection> items, size_t primary);

    std::vector<Selection> m_items;
    size_t m_primary = 0;
};

template<class Fix>
void SelectionSet::clamp(size_t size, Fix &&onBoundary)
{
    std::vector<Selection> items = m_items;
    for (Selection &s : items) {
        s.anchor = onBoundary(std::min(s.anchor, size));
        s.head = onBoundary(std::min(s.head, size));
        s.goalColumn.reset();
    }
    normalize(std::move(items), m_primary);
}
