#include "EditSession.h"

#include "CellLayout.h"
#include "RopeCells.h"

#include <algorithm>
#include <cctype>
#include <optional>

namespace {

enum class Kind { Space, Word, Other };

Kind kindOf(char32_t c)
{
    if (c == ' ' || c == '\t')
        return Kind::Space;
    if (c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
        return Kind::Word;
    if (c < 0x80)
        return Kind::Other;
    // Beyond ASCII: letters and digits of every script count as word characters.
    // Spaces and punctuation blocks do not.
    if (c == 0xA0 || (c >= 0x2000 && c <= 0x206F) || (c >= 0x3000 && c <= 0x303F) || (c >= 0xFF00 && c <= 0xFF0F))
        return c == 0xA0 || (c >= 0x2000 && c <= 0x200A) || c == 0x3000 ? Kind::Space : Kind::Other;
    return Kind::Word;
}

size_t prevCharStart(const std::string &s, size_t i)
{
    do {
        --i;
    } while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80);
    return i;
}

} // namespace

void EditSession::reset(std::string_view text)
{
    m_buffer.reset(text);
    m_history.clear();
    m_selections = SelectionSet();
}

void EditSession::setSelections(SelectionSet selections)
{
    const Rope &rope = m_buffer.rope();
    selections.clamp(rope.size(), [&](size_t offset) {
        while (offset > 0 && !rope.isCharBoundary(offset))
            --offset;
        return offset;
    });
    if (!(selections == m_selections))
        m_buffer.breakUndoCoalescing();
    m_selections = std::move(selections);
}

// ---- offsets through edits ----------------------------------------------------

// Where `offset` ends up after all `intents` (ascending, not overlapping, in the
// coordinates of the text before) are applied. An insertion exactly at `offset`
// pushes it along unless `stayBefore`. An offset inside replaced text goes to
// the start of the replacement (after it, unless `stayBefore`).
size_t EditSession::mapOffset(const std::vector<Intent> &intents, size_t offset, bool stayBefore)
{
    long long delta = 0;
    for (const Intent &e : intents) {
        const size_t end = e.start + e.length;
        const long long change = static_cast<long long>(e.text.size()) - static_cast<long long>(e.length);
        if (end < offset) {
            delta += change;
        } else if (end == offset) {
            if (e.length == 0 && stayBefore)
                break;
            delta += change;
        } else if (e.start < offset) {
            return static_cast<size_t>(static_cast<long long>(e.start) + delta + (stayBefore ? 0 : static_cast<long long>(e.text.size())));
        } else {
            break;
        }
    }
    return static_cast<size_t>(static_cast<long long>(offset) + delta);
}

// Every selection becomes a caret after the text that replaced it.
SelectionSet EditSession::cursorsAfter(const std::vector<Intent> &intents) const
{
    std::vector<Selection> out;
    for (const Selection &s : m_selections.items()) {
        const size_t p = mapOffset(intents, s.end(), false);
        out.push_back({p, p, std::nullopt});
    }
    return SelectionSet(std::move(out), m_selections.primaryIndex());
}

void EditSession::commit(const std::vector<Intent> &intents, SelectionSet after)
{
    if (intents.empty()) {
        m_selections = std::move(after);
        return;
    }
    const SelectionSet before = m_selections;
    const uint64_t stepBefore = m_buffer.undoStepId();
    const bool several = intents.size() > 1;
    if (several)
        m_buffer.beginGroup();
    for (size_t i = intents.size(); i-- > 0;)
        m_buffer.replace(intents[i].start, intents[i].length, intents[i].text);
    if (several)
        m_buffer.endGroup();
    m_selections = std::move(after);
    const uint64_t step = m_buffer.undoStepId();
    if (step != 0) {
        StepSelections &remembered = m_history[step];
        if (step != stepBefore)
            remembered.before = before;
        remembered.after = m_selections;
    }
}

bool EditSession::replaceRanges(const std::vector<RangeEdit> &edits)
{
    if (edits.empty())
        return false;
    std::vector<Intent> intents;
    intents.reserve(edits.size());
    long delta = 0; // how much earlier edits moved the text
    size_t caret = 0;
    for (const RangeEdit &e : edits) {
        intents.push_back(Intent{e.start, e.length, e.text});
        caret = size_t(long(e.start) + delta) + e.text.size();
        delta += long(e.text.size()) - long(e.length);
    }
    m_buffer.breakUndoCoalescing();
    commit(intents, SelectionSet(Selection{caret, caret, std::nullopt}));
    m_buffer.breakUndoCoalescing();
    return true;
}

