#include "ConflictParser.h"

#include <algorithm>

namespace conflict {

namespace {

QList<QByteArray> splitLines(const QByteArray &file)
{
    QList<QByteArray> lines;
    qsizetype pos = 0;
    while (pos < file.size()) {
        const qsizetype nl = file.indexOf('\n', pos);
        const qsizetype end = nl < 0 ? file.size() : nl + 1;
        lines.append(file.mid(pos, end - pos));
        pos = end;
    }
    return lines;
}

// The line without its ending.
QByteArrayView body(const QByteArray &line)
{
    QByteArrayView view(line);
    if (view.endsWith('\n'))
        view.chop(1);
    if (view.endsWith('\r'))
        view.chop(1);
    return view;
}

// A marker is seven of `c`, then a space and a label or the end of the line.
// "=======" has no label.
bool isMarker(const QByteArray &line, char c, bool labelAllowed = true)
{
    const QByteArrayView text = body(line);
    if (text.size() < 7)
        return false;
    for (int i = 0; i < 7; ++i)
        if (text[i] != c)
            return false;
    if (text.size() == 7)
        return true;
    return labelAllowed && text[7] == ' ';
}

QString labelOf(const QByteArray &line)
{
    const QByteArrayView text = body(line);
    return text.size() > 8 ? QString::fromUtf8(text.sliced(8)) : QString();
}

// Looks for a complete conflict that starts at `first`. Fills `out` and
// returns the index after its end marker, or -1.
qsizetype matchRegion(const QList<QByteArray> &lines, qsizetype first, Region &out)
{
    enum { Ours, Base, Theirs } part = Ours;
    Region region;
    region.startLine = lines[first];
    region.oursLabel = labelOf(lines[first]);
    bool sawMid = false;
    for (qsizetype i = first + 1; i < lines.size(); ++i) {
        const QByteArray &line = lines[i];
        if (isMarker(line, '<'))
            return -1; // a new start before an end: this start is plain text
        if (part == Ours && isMarker(line, '|')) {
            region.hasBase = true;
            region.baseLine = line;
            part = Base;
        } else if (part != Theirs && isMarker(line, '=', false)) {
            region.midLine = line;
            sawMid = true;
            part = Theirs;
        } else if (part == Theirs && isMarker(line, '>')) {
            region.endLine = line;
            region.theirsLabel = labelOf(line);
            out = std::move(region);
            return i + 1;
        } else if (isMarker(line, '>') && !sawMid) {
            return -1; // an end with no middle
        } else {
            (part == Ours ? region.ours : part == Base ? region.base : region.theirs).append(line);
        }
    }
    return -1;
}

} // namespace

Document parse(const QByteArray &file)
{
    Document doc;
    const QList<QByteArray> lines = splitLines(file);
    Segment plain;
    qsizetype i = 0;
    while (i < lines.size()) {
        Region region;
        qsizetype next = -1;
        if (isMarker(lines[i], '<'))
            next = matchRegion(lines, i, region);
        if (next < 0) {
            plain.lines.append(lines[i]);
            ++i;
            continue;
        }
        if (!plain.lines.isEmpty()) {
            doc.segments.push_back(std::move(plain));
            plain = Segment();
        }
        Segment segment;
        segment.region = int(doc.regions.size());
        doc.segments.push_back(segment);
        doc.regions.push_back(std::move(region));
        i = next;
    }
    if (!plain.lines.isEmpty())
        doc.segments.push_back(std::move(plain));
    return doc;
}

Rendered render(const Document &doc, const std::vector<Choice> &choices)
{
    Rendered out;
    out.startLine.assign(doc.regions.size(), -1);
    auto add = [&](const QByteArray &line, LineKind kind, int region) {
        out.bytes += line;
        QByteArrayView text = body(line);
        out.display.append(text.data(), text.size());
        out.display += '\n';
        out.lines.push_back({kind, region});
    };
    auto addAll = [&](const QList<QByteArray> &list, LineKind kind, int region) {
        for (const QByteArray &line : list)
            add(line, kind, region);
    };

    for (const Segment &segment : doc.segments) {
        if (segment.region < 0) {
            addAll(segment.lines, LineKind::Plain, -1);
            continue;
        }
        const int index = segment.region;
        const Region &r = doc.regions[size_t(index)];
        const Choice choice = size_t(index) < choices.size() ? choices[size_t(index)] : Choice::Unresolved;
        switch (choice) {
        case Choice::Unresolved:
            out.startLine[size_t(index)] = int(out.lines.size());
            add(r.startLine, LineKind::StartMarker, index);
            addAll(r.ours, LineKind::Ours, index);
            if (r.hasBase) {
                add(r.baseLine, LineKind::BaseMarker, index);
                addAll(r.base, LineKind::Base, index);
            }
            add(r.midLine, LineKind::MidMarker, index);
            addAll(r.theirs, LineKind::Theirs, index);
            add(r.endLine, LineKind::EndMarker, index);
            break;
        case Choice::Ours:
            addAll(r.ours, LineKind::Resolved, index);
            break;
        case Choice::Theirs:
            addAll(r.theirs, LineKind::Resolved, index);
            break;
        case Choice::Both:
            addAll(r.ours, LineKind::Resolved, index);
            addAll(r.theirs, LineKind::Resolved, index);
            break;
        }
    }
    if (!out.display.isEmpty())
        out.display.chop(1); // one "\n" too many: lines are separated, not ended
    return out;
}

int settledCount(const std::vector<Choice> &choices)
{
    return int(std::count_if(choices.begin(), choices.end(), [](Choice c) { return c != Choice::Unresolved; }));
}

} // namespace conflict
