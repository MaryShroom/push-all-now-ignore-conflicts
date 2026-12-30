#include "Search.h"

#include <algorithm>

namespace search {

namespace {
constexpr size_t kDefaultWindow = 256 * 1024;
size_t g_window = kDefaultWindow;

QString expand(const QRegularExpressionMatch &match, const QString &replacement, bool regex)
{
    if (!regex)
        return replacement;
    QString out;
    const int n = int(replacement.size());
    for (int i = 0; i < n; ++i) {
        const QChar c = replacement.at(i);
        if ((c == QLatin1Char('\\') || c == QLatin1Char('$')) && i + 1 < n) {
            const QChar next = replacement.at(i + 1);
            if (next.isDigit() && next.unicode() <= u'9') {
                out += match.captured(next.digitValue());
                ++i;
                continue;
            }
            if (c == QLatin1Char('\\')) {
                if (next == QLatin1Char('n')) {
                    out += QLatin1Char('\n');
                    ++i;
                    continue;
                }
                if (next == QLatin1Char('t')) {
                    out += QLatin1Char('\t');
                    ++i;
                    continue;
                }
                if (next == QLatin1Char('\\')) {
                    out += QLatin1Char('\\');
                    ++i;
                    continue;
                }
            } else if (next == QLatin1Char('$')) {
                out += QLatin1Char('$');
                ++i;
                continue;
            }
        }
        out += c;
    }
    return out;
}

// Turns UTF-16 positions of a string made from UTF-8 bytes back into byte
// offsets. Positions must not go backwards.
class Utf16ToByte
{
public:
    explicit Utf16ToByte(const std::string &utf8) : m_s(utf8) {}
    size_t at(size_t unit)
    {
        while (m_unit < unit && m_byte < m_s.size()) {
            const unsigned char lead = static_cast<unsigned char>(m_s[m_byte]);
            size_t length = 1;
            if (lead >= 0xF0)
                length = 4;
            else if (lead >= 0xE0)
                length = 3;
            else if (lead >= 0xC0)
                length = 2;
            m_byte = std::min(m_s.size(), m_byte + length);
            m_unit += length == 4 ? 2 : 1;
        }
        return m_byte;
    }

private:
    const std::string &m_s;
    size_t m_byte = 0;
    size_t m_unit = 0;
};

struct Window {
    size_t start = 0;
    size_t end = 0;
    std::string utf8;
    QString text;
};

// [start, end) from the line start at or before `start`, about g_window bytes,
// ending after a line break.
Window loadForward(const Rope &rope, size_t start)
{
    Window w;
    w.start = start;
    size_t end = std::min(rope.size(), start + g_window);
    if (end < rope.size()) {
        const size_t lineEnd = rope.lineEnd(rope.lineOfOffset(end));
        end = std::min(rope.size(), lineEnd + 1);
    }
    w.end = std::max(end, std::min(rope.size(), start));
    w.utf8 = rope.substr(w.start, w.end - w.start);
    w.text = QString::fromUtf8(w.utf8.data(), qsizetype(w.utf8.size()));
    return w;
}

// The window that ends at `end` (a line start, or the end of the text).
Window loadBackward(const Rope &rope, size_t end)
{
    size_t start = end > g_window ? end - g_window : 0;
    if (start > 0)
        start = rope.lineStart(rope.lineOfOffset(start));
    Window w;
    w.start = start;
    w.end = end;
    w.utf8 = rope.substr(start, end - start);
    w.text = QString::fromUtf8(w.utf8.data(), qsizetype(w.utf8.size()));
    return w;
}

// Calls visit(match, bytes) for each non-empty match from UTF-16 position
// `startUnit`; visit returns false to stop.
template<class Visit>
void scan(const Window &w, const QRegularExpression &re, size_t startUnit, Visit &&visit)
{
    Utf16ToByte bytes(w.utf8);
    QRegularExpressionMatchIterator it = re.globalMatch(w.text, qsizetype(startUnit));
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (m.capturedLength() == 0)
            continue;
        const size_t s = bytes.at(size_t(m.capturedStart()));
        const size_t e = bytes.at(size_t(m.capturedEnd()));
        if (!visit(m, Match{w.start + s, w.start + e}))
            return;
    }
}

size_t utf16Of(const Rope &rope, size_t from, size_t to)
{
    return rope.utf16Distance(from, to);
}
} // namespace

Query::Query(const QString &pattern, Options options) : m_pattern(pattern), m_options(options)
{
    if (pattern.isEmpty())
        return;
    QString source = options.regex ? pattern : QRegularExpression::escape(pattern);
    if (options.wholeWord)
        source = QStringLiteral("(?<![\\p{L}\\p{N}_])(?:") + source + QStringLiteral(")(?![\\p{L}\\p{N}_])");
    QRegularExpression::PatternOptions flags = QRegularExpression::UseUnicodePropertiesOption;
    if (!options.matchCase)
        flags |= QRegularExpression::CaseInsensitiveOption;
    if (options.regex)
        flags |= QRegularExpression::MultilineOption;
    m_regex = QRegularExpression(source, flags);
}

QString Query::error() const
{
    if (m_pattern.isEmpty() || m_regex.isValid())
        return {};
    return m_regex.errorString();
}

void setWindowBytesForTesting(size_t bytes) { g_window = std::max<size_t>(bytes, 1); }
void resetWindowBytes() { g_window = kDefaultWindow; }

