#include "TextBuffer.h"

#include <algorithm>
#include <stdexcept>

namespace {
constexpr size_t kMaxCoalescedPiece = 4; // one character, in UTF-8
}

std::string TextBuffer::lineText(size_t line) const
{
    const size_t start = m_rope.lineStart(line);
    return m_rope.substr(start, m_rope.lineEnd(line) - start);
}

std::string TextBuffer::linePrefix(size_t line, size_t maxBytes) const
{
    const size_t start = m_rope.lineStart(line);
    return m_rope.substr(start, std::min(maxBytes, m_rope.lineEnd(line) - start));
}

void TextBuffer::checkNotNotifying() const
{
    if (m_notifying)
        throw std::logic_error("TextBuffer cannot be changed from an observer");
}

void TextBuffer::notify(const TextChange &change)
{
    struct Guard {
        bool &flag;
        explicit Guard(bool &f) : flag(f) { flag = true; }
        ~Guard() { flag = false; }
    } guard(m_notifying);
    for (const auto &entry : m_observers)
        entry.second(change);
}

int TextBuffer::addObserver(Observer observer)
{
    checkNotNotifying();
    const int id = m_nextObserverId++;
    m_observers.emplace_back(id, std::move(observer));
    return id;
}

void TextBuffer::removeObserver(int id)
{
    checkNotNotifying();
    std::erase_if(m_observers, [id](const auto &entry) { return entry.first == id; });
}

// Changes the text without touching the history.
void TextBuffer::apply(size_t offset, size_t removeLength, std::string_view text)
{
    m_rope = m_rope.replaced(offset, removeLength, text);
    ++m_revision;
    notify(TextChange{offset, removeLength, text.size()});
}

void TextBuffer::replace(size_t offset, size_t length, std::string_view text)
{
    checkNotNotifying();
    // Rope checks the range and the boundaries, and throws before anything is touched.
    Rope updated = m_rope.replaced(offset, length, text);
    if (length == 0 && text.empty())
        return;

    Change change;
    change.offset = offset;
    change.removed = m_rope.substr(offset, length);
    change.inserted = std::string(text);

    m_rope = std::move(updated);
    ++m_revision;
    record(std::move(change));
    notify(TextChange{offset, length, text.size()});
}

void TextBuffer::reset(std::string_view text)
{
    checkNotNotifying();
    if (m_groupDepth > 0)
        throw std::logic_error("TextBuffer::reset inside a group");
    const size_t oldSize = m_rope.size();
    m_rope = Rope(text);
    ++m_revision;
    m_undo.clear();
    m_redo.clear();
    m_saved = 0;
    notify(TextChange{0, oldSize, text.size()});
}

bool TextBuffer::tryMerge(Change &last, const Change &next) const
{
    const bool lastInsert = last.removed.empty() && !last.inserted.empty();
    const bool lastDelete = last.inserted.empty() && !last.removed.empty();
    const bool nextInsert = next.removed.empty() && !next.inserted.empty();
    const bool nextDelete = next.inserted.empty() && !next.removed.empty();

    if (lastInsert && nextInsert && next.inserted.size() <= kMaxCoalescedPiece
        && next.offset == last.offset + last.inserted.size()
        && next.inserted.find('\n') == std::string::npos && last.inserted.back() != '\n') {
        last.inserted += next.inserted;
        return true;
    }
    if (lastDelete && nextDelete && next.removed.size() <= kMaxCoalescedPiece) {
        if (next.offset == last.offset) { // forward delete
            last.removed += next.removed;
            return true;
        }
        if (next.offset + next.removed.size() == last.offset) { // backspace
            last.offset = next.offset;
            last.removed = next.removed + last.removed;
            return true;
        }
    }
    return false;
}

void TextBuffer::dropRedo()
{
    // If the saved text was on the redo side it is now unreachable, which needs
    // no bookkeeping: step ids are never reused, so no state will ever match it.
    m_redo.clear();
}

void TextBuffer::record(Change change)
{
    dropRedo();

    if (m_groupDepth > 0) {
        if (!m_groupHasStep) {
            Step step;
            step.id = m_nextStepId++;
            step.group = true;
            m_undo.push_back(std::move(step));
            m_groupHasStep = true;
        }
        m_undo.back().changes.push_back(std::move(change));
        return;
    }

    if (!m_undo.empty()) {
        Step &top = m_undo.back();
        if (top.open && !top.group && tryMerge(top.changes.back(), change))
            return;
    }
    Step step;
    step.id = m_nextStepId++;
    step.open = true;
    step.changes.push_back(std::move(change));
    m_undo.push_back(std::move(step));
}

bool TextBuffer::undo()
{
    checkNotNotifying();
    if (m_groupDepth > 0)
        throw std::logic_error("TextBuffer::undo inside a group");
    if (m_undo.empty())
        return false;

    Step step = std::move(m_undo.back());
    m_undo.pop_back();
    for (auto it = step.changes.rbegin(); it != step.changes.rend(); ++it)
        apply(it->offset, it->inserted.size(), it->removed);
    step.open = false;
    m_redo.push_back(std::move(step));
    if (!m_undo.empty())
        m_undo.back().open = false;
    return true;
}

bool TextBuffer::redo()
{
    checkNotNotifying();
    if (m_groupDepth > 0)
        throw std::logic_error("TextBuffer::redo inside a group");
    if (m_redo.empty())
        return false;

    Step step = std::move(m_redo.back());
    m_redo.pop_back();
    for (const Change &change : step.changes)
        apply(change.offset, change.removed.size(), change.inserted);
    step.open = false;
    m_undo.push_back(std::move(step));
    return true;
}

void TextBuffer::breakUndoCoalescing()
{
    if (!m_undo.empty())
        m_undo.back().open = false;
}

void TextBuffer::beginGroup()
{
    checkNotNotifying();
    if (m_groupDepth++ == 0) {
        breakUndoCoalescing();
        m_groupHasStep = false;
    }
}

void TextBuffer::endGroup()
{
    checkNotNotifying();
    if (m_groupDepth == 0)
        throw std::logic_error("TextBuffer::endGroup without beginGroup");
    if (--m_groupDepth == 0)
        m_groupHasStep = false; // the step stays closed, so typing will not join it
}

void TextBuffer::clearHistory()
{
    checkNotNotifying();
    if (m_groupDepth > 0)
        throw std::logic_error("TextBuffer::clearHistory inside a group");
    const bool modified = isModified();
    m_undo.clear();
    m_redo.clear();
    if (modified)
        m_saved.reset();
    else
        m_saved = 0;
}

bool TextBuffer::isModified() const
{
    return !m_saved || *m_saved != stateId();
}

void TextBuffer::markSaved()
{
    breakUndoCoalescing(); // later typing must not change the step that was saved
    m_saved = stateId();
}