// ---- moving -------------------------------------------------------------------

size_t EditSession::columnAt(size_t offset) const
{
    const Rope &rope = m_buffer.rope();
    const size_t line = rope.lineOfOffset(offset);
    return cell::columnOfOffset(rope, rope.lineStart(line), offset, m_tabWidth);
}

EditSession::Row EditSession::findRow(size_t offset, long rows, bool *moved) const
{
    if (m_rowFinder)
        return m_rowFinder(offset, rows, moved);
    const Rope &rope = m_buffer.rope();
    const size_t line = rope.lineOfOffset(offset);
    const long last = long(rope.lineCount()) - 1;
    const size_t target = size_t(std::clamp(long(line) + rows, 0L, last));
    if (moved)
        *moved = target != line;
    return {rope.lineStart(target), rope.lineEnd(target), 0};
}

// The column of `offset` as it is on screen, counted from the left edge of its row.
size_t EditSession::screenColumn(const Row &row, size_t offset) const
{
    const size_t column = columnAt(offset);
    return column - std::min(column, row.startColumn) + row.indent;
}

// The offset at `column` cells (on screen) into the row, kept inside it.
size_t EditSession::offsetInRow(const Row &row, size_t column) const
{
    const size_t line = m_buffer.rope().lineOfOffset(row.start);
    column = column > row.indent ? column - row.indent : 0;
    const size_t at = offsetAtColumn(line, row.startColumn + column);
    return std::clamp(at, row.start, std::max(row.start, row.end));
}

size_t EditSession::offsetAtColumn(size_t line, size_t column) const
{
    const Rope &rope = m_buffer.rope();
    return cell::offsetOfColumn(rope, rope.lineStart(line), rope.lineEnd(line), column, m_tabWidth);
}

namespace {

// The text of a line near `offset`, at most `kWindow` bytes each way, cut on
// character boundaries. Word commands never look further, so a line of
// megabytes costs no more than a short one.
constexpr size_t kWindow = 8192;
struct Window {
    std::string text;
    size_t base = 0; // the offset of text[0]
};

Window windowAround(const Rope &rope, size_t lineStart, size_t lineEnd, size_t offset)
{
    size_t from = std::max(lineStart, offset > kWindow ? offset - kWindow : 0);
    while (from < offset && !rope.isCharBoundary(from))
        ++from;
    size_t to = std::min(lineEnd, offset + kWindow);
    while (to < lineEnd && !rope.isCharBoundary(to))
        ++to;
    return {rope.substr(from, to - from), from};
}

} // namespace

size_t EditSession::wordBoundary(size_t offset, bool forward) const
{
    const Rope &rope = m_buffer.rope();
    const size_t line = rope.lineOfOffset(offset);
    const size_t lineStart = rope.lineStart(line);
    const size_t lineEnd = rope.lineEnd(line);
    const Window window = windowAround(rope, lineStart, lineEnd, offset);
    const std::string &text = window.text;
    size_t i = offset - window.base;
    if (forward) {
        if (offset >= lineEnd)
            return line + 1 < rope.lineCount() ? offset + 1 : offset;
        auto kindAt = [&](size_t at) { return kindOf(cell::decode(text, at).codePoint); };
        auto step = [&](size_t at) { return at + cell::decode(text, at).length; };
        while (i < text.size() && kindAt(i) == Kind::Space)
            i = step(i);
        if (i < text.size()) {
            const Kind k = kindAt(i);
            while (i < text.size() && kindAt(i) == k)
                i = step(i);
        }
    } else {
        if (offset == lineStart)
            return line > 0 ? offset - 1 : offset;
        auto kindBefore = [&](size_t at) { return kindOf(cell::decode(text, prevCharStart(text, at)).codePoint); };
        while (i > 0 && kindBefore(i) == Kind::Space)
            i = prevCharStart(text, i);
        if (i > 0) {
            const Kind k = kindBefore(i);
            while (i > 0 && kindBefore(i) == k)
                i = prevCharStart(text, i);
        }
    }
    return window.base + i;
}

