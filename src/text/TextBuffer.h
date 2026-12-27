#pragma once

#include "Rope.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What an edit did, in the buffer's own terms: `oldLength` bytes at `offset`
// were replaced by `newLength` bytes. Offsets are valid for the text as it was
// just before this change.
struct TextChange {
    size_t offset = 0;
    size_t oldLength = 0;
    size_t newLength = 0;
};

// A document: a Rope plus everything an editor needs around it: undo and redo,
// a "modified" flag that knows when you have undone back to the saved text, and
// change notifications for views.
//
// - Not thread-safe. To read from another thread, give it snapshot().
// - Edits are checked the way Rope checks them and throw before anything
//   changes, so a rejected edit leaves the buffer and its history untouched.
// - Observers run synchronously, right after each change. They must not edit
//   the buffer or add or remove observers; doing so throws std::logic_error.
//   Undoing or redoing a step that holds several edits notifies once per edit,
//   in the order they happen, and the buffer is in the state after that edit
//   each time.
//
// Undo steps:
// - Typing coalesces. Single characters inserted one after another, or deleted
//   by backspace or forward delete one after another, join one step. A newline,
//   a longer insertion (a paste, say) or a change of direction starts a new one.
// - breakUndoCoalescing() ends the current step. Views call it when the cursor
//   moves, so typing in two places is two steps.
// - beginGroup() and endGroup() make everything between them one step, even
//   when it spans many edits: multi-cursor typing, replace all, a formatter.
class TextBuffer
{
public:
    using Observer = std::function<void(const TextChange &)>;

    TextBuffer() = default;
    explicit TextBuffer(std::string_view text) : m_rope(text) {}

    // Reading
    const Rope &rope() const { return m_rope; }
    Rope snapshot() const { return m_rope; } // cheap; safe to read on another thread
    size_t size() const { return m_rope.size(); }
    size_t lineCount() const { return m_rope.lineCount(); }
    std::string text() const { return m_rope.toString(); }
    std::string text(size_t offset, size_t length) const { return m_rope.substr(offset, length); }
    // Text of a line without its '\n'.
    std::string lineText(size_t line) const;
    // The first `maxBytes` of the line (it may end inside a character), for
    // reading the indentation of a line that may be very long.
    std::string linePrefix(size_t line, size_t maxBytes) const;

    // Increases on every change, including undo and redo. Handy as a cache key.
    uint64_t revision() const { return m_revision; }

    // Editing. Offsets are bytes on character boundaries, see Rope.
    void insert(size_t offset, std::string_view text) { replace(offset, 0, text); }
    void erase(size_t offset, size_t length) { replace(offset, length, {}); }
    void replace(size_t offset, size_t length, std::string_view text);

    // Replaces the whole text, forgets the history and counts the new text as
    // saved. This is what loading or reloading a file does.
    void reset(std::string_view text);

    // History
    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty(); }
    bool undo(); // false when there is nothing to undo
    bool redo();
    void breakUndoCoalescing();
    void beginGroup();
    void endGroup();
    void clearHistory();
    // Names of the steps that undo() and redo() would act on next (0: none).
    // A step keeps its name while typing joins it and while it moves between
    // the undo and redo sides, and a name is never used twice. Views use them
    // to remember where the cursor was.
    uint64_t undoStepId() const { return stateId(); }
    uint64_t redoStepId() const { return m_redo.empty() ? 0 : m_redo.back().id; }

    // Modified flag: true unless the text is the text that was last saved.
    // Undoing back to the saved text makes it false again.
    bool isModified() const;
    void markSaved();

    // Observers. The returned id removes it again.
    int addObserver(Observer observer);
    void removeObserver(int id);

private:
    struct Change {
        size_t offset = 0;
        std::string removed;
        std::string inserted;
    };
    struct Step {
        uint64_t id = 0;
        std::vector<Change> changes;
        bool open = false;  // typing may still join this step
        bool group = false; // made by beginGroup()
    };

    void apply(size_t offset, size_t removeLength, std::string_view text);
    void record(Change change);
    bool tryMerge(Change &last, const Change &next) const;
    void dropRedo();
    uint64_t stateId() const { return m_undo.empty() ? 0 : m_undo.back().id; }
    void notify(const TextChange &change);
    void checkNotNotifying() const;

    Rope m_rope;
    uint64_t m_revision = 0;
    uint64_t m_nextStepId = 1;

    std::vector<Step> m_undo;
    std::vector<Step> m_redo;
    int m_groupDepth = 0;
    bool m_groupHasStep = false;
    // The state that counts as saved: the id of the newest step at that time,
    // or 0 for no steps. Empty when that state can no longer be reached.
    std::optional<uint64_t> m_saved = 0;

    std::vector<std::pair<int, Observer>> m_observers;
    int m_nextObserverId = 1;
    bool m_notifying = false;
};
