#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Reads the text of `git diff` into a form a viewer can use. No Qt.
//
// Lines are numbered the way a viewer splits the raw text: by '\n', starting
// at 0. The parser never changes the text, it only describes each line, so
// a viewer can show the raw bytes and look up how to color line N.
namespace diff {

enum class LineKind : uint8_t {
    Header,  // "diff --git", "index", "---", "+++", mode and rename lines, anything else
    Hunk,    // "@@ -1,3 +1,4 @@"
    Context, // unchanged line
    Added,
    Removed,
    Note,    // "\ No newline at end of file"
};

struct Line {
    LineKind kind = LineKind::Header;
    int oldNumber = 0; // line number in the old file, 0 when the line has none
    int newNumber = 0; // line number in the new file, 0 when the line has none
};

struct Hunk {
    size_t firstLine = 0; // the "@@" line
    size_t lineCount = 0; // including the "@@" line
    int oldStart = 0;
    int oldCount = 0;
    int newStart = 0;
    int newCount = 0;
};

enum class FileStatus { Modified, Added, Deleted, Renamed, Copied };

struct File {
    std::string oldPath; // empty for a new file
    std::string newPath; // empty for a deleted file
    FileStatus status = FileStatus::Modified;
    bool binary = false;
    bool combined = false; // a merge conflict shown as "diff --cc"
    size_t firstLine = 0;
    size_t lineCount = 0;
    int added = 0;
    int removed = 0;
    std::vector<Hunk> hunks;

    const std::string &displayPath() const { return newPath.empty() ? oldPath : newPath; }
};

struct Parsed {
    std::vector<Line> lines;
    std::vector<File> files;
    int maxNumber = 0; // the largest line number, for sizing a gutter
};

// Never fails: text that is not a diff gives header lines and no files, and a
// diff that stops in the middle of a hunk is read as far as it goes.
Parsed parse(std::string_view raw);

// A patch with the file's header and only the chosen hunks (indexes into
// file.hunks, in any order they appear in the file). `raw` must be the text
// that `file` was parsed from. Empty when the file has no hunks or an index is
// out of range. The result applies with `git apply`.
std::string buildPatch(std::string_view raw, const File &file, const std::vector<size_t> &hunks);

// A patch with only some of the changed lines. `lines` are line numbers of
// `raw` (Parsed::lines), and only Added and Removed ones count. Hunks with no
// chosen line are left out.
//
// A line that is not chosen stays as it is on the side the patch is applied
// to, so it has to be written differently depending on where that is:
//  - reverse = false: for `git apply` on the old side (stage a change from the
//    working tree diff). An unchosen "-" line is still there, so it becomes
//    context. An unchosen "+" line does not exist yet, so it is dropped.
//  - reverse = true: for `git apply --reverse` on the new side (unstage, or
//    discard). An unchosen "+" line is there, so it becomes context. An
//    unchosen "-" line is gone, so it is dropped.
// Hunk headers are recounted. Empty when nothing usable is chosen, when `file`
// is a merge diff, and for a new or deleted file unless every change in it is
// chosen (a half-added file has no old side to apply to).
std::string buildLinePatch(std::string_view raw, const File &file, const std::vector<size_t> &lines,
                           bool reverse);

} // namespace diff
