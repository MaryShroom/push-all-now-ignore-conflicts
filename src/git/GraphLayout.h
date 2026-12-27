#pragma once

#include <cstddef>
#include <string>
#include <vector>

// Lanes for a commit graph. Commits arrive newest first, children before their
// parents (git log --topo-order), and each gets a row that says where its dot
// is and which lines cross the row. No Qt, so it is easy to test.
//
// A lane is a column. A line that goes on to a parent keeps its lane from row
// to row; it moves only where a commit joins or leaves it. Rows can be added
// one page at a time: the layout keeps the lanes that are still open.
namespace graph {

struct Node {
    std::string id;
    std::vector<std::string> parents;
};

struct Edge {
    enum class Kind {
        Through, // straight down the whole row in `lane`
        Up,      // from the top of the row in `lane` to the dot
        Down,    // from the dot to the bottom of the row in `lane`
    };
    Kind kind = Kind::Through;
    int lane = 0;
    int color = 0; // an index that is only ever compared: pick colors by it modulo the palette

    bool operator==(const Edge &) const = default;
};

struct Row {
    int lane = 0;  // where the commit's dot is
    int color = 0; // the dot's color
    std::vector<Edge> edges;
    int width = 1; // lanes this row uses: the highest lane in it, plus one
    bool merge = false; // more than one parent
};

class Layout
{
public:
    // Adds the next commit and returns its row.
    const Row &append(const Node &node);
    const std::vector<Row> &rows() const { return m_rows; }
    size_t size() const { return m_rows.size(); }
    // The most lanes any row so far uses.
    int maxWidth() const { return m_maxWidth; }
    void clear();

private:
    struct Lane {
        std::string expects; // the commit this lane is going to; empty when the lane is free
        int color = 0;
    };

    int findLane(const std::string &id) const; // -1 if none
    int freeLane();

    std::vector<Lane> m_lanes;
    std::vector<Row> m_rows;
    int m_nextColor = 0;
    int m_maxWidth = 1;
};

} // namespace graph
