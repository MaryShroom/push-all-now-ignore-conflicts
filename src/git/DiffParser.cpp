#include "DiffParser.h"

#include <algorithm>
#include <charconv>

namespace diff {
namespace {

using sv = std::string_view;

bool startsWith(sv text, sv prefix)
{
    return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

bool toInt(sv text, int &value)
{
    if (text.empty())
        return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc() && result.ptr == text.data() + text.size() && value >= 0;
}

// "12,3" or "12" (a missing count means 1).
bool parseRange(sv text, int &start, int &count)
{
    const size_t comma = text.find(',');
    if (comma == sv::npos) {
        count = 1;
        return toInt(text, start);
    }
    return toInt(text.substr(0, comma), start) && toInt(text.substr(comma + 1), count);
}

struct HunkHeader {
    int oldStart = 0, oldCount = 0, newStart = 0, newCount = 0;
    int parents = 1; // 2 or more for a combined diff
};

// "@@ -a,b +c,d @@ heading" or "@@@ -a,b -c,d +e,f @@@ heading".
bool parseHunkHeader(sv line, HunkHeader &out)
{
    size_t at = 0;
    while (at < line.size() && line[at] == '@')
        ++at;
    if (at < 2 || at >= line.size() || line[at] != ' ')
        return false;
    out.parents = int(at) - 1;
    const std::string closing(at, '@');

    bool haveOld = false, haveNew = false;
    while (at < line.size()) {
        while (at < line.size() && line[at] == ' ')
            ++at;
        const size_t end = std::min(line.find(' ', at), line.size());
        const sv token = line.substr(at, end - at);
        at = end;
        if (token == closing)
            return haveOld && haveNew;
        if (token.size() < 2 || (token[0] != '-' && token[0] != '+'))
            return false;
        int start = 0, count = 0;
        if (!parseRange(token.substr(1), start, count))
            return false;
        if (token[0] == '-' && !haveOld) {
            out.oldStart = start;
            out.oldCount = count;
            haveOld = true;
        } else if (token[0] == '+') {
            out.newStart = start;
            out.newCount = count;
            haveNew = true;
        }
    }
    return false;
}

// "a/x b/x" after "diff --git ". Names with spaces are ambiguous, so this is
// a first guess that the "---" and "+++" lines correct.
void pathsFromGitHeader(sv rest, std::string &oldPath, std::string &newPath)
{
    if (rest.empty() || rest[0] == '"')
        return;
    if (rest.size() % 2 == 1) {
        const size_t half = rest.size() / 2;
        if (rest[half] == ' ' && startsWith(rest, "a/") && startsWith(rest.substr(half + 1), "b/")
            && rest.substr(2, half - 2) == rest.substr(half + 3)) {
            oldPath = std::string(rest.substr(2, half - 2));
            newPath = oldPath;
            return;
        }
    }
    const size_t split = rest.find(" b/");
    if (split == sv::npos || !startsWith(rest, "a/"))
        return;
    oldPath = std::string(rest.substr(2, split - 2));
    newPath = std::string(rest.substr(split + 3));
}

// The path on a "---" or "+++" line, without the a/ or b/ and the trailing tab.
std::string pathFromMarker(sv text, char prefix, bool &devNull)
{
    const size_t tab = text.find('\t');
    if (tab != sv::npos)
        text = text.substr(0, tab);
    devNull = text == "/dev/null";
    if (devNull)
        return {};
    if (text.size() >= 2 && text[0] == prefix && text[1] == '/')
        text.remove_prefix(2);
    return std::string(text);
}

} // namespace

Parsed parse(sv raw)
{
    Parsed out;
    File *file = nullptr;
    bool inHunk = false;
    int oldLeft = 0, newLeft = 0, oldNo = 0, newNo = 0, parents = 1;

    auto number = [&](int n) { out.maxNumber = std::max(out.maxNumber, n); };

    for (size_t pos = 0; pos < raw.size();) {
        const size_t nl = raw.find('\n', pos);
        const size_t end = nl == sv::npos ? raw.size() : nl;
        const sv line = raw.substr(pos, end - pos);
        pos = nl == sv::npos ? raw.size() : nl + 1;
        const size_t index = out.lines.size();
        Line info;

        if (inHunk) {
            if (!line.empty() && line[0] == '\\') {
                info.kind = LineKind::Note;
                out.lines.push_back(info);
                continue;
            }
            const char c = line.empty() ? ' ' : line[0];
            if (file->combined) {
                if (!line.empty() && (c == ' ' || c == '+' || c == '-')) {
                    const sv marks = line.substr(0, std::min<size_t>(line.size(), size_t(parents)));
                    if (marks.find('+') != sv::npos) {
                        info.kind = LineKind::Added;
                        ++file->added;
                    } else if (marks.find('-') != sv::npos) {
                        info.kind = LineKind::Removed;
                        ++file->removed;
                    } else {
                        info.kind = LineKind::Context;
                    }
                    out.lines.push_back(info);
                    continue;
                }
            } else if (c == '+' && newLeft > 0) {
                info.kind = LineKind::Added;
                info.newNumber = newNo++;
                --newLeft;
                ++file->added;
                number(info.newNumber);
                out.lines.push_back(info);
                continue;
            } else if (c == '-' && oldLeft > 0) {
                info.kind = LineKind::Removed;
                info.oldNumber = oldNo++;
                --oldLeft;
                ++file->removed;
                number(info.oldNumber);
                out.lines.push_back(info);
                continue;
            } else if (c == ' ' && (oldLeft > 0 || newLeft > 0)) {
                info.kind = LineKind::Context;
                info.oldNumber = oldNo++;
                info.newNumber = newNo++;
                oldLeft = std::max(0, oldLeft - 1);
                newLeft = std::max(0, newLeft - 1);
                number(std::max(info.oldNumber, info.newNumber));
                out.lines.push_back(info);
                continue;
            }
            inHunk = false; // the hunk is over: this line is something else
        }

        const bool gitHeader = startsWith(line, "diff --git ");
        const bool combinedHeader = startsWith(line, "diff --cc ") || startsWith(line, "diff --combined ");
        HunkHeader hunk;

        if (gitHeader || combinedHeader) {
            File f;
            f.firstLine = index;
            f.combined = combinedHeader;
            if (gitHeader) {
                pathsFromGitHeader(line.substr(11), f.oldPath, f.newPath);
            } else {
                const sv rest = line.substr(line.find(' ', 7) + 1);
                f.newPath = std::string(rest);
                f.oldPath = f.newPath;
            }
            out.files.push_back(std::move(f));
            file = &out.files.back();
        } else if (startsWith(line, "@@") && parseHunkHeader(line, hunk)) {
            if (!file) { // a bare patch with no "diff" line
                out.files.emplace_back();
                file = &out.files.back();
                file->firstLine = index;
            }
            info.kind = LineKind::Hunk;
            Hunk h;
            h.firstLine = index;
            h.oldStart = hunk.oldStart;
            h.oldCount = hunk.oldCount;
            h.newStart = hunk.newStart;
            h.newCount = hunk.newCount;
            file->hunks.push_back(h);
            inHunk = true;
            parents = hunk.parents;
            oldNo = hunk.oldStart;
            newNo = hunk.newStart;
            oldLeft = hunk.oldCount;
            newLeft = hunk.newCount;
        } else if (file) {
            bool devNull = false;
            if (startsWith(line, "new file mode")) {
                file->status = FileStatus::Added;
            } else if (startsWith(line, "deleted file mode")) {
                file->status = FileStatus::Deleted;
            } else if (startsWith(line, "rename from ")) {
                file->status = FileStatus::Renamed;
                file->oldPath = std::string(line.substr(12));
            } else if (startsWith(line, "rename to ")) {
                file->status = FileStatus::Renamed;
                file->newPath = std::string(line.substr(10));
            } else if (startsWith(line, "copy from ")) {
                file->status = FileStatus::Copied;
                file->oldPath = std::string(line.substr(10));
            } else if (startsWith(line, "copy to ")) {
                file->status = FileStatus::Copied;
                file->newPath = std::string(line.substr(8));
            } else if (startsWith(line, "--- ")) {
                const std::string path = pathFromMarker(line.substr(4), 'a', devNull);
                if (devNull)
                    file->oldPath.clear();
                else
                    file->oldPath = path;
            } else if (startsWith(line, "+++ ")) {
                const std::string path = pathFromMarker(line.substr(4), 'b', devNull);
                if (devNull)
                    file->newPath.clear();
                else
                    file->newPath = path;
            } else if (startsWith(line, "Binary files ") || startsWith(line, "GIT binary patch")) {
                file->binary = true;
            }
        }
        out.lines.push_back(info);
    }

    // Now that every line is placed, work out how long each file and hunk is.
    for (size_t f = 0; f < out.files.size(); ++f) {
        File &file2 = out.files[f];
        const size_t fileEnd = f + 1 < out.files.size() ? out.files[f + 1].firstLine : out.lines.size();
        file2.lineCount = fileEnd - file2.firstLine;
        for (size_t h = 0; h < file2.hunks.size(); ++h) {
            const size_t hunkEnd = h + 1 < file2.hunks.size() ? file2.hunks[h + 1].firstLine : fileEnd;
            file2.hunks[h].lineCount = hunkEnd - file2.hunks[h].firstLine;
        }
    }
    return out;
}

std::string buildPatch(sv raw, const File &file, const std::vector<size_t> &hunks)
{
    if (file.hunks.empty() || hunks.empty())
        return {};
    for (size_t h : hunks) {
        if (h >= file.hunks.size())
            return {};
    }

    // Where each line starts, up to the last line we need.
    size_t lastNeeded = file.hunks.front().firstLine;
    for (size_t h : hunks)
        lastNeeded = std::max(lastNeeded, file.hunks[h].firstLine + file.hunks[h].lineCount);
    std::vector<size_t> starts;
    starts.reserve(lastNeeded + 1);
    for (size_t pos = 0; pos < raw.size() && starts.size() <= lastNeeded;) {
        starts.push_back(pos);
        const size_t nl = raw.find('\n', pos);
        pos = nl == sv::npos ? raw.size() : nl + 1;
    }
    starts.push_back(raw.size());
    auto offset = [&](size_t line) { return starts[std::min(line, starts.size() - 1)]; };

    std::string patch;
    auto append = [&](size_t firstLine, size_t endLine) {
        const sv text = raw.substr(offset(firstLine), offset(endLine) - offset(firstLine));
        patch += text;
        if (!patch.empty() && patch.back() != '\n')
            patch += '\n';
    };
    append(file.firstLine, file.hunks.front().firstLine); // "diff --git" up to the first "@@"
    for (size_t h : hunks)
        append(file.hunks[h].firstLine, file.hunks[h].firstLine + file.hunks[h].lineCount);
    return patch;
}

std::string buildLinePatch(sv raw, const File &file, const std::vector<size_t> &lines, bool reverse)
{
    if (file.hunks.empty() || lines.empty() || file.combined || file.binary)
        return {};

    std::vector<size_t> chosen = lines;
    std::sort(chosen.begin(), chosen.end());
    chosen.erase(std::unique(chosen.begin(), chosen.end()), chosen.end());
    auto isChosen = [&](size_t line) { return std::binary_search(chosen.begin(), chosen.end(), line); };

    // Where each line starts, as in buildPatch.
    const size_t fileEnd = file.firstLine + file.lineCount;
    std::vector<size_t> starts;
    starts.reserve(fileEnd + 1);
    for (size_t pos = 0; pos < raw.size() && starts.size() <= fileEnd;) {
        starts.push_back(pos);
        const size_t nl = raw.find('\n', pos);
        pos = nl == sv::npos ? raw.size() : nl + 1;
    }
    starts.push_back(raw.size());
    if (starts.size() <= file.hunks.front().firstLine)
        return {};
    auto lineText = [&](size_t line) {
        const size_t begin = starts[std::min(line, starts.size() - 1)];
        size_t end = starts[std::min(line + 1, starts.size() - 1)];
        sv text = raw.substr(begin, end - begin);
        while (!text.empty() && text.back() == '\n')
            text.remove_suffix(1);
        return text;
    };

    // A whole new or deleted file can only be taken whole.
    if (file.status == FileStatus::Added || file.status == FileStatus::Deleted) {
        for (const Hunk &h : file.hunks) {
            for (size_t l = h.firstLine + 1; l < h.firstLine + h.lineCount; ++l) {
                const sv t = lineText(l);
                if (!t.empty() && (t[0] == '+' || t[0] == '-') && !isChosen(l))
                    return {};
            }
        }
    }

    std::string patch;
    if (file.status == FileStatus::Renamed || file.status == FileStatus::Copied) {
        // Applied as it is, the header would undo the rename. Only the lines change.
        const std::string &path = file.newPath;
        for (char c : path) {
            if (c == '"' || c == '\\' || static_cast<unsigned char>(c) < 0x20)
                return {}; // git would quote this name: not worth getting wrong
        }
        patch += "diff --git a/" + path + " b/" + path + "\n--- a/" + path + "\n+++ b/" + path + "\n";
    } else {
        const sv header = raw.substr(starts[file.firstLine],
                                      starts[std::min(file.hunks.front().firstLine, starts.size() - 1)] - starts[file.firstLine]);
        patch += header;
        if (!patch.empty() && patch.back() != '\n')
            patch += '\n';
    }

    int delta = 0; // new lines minus old lines in the hunks written so far
    bool any = false;
    for (const Hunk &h : file.hunks) {
        bool touched = false;
        for (size_t l = h.firstLine + 1; l < h.firstLine + h.lineCount && !touched; ++l) {
            const sv t = lineText(l);
            touched = !t.empty() && (t[0] == '+' || t[0] == '-') && isChosen(l);
        }
        if (!touched)
            continue;

        std::string body;
        int oldCount = 0;
        int newCount = 0;
        bool lastKept = false;           // for a "\ No newline" note: did the line before it stay?
        bool lastMadeContext = false;    // ...and was it a change that we turned into context?
        bool endsWithoutNewline = false; // such a line, with its note, is where the file ends
        bool refused = false;
        for (size_t l = h.firstLine + 1; l < h.firstLine + h.lineCount; ++l) {
            const sv t = lineText(l);
            const char c = t.empty() ? ' ' : t[0];
            auto emit = [&](char mark) {
                if (mark != ' ' && endsWithoutNewline)
                    refused = true; // a change after a line that has no end: it cannot be told apart from adding to it
                body += mark;
                body += t.empty() ? sv() : t.substr(1);
                body += '\n';
                lastKept = true;
                lastMadeContext = mark == ' ' && c != ' ';
            };
            if (c == '\\') {
                if (lastKept) {
                    body += t;
                    body += '\n';
                    if (lastMadeContext)
                        endsWithoutNewline = true;
                }
            } else if (c == '+') {
                if (isChosen(l)) {
                    emit('+');
                    ++newCount;
                } else if (reverse) {
                    emit(' ');
                    ++oldCount;
                    ++newCount;
                } else {
                    lastKept = false;
                }
            } else if (c == '-') {
                if (isChosen(l)) {
                    emit('-');
                    ++oldCount;
                } else if (!reverse) {
                    emit(' ');
                    ++oldCount;
                    ++newCount;
                } else {
                    lastKept = false;
                }
            } else {
                emit(' ');
                ++oldCount;
                ++newCount;
            }
        }
        if (refused)
            return {};

        // Numbers: a start is the first line, or the line before when the count is 0.
        const int oldFirst = h.oldCount > 0 ? h.oldStart : h.oldStart + 1;
        const int newFirst = h.newCount > 0 ? h.newStart : h.newStart + 1;
        int oldStart;
        int newStart;
        if (!reverse) {
            const int first = oldFirst;
            oldStart = oldCount > 0 ? first : first - 1;
            newStart = newCount > 0 ? first + delta : first + delta - 1;
        } else {
            const int first = newFirst;
            newStart = newCount > 0 ? first : first - 1;
            oldStart = oldCount > 0 ? first - delta : first - delta - 1;
        }
        delta += newCount - oldCount;

        // Keep git's "function name" text after the second "@@".
        const sv original = lineText(h.firstLine);
        const size_t close = original.find("@@", 2);
        const sv tail = close == sv::npos ? sv() : original.substr(close + 2);
        patch += "@@ -" + std::to_string(oldStart) + "," + std::to_string(oldCount) + " +" + std::to_string(newStart)
            + "," + std::to_string(newCount) + " @@";
        patch += tail;
        patch += '\n';
        patch += body;
        any = true;
    }
    return any ? patch : std::string();
}

} // namespace diff