size_t EditSession::headForMove(const Selection &s, Move how, size_t lines, std::optional<size_t> *goal) const
{
    const Rope &rope = m_buffer.rope();
    const size_t head = s.head;
    const size_t line = rope.lineOfOffset(head);
    switch (how) {
    case Move::Left:
        return head == 0 ? 0 : rope.prevCharBoundary(head);
    case Move::Right:
        return head >= rope.size() ? head : rope.nextCharBoundary(head);
    case Move::Up:
    case Move::Down:
    case Move::PageUp:
    case Move::PageDown: {
        const bool up = how == Move::Up || how == Move::PageUp;
        const size_t step = how == Move::Up || how == Move::Down ? 1 : std::max<size_t>(1, lines);
        const Row current = findRow(head, 0, nullptr);
        const size_t column = s.goalColumn ? *s.goalColumn : screenColumn(current, head);
        *goal = column;
        bool moved = false;
        const Row target = findRow(head, up ? -long(step) : long(step), &moved);
        if (!moved) // the first or the last row
            return up ? current.start : current.end;
        return offsetInRow(target, column);
    }
    case Move::WordLeft:
        return wordBoundary(head, false);
    case Move::WordRight:
        return wordBoundary(head, true);
    case Move::LineStart: {
        const Row row = findRow(head, 0, nullptr);
        if (row.startColumn > 0) // a continuation row of a wrapped line
            return row.start;
        const size_t start = rope.lineStart(line);
        const std::string text = m_buffer.linePrefix(line, 4096);
        size_t blank = 0;
        while (blank < text.size() && (text[blank] == ' ' || text[blank] == '\t'))
            ++blank;
        const size_t firstText = start + blank;
        return head == firstText ? start : firstText;
    }
    case Move::LineEnd:
        return findRow(head, 0, nullptr).end;
    case Move::DocumentStart:
        return 0;
    case Move::DocumentEnd:
        return rope.size();
    }
    return head;
}

void EditSession::finishMove(std::vector<Selection> items)
{
    SelectionSet next(std::move(items), m_selections.primaryIndex());
    if (!(next == m_selections))
        m_buffer.breakUndoCoalescing();
    m_selections = std::move(next);
}

void EditSession::move(Move how, bool extend, size_t lines)
{
    std::vector<Selection> out;
    out.reserve(m_selections.size());
    for (const Selection &s : m_selections.items()) {
        Selection next;
        if (!extend && !s.empty() && (how == Move::Left || how == Move::Right)) {
            next.anchor = next.head = how == Move::Left ? s.start() : s.end();
        } else {
            std::optional<size_t> goal;
            next.head = headForMove(s, how, lines, &goal);
            next.anchor = extend ? s.anchor : next.head;
            next.goalColumn = goal;
        }
        out.push_back(next);
    }
    finishMove(std::move(out));
}

void EditSession::selectAll()
{
    finishMove({Selection{0, m_buffer.size(), std::nullopt}});
}

bool EditSession::addCaret(int lineDelta)
{
    const Selection &from = lineDelta < 0 ? m_selections.items().front() : m_selections.items().back();
    bool moved = false;
    const Row target = findRow(from.head, lineDelta < 0 ? -1 : 1, &moved);
    if (!moved)
        return false;
    const Row current = findRow(from.head, 0, nullptr);
    const size_t column = from.goalColumn ? *from.goalColumn : screenColumn(current, from.head);
    const size_t at = offsetInRow(target, column);
    SelectionSet next = m_selections;
    next.add({at, at, column}, true);
    m_buffer.breakUndoCoalescing();
    m_selections = std::move(next);
    return true;
}

