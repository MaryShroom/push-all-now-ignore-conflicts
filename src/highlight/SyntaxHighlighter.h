#pragma once

#include "FoldMap.h"
#include "HighlightMap.h"
#include "Languages.h"
#include "Rope.h"
#include "TextBuffer.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace highlight {

// Parses a document with tree-sitter on a thread of its own and works out the
// colors of a stretch of it, so typing never waits for a parser.
//
// The thread sleeps until there is something to do. The document it works on
// is a Rope snapshot, which is cheap to hand over. Edits are passed on as they
// happen, so the syntax tree is updated, not rebuilt.
//
// Everything except the worker is for one thread, the UI thread. `notify` is
// called from the worker when a result is ready; it must be cheap and
// thread-safe (post an event). The answer is then fetched with poll().
class SyntaxHighlighter
{
public:
    using Notify = std::function<void()>;

    SyntaxHighlighter(const Language &language, Notify notify);
    ~SyntaxHighlighter(); // stops the worker, even in the middle of a parse

    SyntaxHighlighter(const SyntaxHighlighter &) = delete;
    SyntaxHighlighter &operator=(const SyntaxHighlighter &) = delete;

    // False when the grammar or the query could not be loaded; then nothing is
    // ever colored and error() says why.
    bool ok() const { return m_error.empty(); }
    const std::string &error() const { return m_error; }

    // A new document. Drops the tree.
    void setDocument(const Rope &rope);
    // The document changed: `after` is the text after `change`. Call for every
    // change, in order.
    void edited(const Rope &after, const TextChange &change);
    // The part of the document that needs colors: [start, end).
    void setRange(size_t start, size_t end);

    // Takes the newest result, if there is one, into `map`, moved forward over
    // the edits made since it was computed. True if the map changed.
    bool poll(HighlightMap &map);

    // The ranges of lines that can be folded (blocks, multi-line comments and
    // macros, preprocessor conditionals), found in the syntax tree. They come
    // with each parse, along with the colors. takeFolds() hands over the newest
    // ones once, and only if they are for the text as it is now (`revision()`);
    // a newer parse is on its way otherwise. Sorted by header.
    bool takeFolds(std::vector<FoldRange> &out);

    // For tests: how many edits there have been, and what the worker has
    // parsed. Equal when it is caught up.
    uint64_t revision() const { return m_revision; }
    uint64_t parsedRevision() const;

private:
    struct Result {
        uint64_t generation = 0;
        uint64_t revision = 0;
        size_t rangeStart = 0;
        size_t rangeEnd = 0;
        std::vector<Span> spans;
        bool hasFolds = false; // set when the text was parsed again for this result
        std::vector<FoldRange> folds;
    };
    // A TSInputEdit, without tree-sitter's header: points are (row, byte column).
    struct Edit {
        uint32_t startByte, oldEndByte, newEndByte;
        uint32_t startRow, startColumn, oldEndRow, oldEndColumn, newEndRow, newEndColumn;
    };

    void run();

    Notify m_notify;
    std::string m_error;
    const Language *m_language = nullptr;

    // UI thread only.
    Rope m_previous; // the text before the next change
    uint64_t m_revision = 0;
    uint64_t m_generation = 0;
    struct Logged {
        uint64_t revision;
        TextChange change;
    };
    std::deque<Logged> m_log; // changes since the newest result that was taken
    std::vector<FoldRange> m_folds;
    uint64_t m_foldsRevision = 0;
    bool m_foldsFresh = false;

    // Shared with the worker.
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_dirty = false;
    bool m_stop = false;
    bool m_reset = false;
    Rope m_rope;
    uint64_t m_sharedRevision = 0;
    uint64_t m_sharedGeneration = 0;
    size_t m_rangeStart = 0;
    size_t m_rangeEnd = 0;
    std::vector<Edit> m_edits; // not yet applied to the worker's tree
    bool m_hasResult = false;
    Result m_result;
    uint64_t m_parsed = 0;
    std::atomic<bool> m_cancel{false};

    std::thread m_thread; // last, so everything above exists before it starts
};

} // namespace highlight
