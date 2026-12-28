#include "SyntaxHighlighter.h"

#include <tree_sitter/api.h>

#include <algorithm>
#include <cstring>
#include <regex>

namespace highlight {
namespace {

// ---- queries ---------------------------------------------------------------------

// The predicates tree-sitter leaves to us: #match?, #eq?, #any-of? and their
// negations. Others (#set! and the like) are ignored.
struct Predicate {
    enum Kind { Match, NotMatch, Eq, NotEq, AnyOf, NotAnyOf } kind = Match;
    uint32_t capture = 0;
    bool otherIsCapture = false;
    uint32_t otherCapture = 0;
    std::string text; // for eq
    std::vector<std::string> list; // for any-of
    std::regex pattern; // for match
};

struct Query {
    TSQuery *query = nullptr;
    std::vector<Token> tokens;                       // per capture id
    std::vector<std::vector<Predicate>> predicates;  // per pattern

    ~Query()
    {
        if (query)
            ts_query_delete(query);
    }
};

std::string stringValue(const TSQuery *query, uint32_t id)
{
    uint32_t length = 0;
    const char *text = ts_query_string_value_for_id(query, id, &length);
    return std::string(text, length);
}

bool loadQuery(const TSLanguage *grammar, const std::string &source, Query &out, std::string &error)
{
    uint32_t errorOffset = 0;
    TSQueryError errorType = TSQueryErrorNone;
    out.query = ts_query_new(grammar, source.data(), uint32_t(source.size()), &errorOffset, &errorType);
    if (!out.query) {
        const size_t line = size_t(std::count(source.begin(), source.begin() + std::min<size_t>(errorOffset, source.size()), '\n')) + 1;
        error = "query error " + std::to_string(int(errorType)) + " at line " + std::to_string(line) + ", offset " +
                std::to_string(errorOffset);
        return false;
    }
    const uint32_t captures = ts_query_capture_count(out.query);
    for (uint32_t i = 0; i < captures; ++i) {
        uint32_t length = 0;
        const char *name = ts_query_capture_name_for_id(out.query, i, &length);
        out.tokens.push_back(tokenForCapture(std::string_view(name, length)));
    }
    const uint32_t patterns = ts_query_pattern_count(out.query);
    out.predicates.resize(patterns);
    for (uint32_t pattern = 0; pattern < patterns; ++pattern) {
        uint32_t count = 0;
        const TSQueryPredicateStep *steps = ts_query_predicates_for_pattern(out.query, pattern, &count);
        for (uint32_t i = 0; i < count;) {
            uint32_t end = i;
            while (end < count && steps[end].type != TSQueryPredicateStepTypeDone)
                ++end;
            if (end > i && steps[i].type == TSQueryPredicateStepTypeString) {
                const std::string name = stringValue(out.query, steps[i].value_id);
                Predicate predicate;
                bool known = true;
                if (name == "match?") predicate.kind = Predicate::Match;
                else if (name == "not-match?") predicate.kind = Predicate::NotMatch;
                else if (name == "eq?") predicate.kind = Predicate::Eq;
                else if (name == "not-eq?") predicate.kind = Predicate::NotEq;
                else if (name == "any-of?") predicate.kind = Predicate::AnyOf;
                else if (name == "not-any-of?") predicate.kind = Predicate::NotAnyOf;
                else known = false;
                if (known && end > i + 1 && steps[i + 1].type == TSQueryPredicateStepTypeCapture) {
                    predicate.capture = steps[i + 1].value_id;
                    if (predicate.kind == Predicate::Match || predicate.kind == Predicate::NotMatch) {
                        if (end > i + 2) {
                            try {
                                predicate.pattern = std::regex(stringValue(out.query, steps[i + 2].value_id));
                            } catch (const std::regex_error &) {
                                known = false;
                            }
                        } else {
                            known = false;
                        }
                    } else if (predicate.kind == Predicate::Eq || predicate.kind == Predicate::NotEq) {
                        if (end > i + 2 && steps[i + 2].type == TSQueryPredicateStepTypeCapture) {
                            predicate.otherIsCapture = true;
                            predicate.otherCapture = steps[i + 2].value_id;
                        } else if (end > i + 2) {
                            predicate.text = stringValue(out.query, steps[i + 2].value_id);
                        } else {
                            known = false;
                        }
                    } else {
                        for (uint32_t k = i + 2; k < end; ++k)
                            predicate.list.push_back(stringValue(out.query, steps[k].value_id));
                    }
                } else {
                    known = false;
                }
                if (known)
                    out.predicates[pattern].push_back(std::move(predicate));
            }
            i = end + 1;
        }
    }
    return true;
}

// ---- reading the document for tree-sitter ----------------------------------------

struct ReadContext {
    const Rope *rope;
};

const char *readRope(void *payload, uint32_t byteIndex, TSPoint, uint32_t *bytesRead)
{
    const Rope &rope = *static_cast<ReadContext *>(payload)->rope;
    if (byteIndex >= rope.size()) {
        *bytesRead = 0;
        return "";
    }
    std::string_view piece;
    rope.forEachChunk(byteIndex, std::min<size_t>(rope.size() - byteIndex, 4096), [&](std::string_view chunk) {
        if (piece.empty())
            piece = chunk;
    });
    *bytesRead = uint32_t(piece.size());
    return piece.data();
}

struct ParseProgress {
    const std::atomic<bool> *cancel;
};

bool parseCancelled(TSParseState *state)
{
    return static_cast<ParseProgress *>(state->payload)->cancel->load(std::memory_order_relaxed);
}

// ---- running a query ---------------------------------------------------------------

struct Capture {
    size_t start;
    size_t end;
    uint32_t pattern;
    Token token;
};

std::string nodeText(const Rope &rope, TSNode node)
{
    const size_t start = ts_node_start_byte(node);
    const size_t end = ts_node_end_byte(node);
    constexpr size_t kLongest = 256; // predicates are about names and keywords
    return end - start > kLongest ? std::string() : rope.substr(start, end - start);
}

bool predicatesHold(const Query &query, const Rope &rope, const TSQueryMatch &match)
{
    for (const Predicate &predicate : query.predicates[match.pattern_index]) {
        auto find = [&](uint32_t id, TSNode &node) {
            for (uint16_t i = 0; i < match.capture_count; ++i) {
                if (match.captures[i].index == id) {
                    node = match.captures[i].node;
                    return true;
                }
            }
            return false;
        };
        TSNode node;
        if (!find(predicate.capture, node))
            continue; // nothing to check
        const std::string text = nodeText(rope, node);
        bool holds = true;
        switch (predicate.kind) {
        case Predicate::Match:
        case Predicate::NotMatch: {
            const bool found = std::regex_search(text, predicate.pattern);
            holds = predicate.kind == Predicate::Match ? found : !found;
            break;
        }
        case Predicate::Eq:
        case Predicate::NotEq: {
            std::string other = predicate.text;
            TSNode otherNode;
            if (predicate.otherIsCapture) {
                if (!find(predicate.otherCapture, otherNode))
                    continue;
                other = nodeText(rope, otherNode);
            }
            holds = predicate.kind == Predicate::Eq ? text == other : text != other;
            break;
        }
        case Predicate::AnyOf:
        case Predicate::NotAnyOf: {
            const bool found = std::find(predicate.list.begin(), predicate.list.end(), text) != predicate.list.end();
            holds = predicate.kind == Predicate::AnyOf ? found : !found;
            break;
        }
        }
        if (!holds)
            return false;
    }
    return true;
}

// Several captures can cover the same text. For every stretch the one from the
// later pattern wins, and between two of the same pattern the one that starts
// later (the more deeply nested). The result is sorted, does not overlap, and
// leaves out stretches that no capture colors.
std::vector<Span> flatten(std::vector<Capture> &captures, size_t from, size_t to)
{
    std::vector<Span> out;
    std::sort(captures.begin(), captures.end(), [](const Capture &a, const Capture &b) {
        return a.start != b.start ? a.start < b.start : a.end > b.end;
    });
    std::vector<size_t> bounds;
    bounds.reserve(captures.size() * 2 + 2);
    bounds.push_back(from);
    bounds.push_back(to);
    for (const Capture &c : captures) {
        if (c.end <= from || c.start >= to)
            continue;
        bounds.push_back(std::clamp(c.start, from, to));
        bounds.push_back(std::clamp(c.end, from, to));
    }
    std::sort(bounds.begin(), bounds.end());
    bounds.erase(std::unique(bounds.begin(), bounds.end()), bounds.end());

    std::vector<const Capture *> active;
    size_t next = 0;
    for (size_t i = 0; i + 1 < bounds.size(); ++i) {
        const size_t segmentStart = bounds[i];
        const size_t segmentEnd = bounds[i + 1];
        while (next < captures.size() && captures[next].start <= segmentStart)
            active.push_back(&captures[next++]);
        std::erase_if(active, [&](const Capture *c) { return c->end <= segmentStart; });
        const Capture *best = nullptr;
        for (const Capture *c : active) {
            if (!best || c->pattern > best->pattern || (c->pattern == best->pattern && c->start > best->start))
                best = c;
        }
        if (!best || best->token == Token::None)
            continue;
        if (!out.empty() && out.back().end == segmentStart && out.back().token == best->token)
            out.back().end = segmentEnd;
        else
            out.push_back(Span{segmentStart, segmentEnd, best->token});
    }
    return out;
}

void collectCaptures(const Query &query, TSNode root, const Rope &rope, size_t from, size_t to, uint32_t patternBase,
                     std::vector<Capture> &captures)
{
    TSQueryCursor *cursor = ts_query_cursor_new();
    ts_query_cursor_set_byte_range(cursor, uint32_t(from), uint32_t(to));
    ts_query_cursor_exec(cursor, query.query, root);
    TSQueryMatch match;
    while (ts_query_cursor_next_match(cursor, &match)) {
        if (!predicatesHold(query, rope, match))
            continue;
        for (uint16_t i = 0; i < match.capture_count; ++i) {
            const TSQueryCapture &capture = match.captures[i];
            captures.push_back(Capture{ts_node_start_byte(capture.node), ts_node_end_byte(capture.node),
                                       patternBase + match.pattern_index, query.tokens[capture.index]});
        }
    }
    ts_query_cursor_delete(cursor);
}

// A second language inside the first (Markdown's paragraphs). Its parser reads
// only the text of one `inline` node at a time.
struct Injection {
    TSParser *parser = nullptr;
    const Query *query = nullptr;
};

// Longer than this and the inline text is left plain: parsing it on every
// repaint of a huge one-line paragraph is not worth the colors.
constexpr size_t kLongestInjected = 128 * 1024;

void collectInjected(const Injection &injection, TSTree *tree, const Rope &rope, size_t from, size_t to,
                     uint32_t patternBase, std::vector<Capture> &captures)
{
    TSTreeCursor cursor = ts_tree_cursor_new(ts_tree_root_node(tree));
    for (;;) {
        const TSNode node = ts_tree_cursor_current_node(&cursor);
        const size_t start = ts_node_start_byte(node);
        const size_t end = ts_node_end_byte(node);
        const bool outside = end <= from || start >= to;
        bool skipChildren = outside;
        if (!outside && std::strcmp(ts_node_type(node), "inline") == 0) {
            skipChildren = true;
            if (end - start <= kLongestInjected) {
                const TSRange range{ts_node_start_point(node), ts_node_end_point(node), uint32_t(start), uint32_t(end)};
                ts_parser_set_included_ranges(injection.parser, &range, 1);
                ReadContext context{&rope};
                TSInput input{&context, readRope, TSInputEncodingUTF8, nullptr};
                if (TSTree *inner = ts_parser_parse(injection.parser, nullptr, input)) {
                    collectCaptures(*injection.query, ts_tree_root_node(inner), rope, std::max(from, start),
                                    std::min(to, end), patternBase, captures);
                    ts_tree_delete(inner);
                }
            }
        }
        if (!skipChildren && ts_tree_cursor_goto_first_child(&cursor))
            continue;
        while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
            if (!ts_tree_cursor_goto_parent(&cursor)) {
                ts_tree_cursor_delete(&cursor);
                return;
            }
        }
    }
}

std::vector<Span> highlightRange(const Query &query, const Injection *injection, TSTree *tree, const Rope &rope,
                                 size_t from, size_t to)
{
    if (!tree || to <= from)
        return {};
    std::vector<Capture> captures;
    collectCaptures(query, ts_tree_root_node(tree), rope, from, to, 0, captures);
    // The injected language's patterns count as later ones, so they win.
    if (injection)
        collectInjected(*injection, tree, rope, from, to, ts_query_pattern_count(query.query), captures);
    return flatten(captures, from, to);
}

bool foldsNodeType(const char *type)
{
    static const char *const kTypes[] = {
        "compound_statement", "field_declaration_list", "declaration_list", "enumerator_list", "initializer_list",
        "case_statement", "comment", "preproc_if", "preproc_ifdef", "preproc_def", "preproc_function_def",
    };
    for (const char *name : kTypes) {
        if (std::strcmp(type, name) == 0)
            return true;
    }
    return false;
}

// Every block that spans lines, as a range to fold. A `{` that is alone on its
// line belongs to the line before it ("Allman" style). A range whose last line
// starts another one (`} else {`) leaves that line out.
std::vector<FoldRange> foldsOf(TSTree *tree, const Rope &rope)
{
    std::vector<FoldRange> out;
    if (!tree)
        return out;
    TSTreeCursor cursor = ts_tree_cursor_new(ts_tree_root_node(tree));
    bool done = false;
    while (!done) {
        const TSNode node = ts_tree_cursor_current_node(&cursor);
        const uint32_t startRow = ts_node_start_point(node).row;
        const TSPoint end = ts_node_end_point(node);
        const bool spans = end.row > startRow;
        if (spans) {
            const char *type = ts_node_type(node);
            if (foldsNodeType(type)) {
                size_t header = startRow;
                size_t last = end.column == 0 ? end.row - 1 : end.row;
                const bool block = std::strcmp(type, "compound_statement") == 0 ||
                                   std::strcmp(type, "field_declaration_list") == 0 ||
                                   std::strcmp(type, "declaration_list") == 0 ||
                                   std::strcmp(type, "enumerator_list") == 0 || std::strcmp(type, "initializer_list") == 0;
                bool usable = true;
                if (block && startRow > 0) {
                    const size_t lineStart = rope.lineStart(startRow);
                    const std::string before = rope.substr(lineStart, ts_node_start_byte(node) - lineStart);
                    if (before.find_first_not_of(" \t") == std::string::npos) {
                        header = startRow - 1; // the brace is alone on its line
                        const size_t prevStart = rope.lineStart(header);
                        const std::string prev = rope.substr(prevStart, rope.lineEnd(header) - prevStart);
                        usable = prev.find_first_not_of(" \t\r") != std::string::npos;
                    }
                }
                if (usable && last > header)
                    out.push_back({header, last});
            }
        }
        // A node on one line has nothing to fold inside it.
        if (spans && ts_tree_cursor_goto_first_child(&cursor))
            continue;
        while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
            if (!ts_tree_cursor_goto_parent(&cursor)) {
                done = true;
                break;
            }
        }
    }
    ts_tree_cursor_delete(&cursor);