std::vector<Match> findAll(const Rope &rope, const Query &query, size_t limit, std::stop_token stop, bool *limited)
{
    std::vector<Match> out;
    if (limited)
        *limited = false;
    if (!query.isValid() || limit == 0)
        return out;
    size_t pos = 0;
    while (pos < rope.size()) {
        if (stop.stop_requested())
            return out;
        const Window w = loadForward(rope, pos);
        bool full = false;
        scan(w, query.regex(), 0, [&](const QRegularExpressionMatch &, Match m) {
            if (out.size() >= limit) {
                full = true;
                return false;
            }
            out.push_back(m);
            return !stop.stop_requested();
        });
        if (full) {
            if (limited)
                *limited = true;
            return out;
        }
        pos = w.end;
    }
    return out;
}

std::optional<Match> findNext(const Rope &rope, const Query &query, size_t from, bool *wrapped)
{
    if (wrapped)
        *wrapped = false;
    if (!query.isValid() || rope.empty())
        return std::nullopt;
    from = std::min(from, rope.size());
    const size_t fromLineStart = rope.lineStart(rope.lineOfOffset(from));

    std::optional<Match> found;
    auto searchFrom = [&](size_t pos, size_t stopAtLineStart, bool firstWindowSkipsBefore) {
        bool first = true;
        while (pos < rope.size() && !found) {
            if (pos > stopAtLineStart)
                break;
            const Window w = loadForward(rope, pos);
            const size_t startUnit = (first && firstWindowSkipsBefore) ? utf16Of(rope, w.start, from) : 0;
            first = false;
            scan(w, query.regex(), startUnit, [&](const QRegularExpressionMatch &, Match m) {
                found = m;
                return false;
            });
            pos = w.end;
        }
    };
    searchFrom(fromLineStart, SIZE_MAX, true);
    if (found)
        return found;
    searchFrom(0, fromLineStart, false);
    if (found && wrapped)
        *wrapped = true;
    return found;
}

std::optional<Match> findPrevious(const Rope &rope, const Query &query, size_t before, bool *wrapped)
{
    if (wrapped)
        *wrapped = false;
    if (!query.isValid() || rope.empty())
        return std::nullopt;
    before = std::min(before, rope.size());

    auto lastIn = [&](size_t windowEnd, size_t startLimit, size_t endLimit) -> std::optional<Match> {
        // Matches that start in [startLimit, endLimit), the last of them.
        std::optional<Match> best;
        size_t end = windowEnd;
        while (end > startLimit) {
            const Window w = loadBackward(rope, end);
            scan(w, query.regex(), 0, [&](const QRegularExpressionMatch &, Match m) {
                if (m.start < endLimit && m.start >= startLimit)
                    best = m;
                return m.start < endLimit;
            });
            if (best)
                return best;
            if (w.start == 0)
                break;
            end = w.start;
        }
        return best;
    };

    const size_t beforeLineEnd = std::min(rope.size(), rope.lineEnd(rope.lineOfOffset(before)) + 1);
    if (auto m = lastIn(beforeLineEnd, 0, before))
        return m;
    // Round to the end: matches starting at or after `before`.
    const size_t beforeLineStart = rope.lineStart(rope.lineOfOffset(before));
    if (auto m = lastIn(rope.size(), beforeLineStart, SIZE_MAX)) {
        if (wrapped)
            *wrapped = true;
        return m;
    }
    return std::nullopt;
}

QString replacementFor(const Rope &rope, const Query &query, Match match, const QString &replacement)
{
    if (!query.options().regex)
        return replacement;
    // Match again at the same place, with the text around it, to get the groups.
    const size_t first = rope.lineStart(rope.lineOfOffset(match.start));
    size_t last = rope.lineEnd(rope.lineOfOffset(std::min(match.end, rope.size())));
    if (last < rope.size())
        last = rope.lineEnd(rope.lineOfOffset(last + 1)); // one more line for lookahead
    Window w;
    w.start = first;
    w.end = last;
    w.utf8 = rope.substr(first, last - first);
    w.text = QString::fromUtf8(w.utf8.data(), qsizetype(w.utf8.size()));
    const size_t unit = utf16Of(rope, first, match.start);
    const QRegularExpressionMatch m = query.regex().match(w.text, qsizetype(unit), QRegularExpression::NormalMatch,
                                                         QRegularExpression::AnchorAtOffsetMatchOption);
    if (!m.hasMatch())
        return expand(QRegularExpressionMatch(), replacement, false);
    return expand(m, replacement, true);
}

std::vector<Replacement> replaceAll(const Rope &rope, const Query &query, const QString &replacement,
                                    std::stop_token stop)
{
    std::vector<Replacement> out;
    if (!query.isValid())
        return out;
    const bool regex = query.options().regex;
    size_t pos = 0;
    while (pos < rope.size()) {
        if (stop.stop_requested())
            return {};
        const Window w = loadForward(rope, pos);
        scan(w, query.regex(), 0, [&](const QRegularExpressionMatch &m, Match range) {
            out.push_back({range.start, range.end - range.start, expand(m, replacement, regex).toUtf8().toStdString()});
            return !stop.stop_requested();
        });
        pos = w.end;
    }
    if (stop.stop_requested())
        return {};
    return out;
}

} // namespace search