bool EditSession::selectNextOccurrence()
{
    const Rope &rope = m_buffer.rope();
    const Selection primary = m_selections.primary();
    if (primary.empty()) {
        const size_t line = rope.lineOfOffset(primary.head);
        const Window window = windowAround(rope, rope.lineStart(line), rope.lineEnd(line), primary.head);
        const size_t lineStart = window.base;
        const std::string &text = window.text;
        const size_t at = primary.head - lineStart;
        auto kindAt = [&](size_t i) { return kindOf(cell::decode(text, i).codePoint); };
        size_t from = at;
        size_t to = at;
        if (to < text.size() && kindAt(to) == Kind::Word) {
            // inside or at the start of a word
        } else if (from > 0 && kindOf(cell::decode(text, prevCharStart(text, from)).codePoint) == Kind::Word) {
            to = from; // just after a word
        } else {
            return false;
        }
        while (from > 0 && kindOf(cell::decode(text, prevCharStart(text, from)).codePoint) == Kind::Word)
            from = prevCharStart(text, from);
        while (to < text.size() && kindAt(to) == Kind::Word)
            to += cell::decode(text, to).length;
        std::vector<Selection> items = m_selections.items();
        items[m_selections.primaryIndex()] = {lineStart + from, lineStart + to, std::nullopt};
        m_buffer.breakUndoCoalescing();
        m_selections = SelectionSet(std::move(items), m_selections.primaryIndex());
        return true;
    }

    const std::string needle = m_buffer.text(primary.start(), primary.end() - primary.start());
    const std::string all = m_buffer.text();
    auto taken = [&](size_t at) {
        return std::any_of(m_selections.items().begin(), m_selections.items().end(),
                           [&](const Selection &s) { return s.start() == at && s.end() == at + needle.size(); });
    };
    size_t at = all.find(needle, primary.end());
    for (size_t attempts = 0; attempts <= m_selections.size() + 1; ++attempts) {
        if (at == std::string::npos)
            at = all.find(needle, 0);
        if (at == std::string::npos)
            return false;
        if (!taken(at)) {
            SelectionSet next = m_selections;
            next.add({at, at + needle.size(), std::nullopt}, true);
            m_buffer.breakUndoCoalescing();
            m_selections = std::move(next);
            return true;
        }
        at = all.find(needle, at + 1);
    }
    return false;
}

// ---- editing ------------------------------------------------------------------

namespace {
std::string_view trimmed(std::string_view text)
{
    const size_t first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos)
        return {};
    const size_t last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}
size_t indentOf(std::string_view text) { return std::min(text.find_first_not_of(" \t"), text.size()); }
bool startsWord(std::string_view text, std::string_view word)
{
    return text.starts_with(word) && (text.size() == word.size() || !(std::isalnum(static_cast<unsigned char>(text[word.size()])) || text[word.size()] == '_'));
}

// The indentation a line of C-like code should have once `typed` (the line's text up to
// the caret, including the character just typed) is there: `else` lines up with the
// `if` it belongs to, `case` and `default` with the case before them. Empty when the
// line stays as it is. `indent` is its present indentation.
std::optional<std::string> alignedIndent(const Rope &rope, size_t line, std::string_view typed, std::string_view indent)
{
    const bool isElse = typed == "else";
    const bool isCase = typed.ends_with(':') && (startsWord(typed, "case") || typed == "default:");
    if (!isElse && !isCase)
        return std::nullopt;
    constexpr size_t kLines = 400;
    size_t seen = 0;
    bool skipping = false;
    size_t skipIndent = 0;
    for (size_t l = line; l-- > 0 && seen < kLines; ++seen) {
        const std::string text = rope.substr(rope.lineStart(l), rope.lineEnd(l) - rope.lineStart(l));
        const std::string_view body = trimmed(text);
        if (body.empty())
            continue;
        const size_t theirs = indentOf(text);
        const bool theirIsCase = startsWord(body, "case") || startsWord(body, "default");
        if (isCase) {
            if (skipping) {
                if (theirs > skipIndent)
                    continue; // inside the block that was closed
                skipping = false;
                if (theirs == skipIndent)
                    continue; // the line that opened it
            }
            if (theirs > indent.size())
                continue; // inside something nested
            if (body.starts_with('}') && theirs <= indent.size()) {
                skipping = true; // a block that ended here has cases of its own
                skipIndent = theirs;
                continue;
            }
            if (theirIsCase)
                return theirs < indent.size() ? std::optional<std::string>(text.substr(0, theirs)) : std::nullopt;
            if (theirs < indent.size())
                return std::nullopt; // the switch itself
            continue;
        }
        if (theirs >= indent.size())
            continue;
        const bool chain = startsWord(body, "if") || startsWord(body, "else") || body.starts_with("} else") || body.starts_with("}else");
        return chain ? std::optional<std::string>(text.substr(0, theirs)) : std::nullopt;
    }
    return std::nullopt;
}
} // namespace