    std::sort(out.begin(), out.end(), [](const FoldRange &a, const FoldRange &b) {
        return a.header != b.header ? a.header < b.header : a.last > b.last;
    });
    out.erase(std::unique(out.begin(), out.end(), [](const FoldRange &a, const FoldRange &b) { return a.header == b.header; }),
              out.end());
    std::vector<size_t> headers;
    headers.reserve(out.size());
    for (const FoldRange &r : out)
        headers.push_back(r.header);
    for (FoldRange &r : out) {
        if (r.last > r.header + 1 && std::binary_search(headers.begin(), headers.end(), r.last))
            --r.last;
    }
    return out;
}

void pointOf(const Rope &rope, size_t offset, uint32_t &row, uint32_t &column)
{
    const size_t line = rope.lineOfOffset(offset);
    row = uint32_t(line);
    column = uint32_t(offset - rope.lineStart(line));
}

} // namespace

// ---- SyntaxHighlighter ------------------------------------------------------------

SyntaxHighlighter::SyntaxHighlighter(const Language &language, Notify notify)
    : m_notify(std::move(notify)), m_language(&language)
{
    // Check the grammar and the query here, so the caller learns about a problem now.
    {
        TSParser *parser = ts_parser_new();
        if (!ts_parser_set_language(parser, language.grammar()))
            m_error = "the grammar for " + language.name + " does not fit this version of tree-sitter";
        ts_parser_delete(parser);
        if (m_error.empty()) {
            Query query;
            loadQuery(language.grammar(), language.query, query, m_error);
            if (m_error.empty() && language.inlineGrammar) {
                TSParser *inner = ts_parser_new();
                if (!ts_parser_set_language(inner, language.inlineGrammar()))
                    m_error = "the inline grammar does not fit this version of tree-sitter";
                ts_parser_delete(inner);
                Query inlineQuery;
                if (m_error.empty())
                    loadQuery(language.inlineGrammar(), language.inlineQuery, inlineQuery, m_error);
            }
            if (!m_error.empty())
                m_error = language.name + ": " + m_error;
        }
    }
    if (ok())
        m_thread = std::thread([this] { run(); });
}

