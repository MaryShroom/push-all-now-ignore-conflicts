#pragma once

#include "ByteRange.h"
#include "Rope.h"

#include <QRegularExpression>
#include <QString>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

// Find and replace over a Rope. No widgets; every function can run on a thread
// of its own, since a Rope snapshot is immutable.
//
// - Text is searched a window at a time (about 256 KB, always whole lines), so a
//   huge file is never turned into one huge string. A match that would have to
//   cross two windows is not found; that needs a pattern spanning more than
//   256 KB of lines, or a pattern that matches line breaks across a window edge.
// - Plain text and regular expressions (PCRE, with Unicode properties; `^` and
//   `$` match at every line). Empty matches (`a*`, `^`) are skipped.
// - Whole word: the match must not touch a letter, digit or underscore on
//   either side.
namespace search {

using Match = ByteRange;

struct Options {
    bool matchCase = false;
    bool wholeWord = false;
    bool regex = false;
    bool operator==(const Options &) const = default;
};

class Query
{
public:
    Query() = default;
    Query(const QString &pattern, Options options);

    bool isEmpty() const { return m_pattern.isEmpty(); }
    // Non-empty and a pattern that compiles.
    bool isValid() const { return !m_pattern.isEmpty() && m_regex.isValid(); }
    // Why an invalid regular expression does not compile; empty otherwise.
    QString error() const;
    const QRegularExpression &regex() const { return m_regex; }
    const Options &options() const { return m_options; }

private:
    QString m_pattern;
    Options m_options;
    QRegularExpression m_regex;
};

// Every match in order, up to `limit`; `*limited` says there were more. Stops
// early (returning what it has) when `stop` is requested.
std::vector<Match> findAll(const Rope &rope, const Query &query, size_t limit,
                           std::stop_token stop = {}, bool *limited = nullptr);

// The first match starting at or after `from`; with nothing there it goes round
// to the start (`*wrapped` is then true). None when the text has no match.
std::optional<Match> findNext(const Rope &rope, const Query &query, size_t from, bool *wrapped = nullptr);

// The last match starting before `before`, going round to the end when there is
// none.
std::optional<Match> findPrevious(const Rope &rope, const Query &query, size_t before, bool *wrapped = nullptr);

// What `match` (a match of `query` in `rope`) is replaced with. In a regular
// expression `\1`..`\9` and `$1`..`$9` are the groups (`\0` and `$0` the whole
// match), `\n` and `\t` are a line break and a tab, `\\` is a backslash and `$$`
// a dollar sign. Plain text is used as it is.
QString replacementFor(const Rope &rope, const Query &query, Match match, const QString &replacement);

struct Replacement {
    size_t start = 0;
    size_t length = 0;
    std::string text;
};
// All matches with their replacements, in order. Empty when stopped early.
std::vector<Replacement> replaceAll(const Rope &rope, const Query &query, const QString &replacement,
                                    std::stop_token stop = {});

void setWindowBytesForTesting(size_t bytes);
void resetWindowBytes();

} // namespace search
