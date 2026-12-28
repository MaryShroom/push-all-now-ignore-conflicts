#pragma once

#include <QByteArray>
#include <QList>

#include <vector>

// Reads the conflict markers git leaves in a file and writes the file again
// with some of the conflicts settled. No Qt widgets, so it is easy to test.
//
//   <<<<<<< ours
//   ...our lines...
//   ||||||| base        (only with merge.conflictStyle=diff3 or zdiff3)
//   ...base lines...
//   =======
//   ...their lines...
//   >>>>>>> theirs
//
// Lines keep their own line endings, so a file with CRLF stays CRLF. A marker
// without its partners is ordinary text, so parse() never fails.
namespace conflict {

struct Region {
    QByteArray startLine; // the "<<<<<<<" line as it is in the file, ending included
    QByteArray baseLine;  // the "|||||||" line, empty without a base section
    QByteArray midLine;   // the "=======" line
    QByteArray endLine;   // the ">>>>>>>" line
    QList<QByteArray> ours;
    QList<QByteArray> base;
    QList<QByteArray> theirs;
    bool hasBase = false;
    QString oursLabel;   // text after "<<<<<<< ", e.g. "HEAD"
    QString theirsLabel; // text after ">>>>>>> "
};

struct Segment {
    int region = -1;         // index into Document::regions, or -1 for plain lines
    QList<QByteArray> lines; // for plain segments
};

struct Document {
    std::vector<Segment> segments; // plain and conflict segments, in file order
    std::vector<Region> regions;
};

enum class Choice {
    Unresolved, // keep the markers
    Ours,
    Theirs,
    Both, // ours, then theirs
};

Document parse(const QByteArray &file);

// What a line of the rendered text is, for coloring.
enum class LineKind {
    Plain,
    StartMarker,
    Ours,
    BaseMarker,
    Base,
    MidMarker,
    Theirs,
    EndMarker,
    Resolved, // a line that came from settling a conflict
};

struct LineInfo {
    LineKind kind = LineKind::Plain;
    int region = -1;
};

struct Rendered {
    QByteArray bytes;                  // the file, as it would be written
    QByteArray display;                // the same lines, one per "\n" and without "\r"
    std::vector<LineInfo> lines;       // one per line of `display`
    std::vector<int> startLine;        // per region: its "<<<<<<<" line in `display`, or -1 once settled
};

// `choices` has one entry per region; missing entries count as Unresolved.
Rendered render(const Document &doc, const std::vector<Choice> &choices);

// How many regions are settled.
int settledCount(const std::vector<Choice> &choices);

} // namespace conflict