SyntaxHighlighter::~SyntaxHighlighter()
{
    if (!m_thread.joinable())
        return;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_cancel = true;
    m_wake.notify_one();
    m_thread.join();
}

void SyntaxHighlighter::setDocument(const Rope &rope)
{
    ++m_revision;
    ++m_generation;
    m_log.clear();
    m_previous = rope;
    std::lock_guard<std::mutex> lock(m_mutex);
    m_rope = rope;
    m_sharedRevision = m_revision;
    m_sharedGeneration = m_generation;
    m_reset = true;
    m_edits.clear();
    m_hasResult = false;
    m_dirty = true;
    m_wake.notify_one();
}

void SyntaxHighlighter::edited(const Rope &after, const TextChange &change)
{
    Edit edit{};
    edit.startByte = uint32_t(change.offset);
    edit.oldEndByte = uint32_t(change.offset + change.oldLength);
    edit.newEndByte = uint32_t(change.offset + change.newLength);
    pointOf(m_previous, change.offset, edit.startRow, edit.startColumn);
    pointOf(m_previous, std::min(change.offset + change.oldLength, m_previous.size()), edit.oldEndRow,
            edit.oldEndColumn);
    pointOf(after, std::min(change.offset + change.newLength, after.size()), edit.newEndRow, edit.newEndColumn);
    m_previous = after;

    ++m_revision;
    m_log.push_back(Logged{m_revision, change});
    std::lock_guard<std::mutex> lock(m_mutex);
    m_rope = after;
    m_sharedRevision = m_revision;
    m_edits.push_back(edit);
    m_rangeStart = mapStart(m_rangeStart, change.offset, change.oldLength, change.newLength);
    m_rangeEnd = std::max(m_rangeStart, mapEnd(m_rangeEnd, change.offset, change.oldLength, change.newLength));
    m_dirty = true;
    m_wake.notify_one();
}

