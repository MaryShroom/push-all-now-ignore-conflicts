#pragma once

#include "Search.h"

#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <functional>
#include <set>
#include <stop_token>
#include <vector>

// Find and replace across the files of a folder. No widgets; everything here
// can run on a thread of its own.
//
// - The files: in a git repository, the tracked and the untracked files that
//   are not ignored (`git ls-files`); elsewhere every file under the folder
//   except `.git`. Symbolic links are left out, so a search never leaves the
//   folder.
// - A file is read the way the editor reads it: a UTF-8 BOM is dropped and line
//   endings become "\n". Binary files (a NUL in the first 8 KB), files that are
//   not valid UTF-8 and files over the size limit are skipped and counted.
// - A file with unsaved changes is searched as it is in the editor (`unsaved`).
namespace filesearch {

// A list of patterns ("*.cpp, src/, !x" without the "!"), matched against paths
// relative to the folder, with "/" between parts.
//   `*` any run of characters but "/", `**` any run, `?` one character,
//   `[abc]` a set. A pattern without "/" matches a file or folder of that name
//   at any depth ("build" or "*.min.js"); with "/" it matches from the folder
//   ("src/term"). A match on a folder takes everything under it.
class GlobSet
{
public:
    GlobSet() = default;
    // Patterns are separated by commas or line breaks; blanks are ignored.
    static GlobSet parse(const QString &list);
    bool isEmpty() const { return m_patterns.isEmpty(); }
    bool matches(const QString &relativePath) const;

private:
    QList<QRegularExpression> m_patterns;
};

struct LineHit {
    int line = 0;       // from 0
    int column = 0;     // UTF-16 units from the start of the line
    int length = 0;     // UTF-16 units of the match on its first line
    size_t offset = 0;  // byte offset of the match in the file as the editor sees it
    QString text;       // the line, trimmed and cut short for showing
    int textColumn = 0; // where the match starts in `text`
    int textLength = 0; // how much of `text` it covers
};

struct FileResult {
    QString path;         // absolute
    QString relativePath; // from the folder
    std::vector<LineHit> hits;
    qint64 size = 0;      // on disk when searched, to notice a change before replacing
    qint64 mtimeMs = 0;
    bool unsaved = false; // searched as in an editor, not as on disk
    bool truncated = false; // more matches than the per-file limit
};

struct Params {
    QString root;
    search::Query query;
    GlobSet include; // empty: every file
    GlobSet exclude;
    qint64 maxFileBytes = 10 * 1024 * 1024;
    size_t maxMatches = 10000;
    size_t maxPerFile = 1000;
    QHash<QString, QString> unsaved; // absolute path -> the editor's text
};

struct Summary {
    size_t filesListed = 0;
    size_t filesSearched = 0;
    size_t filesWithMatches = 0;
    size_t matches = 0;
    size_t skippedBinary = 0;
    size_t skippedLarge = 0;
    size_t skippedEncoding = 0;
    bool limited = false; // stopped at maxMatches
    bool stopped = false; // asked to stop
    bool usedGit = false;
};

// The files to search, relative to `root`, sorted.
QStringList listFiles(const QString &root, std::stop_token stop, bool *usedGit = nullptr);

// Searches; `onResult` gets each file that has matches, in file order, on the
// calling thread.
Summary run(const Params &params, std::stop_token stop, const std::function<void(FileResult &&)> &onResult);

enum class Skip { None, Unreadable, Binary, TooLarge, Encoding };
struct Loaded {
    std::string text; // BOM dropped, "\n" line ends
    bool bom = false;
    QString eol = QStringLiteral("\n"); // the file's own: "\n", "\r\n" or "\r"
    bool mixedEol = false;
};
Skip loadFile(const QString &path, qint64 maxBytes, Loaded *out);

struct ReplaceResult {
    enum class Status { Replaced, Stale, Unreadable, Skipped, Invalid, WriteFailed };
    Status status = Status::Replaced;
    size_t count = 0;
    QString message; // why it was not done
};
// Replaces the matches of `query` that start at the byte offsets in `chosen`
// (offsets as in LineHit::offset) in the file on disk. Nothing is written when
// the file changed since the search (size or modification time differ from the
// expected ones), is not text, has mixed line endings, or no longer has exactly
// those matches. The write is atomic and keeps the file's permissions, line
// endings and BOM.
ReplaceResult replaceInFile(const QString &path, const search::Query &query, const QString &replacement,
                            const std::set<size_t> &chosen, qint64 expectedSize, qint64 expectedMtimeMs,
                            qint64 maxBytes = 10 * 1024 * 1024);

} // namespace filesearch