bool EditSession::insertText(std::string_view text)
{
    std::vector<Intent> intents;
    // A closing bracket typed on a line of nothing but indentation takes one level off it.
    const bool closing = !m_openers.empty() && text.size() == 1 && (text[0] == '}' || text[0] == ')' || text[0] == ']');
    const Rope &rope = m_buffer.rope();
    for (const Selection &s : m_selections.items()) {
        if (s.empty() && text.empty())
            continue;
        size_t start = s.start();
        if (closing && s.empty()) {
            const size_t line = rope.lineOfOffset(start);
            const size_t lineStart = rope.lineStart(line);
            const size_t limit = start - lineStart;
            const std::string prefix = m_buffer.linePrefix(line, 4096);
            const bool onlyIndent = limit > 0 && limit <= prefix.size() &&
                                    prefix.find_first_not_of(" \t") >= limit;
            if (onlyIndent) {
                size_t take = 0;
                if (prefix[limit - 1] == '\t') {
                    take = 1;
                } else {
                    const size_t width = m_indentUnit[0] == '\t' ? static_cast<size_t>(m_tabWidth) : m_indentUnit.size();
                    while (take < width && take < limit && prefix[limit - 1 - take] == ' ')
                        ++take;
                }
                start -= take;
                intents.push_back({start, s.start() - start, std::string(text)});
                continue;
            }
        }
        // `else` and `case` typed on an indentation-only line line up with what they belong to.
        if (s.empty() && !m_openers.empty() && m_openers[0] == '{' && text.size() == 1 && (text[0] == 'e' || text[0] == ':')) {
            const size_t line = rope.lineOfOffset(start);
            const size_t lineStart = rope.lineStart(line);
            const size_t limit = start - lineStart;
            const std::string prefix = m_buffer.linePrefix(line, 4096);
            if (limit <= prefix.size() && limit > 0) {
                const std::string_view head(prefix.data(), limit);
                const size_t indentLength = indentOf(head);
                const std::string typed = std::string(head.substr(indentLength)) + std::string(text);
                if (indentLength < limit) {
                    if (auto target = alignedIndent(rope, line, typed, head.substr(0, indentLength))) {
                        intents.push_back({lineStart, limit, *target + typed});
                        continue;
                    }
                }
            }
        }
        intents.push_back({start, s.end() - start, std::string(text)});
    }
    if (intents.empty())
        return false;
    commit(intents, cursorsAfter(intents));
    return true;
}

namespace {
char closerFor(char opener)
{
    switch (opener) {
    case '{': return '}';
    case '(': return ')';
    case '[': return ']';
    default: return 0;
    }
}
} // namespace

bool EditSession::insertNewline()
{
    const Rope &rope = m_buffer.rope();
    std::vector<Intent> intents;
    std::vector<size_t> tails; // what follows the caret in the text inserted, for carets that stay in the middle
    for (const Selection &s : m_selections.items()) {
        const size_t line = rope.lineOfOffset(s.start());
        const size_t lineStart = rope.lineStart(line);
        const std::string text = m_buffer.linePrefix(line, 4096);
        const size_t limit = s.start() - lineStart; // only the indentation before the caret is kept
        size_t blank = 0;
        while (blank < text.size() && blank < limit && (text[blank] == ' ' || text[blank] == '\t'))
            ++blank;
        const std::string indent = text.substr(0, blank);
        std::string inserted = "\n" + indent;
        size_t tail = 0;
        if (!m_openers.empty() && limit <= text.size()) {
            // the last character before the caret that is not a space
            size_t before = limit;
            while (before > 0 && (text[before - 1] == ' ' || text[before - 1] == '\t'))
                --before;
            if (before > 0 && m_openers.find(text[before - 1]) != std::string::npos) {
                inserted += m_indentUnit;
                // the caret sits right in front of the matching closer: it gets its own line
                const char closer = closerFor(text[before - 1]);
                if (closer && s.empty() && s.start() < rope.size() && before == limit &&
                    rope.substr(s.start(), 1)[0] == closer) {
                    tail = 1 + indent.size();
                    inserted += "\n" + indent;
                }
            }
        }
        intents.push_back({s.start(), s.end() - s.start(), std::move(inserted)});
        tails.push_back(tail);
    }
    SelectionSet after = cursorsAfter(intents);
    std::vector<Selection> moved = after.items();
    for (size_t i = 0; i < moved.size(); ++i) {
        moved[i].anchor = moved[i].head = moved[i].head - tails[i];
    }
    commit(intents, SelectionSet(std::move(moved), after.primaryIndex()));
    return true;
}