void SyntaxHighlighter::setRange(size_t start, size_t end)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (start == m_rangeStart && end == m_rangeEnd)
        return;
    m_rangeStart = start;
    m_rangeEnd = end;
    m_dirty = true;
    m_wake.notify_one();
}

uint64_t SyntaxHighlighter::parsedRevision() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_parsed;
}

bool SyntaxHighlighter::poll(HighlightMap &map)
{
    Result result;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_hasResult)
            return false;
        result = std::move(m_result);
        m_hasResult = false;
    }
    if (result.generation != m_generation)
        return false; // for a document that is gone
    if (result.hasFolds) {
        m_folds = std::move(result.folds);
        m_foldsRevision = result.revision;
        m_foldsFresh = true;
    }
    map.set(result.rangeStart, result.rangeEnd, std::move(result.spans));
    while (!m_log.empty() && m_log.front().revision <= result.revision)
        m_log.pop_front();
    for (const Logged &logged : m_log)
        map.applyChange(logged.change.offset, logged.change.oldLength, logged.change.newLength);
    return true;
}

bool SyntaxHighlighter::takeFolds(std::vector<FoldRange> &out)
{
    if (!m_foldsFresh || m_foldsRevision != m_revision)
        return false;
    m_foldsFresh = false;
    out = m_folds;
    return true;
}

