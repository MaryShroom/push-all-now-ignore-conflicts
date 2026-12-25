#include "SelectionSet.h"

SelectionSet::SelectionSet(std::vector<Selection> items, size_t primary)
{
    normalize(std::move(items), primary);
}

bool SelectionSet::hasRange() const
{
    return std::any_of(m_items.begin(), m_items.end(), [](const Selection &s) { return !s.empty(); });
}

void SelectionSet::add(Selection selection, bool makePrimary)
{
    std::vector<Selection> items = m_items;
    size_t primary = m_primary;
    items.push_back(selection);
    if (makePrimary)
        primary = items.size() - 1;
    normalize(std::move(items), primary);
}

void SelectionSet::keepOnlyPrimary()
{
    m_items = {m_items[m_primary]};
    m_primary = 0;
}

size_t SelectionSet::firstEndingAtOrAfter(size_t offset) const
{
    // Sorted and non-overlapping, so the ends are sorted too.
    size_t low = 0;
    size_t high = m_items.size();
    while (low < high) {
        const size_t mid = low + (high - low) / 2;
        if (m_items[mid].end() < offset)
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}

void SelectionSet::normalize(std::vector<Selection> items, size_t primary)
{
    if (items.empty()) {
        m_items = {Selection{}};
        m_primary = 0;
        return;
    }
    primary = std::min(primary, items.size() - 1);

    struct Entry {
        Selection selection;
        bool primary;
    };
    std::vector<Entry> entries;
    entries.reserve(items.size());
    for (size_t i = 0; i < items.size(); ++i)
        entries.push_back({items[i], i == primary});
    std::stable_sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        if (a.selection.start() != b.selection.start())
            return a.selection.start() < b.selection.start();
        return a.selection.end() < b.selection.end();
    });

    std::vector<Entry> merged;
    for (const Entry &next : entries) {
        if (!merged.empty()) {
            Entry &last = merged.back();
            const bool touches = last.selection.end() == next.selection.start() &&
                                 (last.selection.empty() || next.selection.empty());
            if (last.selection.end() > next.selection.start() || touches) {
                const size_t start = last.selection.start();
                const size_t end = std::max(last.selection.end(), next.selection.end());
                // Direction: the primary's if it is one of the two, else the earlier one's.
                const Selection &lead = next.primary && !last.primary ? next.selection : last.selection;
                Selection combined;
                combined.anchor = lead.reversed() ? end : start;
                combined.head = lead.reversed() ? start : end;
                if (lead.start() == start && lead.end() == end)
                    combined.goalColumn = lead.goalColumn;
                last.selection = combined;
                last.primary = last.primary || next.primary;
                continue;
            }
        }
        merged.push_back(next);
    }

    m_items.clear();
    m_items.reserve(merged.size());
    m_primary = 0;
    for (size_t i = 0; i < merged.size(); ++i) {
        m_items.push_back(merged[i].selection);
        if (merged[i].primary)
            m_primary = i;
    }
}