namespace {
// Sorts, and joins ranges that overlap, so deleting around several carets
// never asks the buffer for the same text twice.
template<class Intent>
void mergeOverlapping(std::vector<Intent> &intents)
{
    std::sort(intents.begin(), intents.end(), [](const Intent &a, const Intent &b) { return a.start < b.start; });
    std::vector<Intent> merged;
    for (Intent &e : intents) {
        if (!merged.empty() && e.start < merged.back().start + merged.back().length) {
            const size_t end = std::max(merged.back().start + merged.back().length, e.start + e.length);
            merged.back().length = end - merged.back().start;
        } else {
            merged.push_back(std::move(e));
        }
    }
    intents = std::move(merged);
}
} // namespace

bool EditSession::backspace()
{
    const Rope &rope = m_buffer.rope();
    std::vector<Intent> intents;
    for (const Selection &s : m_selections.items()) {
        if (!s.empty())
            intents.push_back({s.start(), s.end() - s.start(), {}});
        else if (s.head > 0)
            intents.push_back({rope.prevCharBoundary(s.head), s.head - rope.prevCharBoundary(s.head), {}});
    }
    if (intents.empty())
        return false;
    mergeOverlapping(intents);
    std::vector<Selection> out;
    for (const Selection &s : m_selections.items()) {
        const size_t point = !s.empty() ? s.start() : (s.head > 0 ? rope.prevCharBoundary(s.head) : 0);
        const size_t p = mapOffset(intents, point, true);
        out.push_back({p, p, std::nullopt});
    }
    commit(intents, SelectionSet(std::move(out), m_selections.primaryIndex()));
    return true;
}

bool EditSession::deleteForward()
{
    const Rope &rope = m_buffer.rope();
    std::vector<Intent> intents;
    for (const Selection &s : m_selections.items()) {
        if (!s.empty())
            intents.push_back({s.start(), s.end() - s.start(), {}});
        else if (s.head < rope.size())
            intents.push_back({s.head, rope.nextCharBoundary(s.head) - s.head, {}});
    }
    if (intents.empty())
        return false;
    mergeOverlapping(intents);
    std::vector<Selection> out;
    for (const Selection &s : m_selections.items()) {
        const size_t p = mapOffset(intents, s.start(), true);
        out.push_back({p, p, std::nullopt});
    }
    commit(intents, SelectionSet(std::move(out), m_selections.primaryIndex()));
    return true;
}

bool EditSession::deleteWordBackward()
{
    std::vector<Intent> intents;
    for (const Selection &s : m_selections.items()) {
        const size_t from = s.empty() ? wordBoundary(s.head, false) : s.start();
        const size_t to = s.empty() ? s.head : s.end();
        if (to > from)
            intents.push_back({from, to - from, {}});
    }
    if (intents.empty())
        return false;
    mergeOverlapping(intents);
    std::vector<Selection> out;
    for (const Selection &s : m_selections.items()) {
        const size_t point = s.empty() ? wordBoundary(s.head, false) : s.start();
        const size_t p = mapOffset(intents, point, true);
        out.push_back({p, p, std::nullopt});
    }
    commit(intents, SelectionSet(std::move(out), m_selections.primaryIndex()));
    return true;
}

bool EditSession::deleteWordForward()
{
    std::vector<Intent> intents;
    for (const Selection &s : m_selections.items()) {
        const size_t from = s.empty() ? s.head : s.start();
        const size_t to = s.empty() ? wordBoundary(s.head, true) : s.end();
        if (to > from)
            intents.push_back({from, to - from, {}});
    }
    if (intents.empty())
        return false;
    mergeOverlapping(intents);
    std::vector<Selection> out;
    for (const Selection &s : m_selections.items()) {
        const size_t p = mapOffset(intents, s.start(), true);
        out.push_back({p, p, std::nullopt});
    }
    commit(intents, SelectionSet(std::move(out), m_selections.primaryIndex()));
    return true;
}

namespace {
// The lines a selection covers. A selection that ends at the very start of a
// line does not include that line, as in every editor.
std::pair<size_t, size_t> coveredLines(const Rope &rope, const Selection &s)
{
    const size_t first = rope.lineOfOffset(s.start());
    size_t last = rope.lineOfOffset(s.end());
    if (!s.empty() && last > first && s.end() == rope.lineStart(last))
        --last;
    return {first, last};
}
} // namespace