// The worker. It owns the parser, the tree and the query; the UI thread never
// touches them.
void SyntaxHighlighter::run()
{
    TSParser *parser = ts_parser_new();
    ts_parser_set_language(parser, m_language->grammar());
    Query query;
    std::string ignored;
    loadQuery(m_language->grammar(), m_language->query, query, ignored);
    Query injectedQuery;
    Injection injection;
    if (m_language->inlineGrammar) {
        injection.parser = ts_parser_new();
        ts_parser_set_language(injection.parser, m_language->inlineGrammar());
        loadQuery(m_language->inlineGrammar(), m_language->inlineQuery, injectedQuery, ignored);
        injection.query = &injectedQuery;
    }
    TSTree *tree = nullptr;
    ParseProgress progress{&m_cancel};

    for (;;) {
        Rope rope;
        std::vector<Edit> edits;
        bool reset = false;
        uint64_t revision = 0;
        uint64_t generation = 0;
        size_t rangeStart = 0;
        size_t rangeEnd = 0;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_wake.wait(lock, [this] { return m_dirty || m_stop; });
            if (m_stop)
                break;
            m_dirty = false;
            rope = m_rope;
            edits.swap(m_edits);
            reset = m_reset;
            m_reset = false;
            revision = m_sharedRevision;
            generation = m_sharedGeneration;
            rangeStart = m_rangeStart;
            rangeEnd = std::min(m_rangeEnd, rope.size());
        }

        if (reset && tree) {
            ts_tree_delete(tree);
            tree = nullptr;
        }
        bool needParse = reset || !tree;
        if (tree) {
            for (const Edit &e : edits) {
                TSInputEdit input{e.startByte, e.oldEndByte, e.newEndByte, {e.startRow, e.startColumn},
                                  {e.oldEndRow, e.oldEndColumn}, {e.newEndRow, e.newEndColumn}};
                ts_tree_edit(tree, &input);
            }
            needParse |= !edits.empty();
        }
        if (needParse) {
            ReadContext context{&rope};
            TSInput input{&context, readRope, TSInputEncodingUTF8, nullptr};
            TSParseOptions options{&progress, parseCancelled};
            TSTree *parsed = ts_parser_parse_with_options(parser, tree, input, options);
            if (!parsed) {
                // Cancelled: we are stopping. The tree we had is left as it was.
                ts_parser_reset(parser);
                break;
            }
            if (tree)
                ts_tree_delete(tree);
            tree = parsed;
        }

        Result result;
        result.generation = generation;
        result.revision = revision;
        result.rangeStart = rangeStart;
        result.rangeEnd = rangeEnd;
        result.spans = highlightRange(query, injection.parser ? &injection : nullptr, tree, rope, rangeStart, rangeEnd);
        if (needParse) {
            result.hasFolds = true;
            result.folds = foldsOf(tree, rope);
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_result = std::move(result);
            m_hasResult = true;
            m_parsed = revision;
        }
        if (m_notify)
            m_notify();
    }

    if (tree)
        ts_tree_delete(tree);
    ts_parser_delete(parser);
    if (injection.parser)
        ts_parser_delete(injection.parser);
}

} // namespace highlight
