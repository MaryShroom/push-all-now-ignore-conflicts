#include "GraphLayout.h"

#include <algorithm>

namespace graph {

void Layout::clear()
{
    m_lanes.clear();
    m_rows.clear();
    m_nextColor = 0;
    m_maxWidth = 1;
}

int Layout::findLane(const std::string &id) const
{
    for (size_t i = 0; i < m_lanes.size(); ++i) {
        if (!m_lanes[i].expects.empty() && m_lanes[i].expects == id)
            return int(i);
    }
    return -1;
}

int Layout::freeLane()
{
    for (size_t i = 0; i < m_lanes.size(); ++i) {
        if (m_lanes[i].expects.empty())
            return int(i);
    }
    m_lanes.push_back({});
    return int(m_lanes.size()) - 1;
}

const Row &Layout::append(const Node &node)
{
    Row row;

    // Lanes that were going to this commit: its children's lines end here.
    std::vector<int> incoming;
    for (size_t i = 0; i < m_lanes.size(); ++i) {
        if (!m_lanes[i].expects.empty() && m_lanes[i].expects == node.id)
            incoming.push_back(int(i));
    }

    if (incoming.empty()) {
        // No child showed up: a branch tip. It starts a lane of its own.
        const int lane = freeLane();
        m_lanes[size_t(lane)].color = m_nextColor++;
        m_lanes[size_t(lane)].expects = node.id; // taken until the parents are placed below
        row.lane = lane;
    } else {
        row.lane = incoming.front();
    }
    row.color = m_lanes[size_t(row.lane)].color;
    row.merge = node.parents.size() > 1;

    // Everything that was open at the top of the row and does not end here goes straight through.
    std::vector<bool> isIncoming(m_lanes.size(), false);
    for (int lane : incoming)
        isIncoming[size_t(lane)] = true;
    for (size_t i = 0; i < m_lanes.size(); ++i) {
        if (!m_lanes[i].expects.empty() && !isIncoming[i] && int(i) != row.lane)
            row.edges.push_back({Edge::Kind::Through, int(i), m_lanes[i].color});
    }
    for (int lane : incoming)
        row.edges.push_back({Edge::Kind::Up, lane, m_lanes[size_t(lane)].color});

    // The lines that end here are done; the commit's own lane is reused for its first parent.
    for (int lane : incoming) {
        if (lane != row.lane)
            m_lanes[size_t(lane)].expects.clear();
    }
    m_lanes[size_t(row.lane)].expects.clear();

    for (size_t p = 0; p < node.parents.size(); ++p) {
        const std::string &parent = node.parents[p];
        const int existing = findLane(parent);
        if (existing >= 0) {
            // Another line is already going to this parent: join it.
            row.edges.push_back({Edge::Kind::Down, existing, m_lanes[size_t(existing)].color});
            continue;
        }
        int lane;
        if (p == 0) {
            lane = row.lane; // straight on in the commit's own lane and color
        } else {
            lane = freeLane();
            m_lanes[size_t(lane)].color = m_nextColor++;
        }
        m_lanes[size_t(lane)].expects = parent;
        row.edges.push_back({Edge::Kind::Down, lane, m_lanes[size_t(lane)].color});
    }

    // Trailing free lanes are not part of the graph.
    while (!m_lanes.empty() && m_lanes.back().expects.empty())
        m_lanes.pop_back();

    int width = row.lane + 1;
    for (const Edge &edge : row.edges)
        width = std::max(width, edge.lane + 1);
    row.width = width;
    m_maxWidth = std::max(m_maxWidth, width);
    m_rows.push_back(std::move(row));
    return m_rows.back();
}

} // namespace graph