bool EditSession::indent()
{
    const Rope &rope = m_buffer.rope();
    const bool multiLine = std::any_of(m_selections.items().begin(), m_selections.items().end(), [&](const Selection &s) {
        const auto [first, last] = coveredLines(rope, s);
        return last > first;
    });
    std::vector<Intent> intents;
    if (!multiLine) {
        // Tab inside a line: replace the selection with spaces up to the next stop, or a tab.
        for (const Selection &s : m_selections.items()) {
            std::string unit = m_indentUnit;
            if (unit[0] != '\t') {
                const size_t width = unit.size();
                const size_t column = columnAt(s.start());
                unit.assign(width - column % width, ' ');
            }
            intents.push_back({s.start(), s.end() - s.start(), unit});
        }
        commit(intents, cursorsAfter(intents));
        return true;
    }

    std::vector<size_t> lines;
    for (const Selection &s : m_selections.items()) {
        const auto [first, last] = coveredLines(rope, s);
        for (size_t line = first; line <= last; ++line)
            lines.push_back(line);
    }
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    for (size_t line : lines) {
        if (rope.lineEnd(line) > rope.lineStart(line)) // blank lines stay blank
            intents.push_back({rope.lineStart(line), 0, m_indentUnit});
    }
    std::vector<Selection> out;
    for (const Selection &s : m_selections.items()) {
        const bool range = !s.empty();
        const size_t a = mapOffset(intents, s.anchor, range && s.anchor == s.start());
        const size_t h = mapOffset(intents, s.head, range && s.head == s.start());
        out.push_back({a, h, std::nullopt});
    }
    commit(intents, SelectionSet(std::move(out), m_selections.primaryIndex()));
    return true;
}

bool EditSession::outdent()
{
    const Rope &rope = m_buffer.rope();
    std::vector<size_t> lines;
    for (const Selection &s : m_selections.items()) {
        const auto [first, last] = coveredLines(rope, s);
        for (size_t line = first; line <= last; ++line)
            lines.push_back(line);
    }
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    const size_t width = m_indentUnit[0] == '\t' ? static_cast<size_t>(m_tabWidth) : m_indentUnit.size();
    std::vector<Intent> intents;
    for (size_t line : lines) {
        const std::string text = m_buffer.linePrefix(line, 64);
        size_t remove = 0;
        if (!text.empty() && text[0] == '\t') {
            remove = 1;
        } else {
            while (remove < text.size() && remove < width && text[remove] == ' ')
                ++remove;
        }
        if (remove)
            intents.push_back({rope.lineStart(line), remove, {}});
    }
    if (intents.empty())
        return false;
    std::vector<Selection> out;
    for (const Selection &s : m_selections.items()) {
        out.push_back({mapOffset(intents, s.anchor, true), mapOffset(intents, s.head, true), std::nullopt});
    }
    commit(intents, SelectionSet(std::move(out), m_selections.primaryIndex()));
    return true;
}

// ---- clipboard ----------------------------------------------------------------

EditSession::ClipboardText EditSession::copyText() const
{
    const Rope &rope = m_buffer.rope();
    ClipboardText out;
    if (!m_selections.hasRange()) {
        size_t previous = SIZE_MAX;
        for (const Selection &s : m_selections.items()) {
            const size_t line = rope.lineOfOffset(s.head);
            if (line == previous)
                continue;
            previous = line;
            out.text += m_buffer.lineText(line);
            out.text += '\n';
        }
        out.lines = true;
        return out;
    }
    bool first = true;
    for (const Selection &s : m_selections.items()) {
        if (s.empty())
            continue;
        if (!first)
            out.text += '\n';
        first = false;
        out.text += m_buffer.text(s.start(), s.end() - s.start());
    }
    return out;
}

EditSession::ClipboardText EditSession::cut()
{
    ClipboardText taken = copyText();
    const Rope &rope = m_buffer.rope();
    std::vector<Intent> intents;
    std::vector<size_t> points;
    if (taken.lines) {
        size_t previous = SIZE_MAX;
        for (const Selection &s : m_selections.items()) {
            const size_t line = rope.lineOfOffset(s.head);
            if (line == previous)
                continue;
            previous = line;
            const size_t start = rope.lineStart(line);
            if (line + 1 < rope.lineCount()) {
                intents.push_back({start, rope.lineStart(line + 1) - start, {}});
            } else if (line > 0) { // the last line: take the newline before it
                intents.push_back({rope.lineEnd(line - 1), rope.lineEnd(line) - rope.lineEnd(line - 1), {}});
            } else {
                intents.push_back({0, rope.lineEnd(0), {}});
            }
            points.push_back(intents.back().start);
        }
    } else {
        for (const Selection &s : m_selections.items()) {
            if (!s.empty())
                intents.push_back({s.start(), s.end() - s.start(), {}});
        }
    }
    if (intents.empty())
        return taken;
    mergeOverlapping(intents);
    std::vector<Selection> out;
    for (const Selection &s : m_selections.items()) {
        const size_t point = taken.lines ? rope.lineStart(rope.lineOfOffset(s.head)) : s.start();
        const size_t p = mapOffset(intents, point, true);
        out.push_back({p, p, std::nullopt});
    }
    commit(intents, SelectionSet(std::move(out), m_selections.primaryIndex()));
    return taken;
}

bool EditSession::paste(std::string_view text, bool lines)
{
    const Rope &rope = m_buffer.rope();
    if (text.empty())
        return false;
    std::vector<Intent> intents;
    if (lines && !m_selections.hasRange()) {
        size_t previous = SIZE_MAX;
        for (const Selection &s : m_selections.items()) {
            const size_t line = rope.lineOfOffset(s.head);
            if (line == previous)
                continue;
            previous = line;
            intents.push_back({rope.lineStart(line), 0, std::string(text)});
        }
        std::vector<Selection> out;
        for (const Selection &s : m_selections.items()) {
            const size_t p = mapOffset(intents, s.head, false);
            out.push_back({p, p, std::nullopt});
        }
        commit(intents, SelectionSet(std::move(out), m_selections.primaryIndex()));
        return true;
    }

    std::vector<std::string_view> pieces;
    for (size_t from = 0;;) {
        const size_t at = text.find('\n', from);
        if (at == std::string_view::npos) {
            pieces.push_back(text.substr(from));
            break;
        }
        pieces.push_back(text.substr(from, at - from));
        from = at + 1;
    }
    const bool distribute = m_selections.size() > 1 && pieces.size() == m_selections.size();
    size_t index = 0;
    for (const Selection &s : m_selections.items()) {
        intents.push_back({s.start(), s.end() - s.start(), std::string(distribute ? pieces[index] : text)});
        ++index;
    }
    commit(intents, cursorsAfter(intents));
    return true;
}

// ---- history ------------------------------------------------------------------

void EditSession::restore(SelectionSet selections)
{
    const Rope &rope = m_buffer.rope();
    selections.clamp(rope.size(), [&](size_t offset) {
        while (offset > 0 && !rope.isCharBoundary(offset))
            --offset;
        return offset;
    });
    m_selections = std::move(selections);
}

bool EditSession::undo()
{
    const uint64_t step = m_buffer.undoStepId();
    if (step == 0 || !m_buffer.undo())
        return false;
    restore(m_history[step].before);
    return true;
}

bool EditSession::redo()
{
    const uint64_t step = m_buffer.redoStepId();
    if (step == 0 || !m_buffer.redo())
        return false;
    restore(m_history[step].after);
    return true;
}

std::string EditSession::detectIndentUnit(const Rope &rope)
{
    const size_t lines = std::min<size_t>(rope.lineCount(), 2000);
    size_t smallest = 0;
    size_t tabs = 0, spaces = 0;
    for (size_t line = 0; line < lines; ++line) {
        const size_t start = rope.lineStart(line);
        const size_t end = rope.lineEnd(line);
        if (end == start)
            continue;
        const std::string head = rope.substr(start, std::min<size_t>(end - start, 17));
        if (head[0] == '\t') {
            ++tabs;
        } else if (head[0] == ' ') {
            size_t n = 0;
            while (n < head.size() && head[n] == ' ')
                ++n;
            // blank; or a single space (the stars of a block comment); or a line lined up under something
            if (n == head.size() || n < 2 || n > 8)
                continue;
            ++spaces;
            if (smallest == 0 || n < smallest)
                smallest = n;
        }
    }
    if (tabs > spaces)
        return "\t";
    if (spaces == 0)
        return {};
    return std::string(smallest, ' ');
}
