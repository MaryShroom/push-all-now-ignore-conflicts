#include "EditView.h"

#include <QTimer>

#include "CellLayout.h"
#include "RopeCells.h"
#include "Languages.h"
#ifdef PANIC_HAVE_TREE_SITTER
#include "SyntaxHighlighter.h"
#endif

#include <QApplication>
#include <QClipboard>
#include <QFocusEvent>
#include <QGuiApplication>
#include <QInputMethod>
#include <QContextMenuEvent>
#include <QIcon>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTextCharFormat>
#include <cstring>
#include <QFileInfo>
#include <QSet>

namespace {
// Which characters at the end of a line make Enter indent a level deeper, for a file
// of this kind. Only code: in prose a "(" at the end of a line means nothing.
std::string indentOpenersFor(const QString &fileName)
{
    static const QSet<QString> braces = {"c", "h", "cc", "cpp", "cxx", "hpp", "hh", "hxx", "ipp", "js", "mjs", "ts", "jsx", "tsx",
                                         "java", "kt", "cs", "go", "rs", "swift", "php", "css", "scss", "json", "qml", "glsl", "m", "mm"};
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    if (suffix == QLatin1String("py"))
        return "{([:";
    if (braces.contains(suffix) || suffix == QLatin1String("cmake") || QFileInfo(fileName).fileName() == QLatin1String("CMakeLists.txt"))
        return "{([";
    return {};
}

std::string indentOpenersForLanguage(const QString &language)
{
    if (language == QLatin1String("python"))
        return "{([:";
    if (language == QLatin1String("c") || language == QLatin1String("cpp") || language == QLatin1String("json") ||
        language == QLatin1String("cmake"))
        return "{([";
    return {};
}

} // namespace

std::string EditView::indentOpeners() const
{
    if (m_languageOverride.isEmpty())
        return indentOpenersFor(m_fileName);
    return indentOpenersForLanguage(m_languageOverride); // "none" gives nothing
}

QString EditView::detectedLanguage() const
{
    const QByteArray name = m_fileName.toUtf8();
    const highlight::Language *language = highlight::languageForFileName(std::string_view(name.constData(), size_t(name.size())));
    return language ? QString::fromStdString(language->name) : QString();
}

void EditView::setLanguageOverride(const QString &name)
{
    if (name == m_languageOverride)
        return;
    m_languageOverride = name;
    m_session.setIndentOpeners(indentOpeners());
    updateBracketMatch();
    updateLanguage();
    if (!m_highlighter)
        submitIndentFolds();
    else
        ++m_foldVersion;
    viewport()->update();
}

#include <algorithm>

namespace {
// Past these sizes the background work costs more than it is worth, and is not done:
// syntax colors and syntax folds (a parse of the whole text), folds by indentation,
// and the git change marks (a comparison of all lines).
constexpr size_t kSyntaxLimitBytes = size_t(16) << 20;
constexpr size_t kMarksLimitBytes = size_t(32) << 20;
constexpr size_t kLongLineBytes = 65536; // longer lines are not measured exactly after each edit
const char kLinesMime[] = "application/x-panic-lines";

std::string toUtf8(const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    return std::string(bytes.constData(), static_cast<size_t>(bytes.size()));
}
} // namespace

EditView::EditView(QWidget *parent) : TextView(parent)
{
    setCaretVisible(true);
    setMultiCursorMouse(true);
    setHighlightCurrentLine(true);
    setAttribute(Qt::WA_InputMethodEnabled, true);
    m_observer = m_session.buffer().addObserver([this](const TextChange &change) { noteChange(change); });
    connect(this, &TextView::selectionChanged, this, [this] { viewChangedSelection(); });

    buildTheme();
    setSpanProvider([this](size_t from, size_t to, std::vector<ColorSpan> &out) {
        if (m_highlights.spans().empty())
            return;
        std::vector<highlight::Span> spans;
        m_highlights.spansIn(from, to, spans);
        for (const highlight::Span &span : spans) {
            const TokenStyle &style = m_theme[size_t(span.token)];
            if (style.color.isValid() || style.italic || style.bold)
                out.push_back(ColorSpan{span.start, span.end, style.color, style.italic, style.bold});
        }
    });
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { wantHighlights(); });
    setGutterMarkProvider([this](size_t line) { return gutterMarkFor(line); });
    setFoldingEnabled(true);
    m_session.setRowFinder([this](size_t offset, long rows, bool *moved) {
        const RowSpan span = rowAround(offset, rows, moved);
        return EditSession::Row{span.start, span.end, span.startColumn, span.indent};
    });
    submitIndentFolds();
}

EditView::~EditView()
{
    m_searchWorker.reset();
    m_replaceWorker.reset();
    m_changeWorker.reset();
    m_widthWorker.reset();
    m_foldWorker.reset();
    // Stops the thread, so nothing can post to us after this.
    m_highlighter.reset();
}

// ---- syntax highlighting -----------------------------------------------------------

void EditView::buildTheme()
{
    using highlight::Token;
    const bool dark = palette().color(QPalette::Base).lightness() < 128;
    auto set = [&](Token token, const char *light, const char *darkColor, bool italic = false, bool bold = false) {
        m_theme[size_t(token)] = TokenStyle{QColor(dark ? darkColor : light), italic, bold};
    };
    // Close to GitHub's two themes.
    set(Token::Keyword, "#cf222e", "#ff7b72");
    set(Token::Type, "#953800", "#ffa657");
    set(Token::Function, "#8250df", "#d2a8ff");
    set(Token::String, "#0a3069", "#a5d6ff");
    set(Token::Escape, "#0550ae", "#79c0ff");
    set(Token::Number, "#0550ae", "#79c0ff");
    set(Token::Comment, "#6e7781", "#8b949e", true);
    set(Token::Constant, "#0550ae", "#79c0ff");
    set(Token::Preprocessor, "#cf222e", "#ff7b72");
    set(Token::Label, "#953800", "#ffa657");
    set(Token::Heading, "#0550ae", "#79c0ff", false, true);
    set(Token::Link, "#0969da", "#58a6ff");
    // Plain text: operators, properties, variables.
    m_theme[size_t(Token::None)] = TokenStyle{};
    m_theme[size_t(Token::Operator)] = TokenStyle{};
    m_theme[size_t(Token::Property)] = TokenStyle{};
    // Emphasis keeps the text color and only changes the weight or slant.
    m_theme[size_t(Token::Emphasis)] = TokenStyle{QColor(), true, false};
    m_theme[size_t(Token::Strong)] = TokenStyle{QColor(), false, true};
    // Git's usual green, blue and red.
    m_markColors = {QColor(dark ? "#3fb950" : "#2da44e"), QColor(dark ? "#58a6ff" : "#0969da"),
                    QColor(dark ? "#f85149" : "#cf222e")};
}

void EditView::changeEvent(QEvent *event)
{
    TextView::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) {
        buildTheme();
        viewport()->update();
    }
}

void EditView::resizeEvent(QResizeEvent *event)
{
    TextView::resizeEvent(event);
    wantHighlights();
}

QColor EditView::syntaxColorAt(size_t offset) const
{
    std::vector<highlight::Span> spans;
    m_highlights.spansIn(offset, offset + 1, spans);
    return spans.empty() ? QColor() : m_theme[size_t(spans.front().token)].color;
}

#ifdef PANIC_HAVE_TREE_SITTER

void EditView::setFileName(const QString &fileName)
{
    m_fileName = fileName;
    m_session.setIndentOpeners(indentOpeners());
    updateBracketMatch();
    updateLanguage();
    if (!m_highlighter)
        submitIndentFolds();
    else
        ++m_foldVersion; // an answer from the indentation worker is not wanted any more
    viewport()->update();
}

// Makes the highlighter match the file name and the size of the text: one for
// the language of the file, unless the text is too large to parse. Returns true
// if it made a new one, which already has the current text.
bool EditView::updateLanguage()
{
    const QByteArray name = m_fileName.toUtf8();
    const highlight::Language *language = nullptr;
    if (m_languageOverride.isEmpty()) {
        language = highlight::languageForFileName(std::string_view(name.constData(), size_t(name.size())));
    } else if (m_languageOverride != QLatin1String("none")) {
        const QByteArray chosen = m_languageOverride.toUtf8();
        language = highlight::languageByName(std::string_view(chosen.constData(), size_t(chosen.size())));
    }
    if (language && m_session.rope().size() > kSyntaxLimitBytes)
        language = nullptr;
    const QString languageName = language ? QString::fromStdString(language->name) : QString();
    if (languageName == m_languageName)
        return false;
    m_highlighter.reset();
    m_highlights.clear();
    m_languageName.clear();
    setFoldRanges({}); // from the new source
    if (!language)
        return false;
    auto highlighter = std::make_unique<highlight::SyntaxHighlighter>(*language, [this] {
        // On the worker's thread: ask the UI thread to collect, once at a time.
        if (!m_highlightPosted.exchange(true))
            QMetaObject::invokeMethod(this, [this] { highlightsReady(); }, Qt::QueuedConnection);
    });
    if (!highlighter->ok()) {
        qWarning("No syntax highlighting: %s", highlighter->error().c_str());
        return false;
    }
    m_highlighter = std::move(highlighter);
    m_languageName = languageName;
    m_highlighter->setDocument(m_session.rope());
    wantHighlights();
    return true;
}

void EditView::highlightsReady()
{
    m_highlightPosted = false;
    if (!m_highlighter)
        return;
    if (m_highlighter->poll(m_highlights)) {
        updateBracketMatch(); // a bracket may turn out to be in a string
        viewport()->update();
    }
    std::vector<FoldRange> folds;
    if (m_highlighter->takeFolds(folds))
        setFoldRanges(std::move(folds));
}

// Asks for colors for what is on screen and some way beyond it, unless what is
// there already covers it.
void EditView::wantHighlights()
{
    if (!m_highlighter)
        return;
    const Rope &rope = m_session.rope();
    const size_t lines = rope.lineCount();
    const size_t first = std::min(firstVisibleLine(), lines - 1);
    const size_t last = std::min(lastVisibleLine() + 1, lines - 1);
    const size_t visible = last - first + 1; // folded lines are not on screen, but they are in between
    const size_t margin = std::max<size_t>(60, visible * 2);
    auto lineStartOf = [&](size_t line) { return rope.lineStart(std::min(line, lines - 1)); };
    auto lineEndOf = [&](size_t line) { return rope.lineEnd(std::min(line, lines - 1)); };
    const size_t half = margin / 2;
    if (m_highlights.covers(lineStartOf(first > half ? first - half : 0), lineEndOf(last + half)))
        return;
    m_highlighter->setRange(lineStartOf(first > margin ? first - margin : 0), lineEndOf(last + margin));
}

#else

void EditView::setFileName(const QString &fileName)
{
    m_fileName = fileName;
    m_session.setIndentOpeners(indentOpeners());
    submitIndentFolds();
}
bool EditView::updateLanguage() { return false; }
void EditView::highlightsReady() {}
void EditView::wantHighlights() {}

#endif

// ---- folding ------------------------------------------------------------------------

// Text with no grammar folds by indentation, worked out on a thread of its own.
void EditView::submitIndentFolds()
{
    if (m_highlighter)
        return;
    if (m_session.rope().size() > kSyntaxLimitBytes) {
        ++m_foldVersion; // whatever the worker is on is not wanted
        return;
    }
    if (!m_foldWorker) {
        m_foldWorker = std::make_unique<LatestWorker<FoldInput, FoldResult>>(
            [](const FoldInput &in) { return FoldResult{in.version, foldsByIndentation(in.text, in.tabWidth)}; },
            [this] {
                if (!m_foldsPosted.exchange(true))
                    QMetaObject::invokeMethod(this, [this] { indentFoldsReady(); }, Qt::QueuedConnection);
            });
    }
    m_foldWorker->submit(FoldInput{m_session.rope(), tabWidth(), ++m_foldVersion});
}

void EditView::indentFoldsReady()
{
    m_foldsPosted = false;
    if (!m_foldWorker)
        return;
    std::optional<FoldResult> result = m_foldWorker->take();
    if (!result || result->version != m_foldVersion || m_highlighter)
        return; // out of date: a newer one is coming
    setFoldRanges(std::move(result->ranges));
}

// ---- width of long lines -----------------------------------------------------------

// After an edit in a line too long to measure on every keystroke, the exact width
// of the text is worked out on a thread of its own. Edits that come faster than it
// finishes replace each other; the width is set when one finishes with no newer edit.
void EditView::submitWidth()
{
    if (!m_widthWorker) {
        m_widthWorker = std::make_unique<LatestWorker<WidthInput, WidthResult>>(
            [](const WidthInput &in) { return WidthResult{in.version, longestLineOf(in.text, in.tabWidth)}; },
            [this] {
                if (!m_widthPosted.exchange(true))
                    QMetaObject::invokeMethod(this, [this] { widthReady(); }, Qt::QueuedConnection);
            });
    }
    m_widthWorker->submit(WidthInput{m_session.rope(), tabWidth(), ++m_widthVersion});
}

void EditView::widthReady()
{
    m_widthPosted = false;
    if (!m_widthWorker)
        return;
    std::optional<WidthResult> result = m_widthWorker->take();
    if (!result || result->version != m_widthVersion)
        return; // out of date: a newer one is coming, or the text was replaced
    m_widthDirty = false;
    setLongestLine(result->columns);
}

// ---- git change marks --------------------------------------------------------------

void EditView::setChangeBase(const std::optional<QString> &base)
{
    ++m_baseId;
    m_runs.clear();
    m_deletions.clear();
    m_marksLineCount = m_session.rope().lineCount();
    if (!base) {
        m_hasBase = false;
        m_base = Rope();
        viewport()->update();
        return;
    }
    m_hasBase = true;
    m_base = Rope(toUtf8(*base));
    if (!m_changeWorker) {
        // The worker keeps the line hashes of the base it saw last, which is
        // most of the work when only the text changed.
        struct Cache {
            uint64_t baseId = 0;
            std::vector<uint64_t> hashes;
        };
        auto cache = std::make_shared<Cache>();
        m_changeWorker = std::make_unique<LatestWorker<ChangeInput, ChangeResult>>(
            [cache](const ChangeInput &in) {
                if (cache->baseId != in.baseId) {
                    cache->hashes = diff::lineHashes(in.base);
                    cache->baseId = in.baseId;
                }
                const auto hunks = diff::diffLines(cache->hashes, diff::lineHashes(in.text));
                return ChangeResult{in.baseId, in.version, diff::changeMarks(hunks)};
            },
            [this] {
                // On the worker's thread: ask the UI thread to collect, once at a time.
                if (!m_changesPosted.exchange(true))
                    QMetaObject::invokeMethod(this, [this] { changesReady(); }, Qt::QueuedConnection);
            });
    }
    submitChanges();
    viewport()->update();
}

void EditView::submitChanges()
{
    if (!m_hasBase || !m_changeWorker)
        return;
    if (m_session.rope().size() > kMarksLimitBytes) {
        ++m_changeVersion; // an answer for the text as it was is not wanted
        m_runs.clear();
        m_deletions.clear();
        viewport()->update();
        return;
    }
    m_changeWorker->submit(ChangeInput{m_session.rope(), m_base, m_baseId, ++m_changeVersion});
}

void EditView::changesReady()
{
    m_changesPosted = false;
    if (!m_changeWorker)
        return;
    std::optional<ChangeResult> result = m_changeWorker->take();
    // Not about the current base or text: a newer result is on its way.
    if (!result || result->baseId != m_baseId || result->version != m_changeVersion)
        return;
    m_runs.clear();
    m_deletions.clear();
    for (const diff::ChangeMark &mark : result->marks) {
        if (mark.kind == diff::ChangeKind::Deleted)
            m_deletions.push_back(mark.firstLine);
        else
            m_runs.push_back(mark);
    }
    m_marksLineCount = m_session.rope().lineCount();
    viewport()->update();
}

// Keeps the marks on the right lines while an edit's own comparison is pending.
void EditView::shiftMarks(size_t line, long delta)
{
    if (delta == 0 || (m_runs.empty() && m_deletions.empty()))
        return;
    auto moved = [&](size_t value) { return size_t(std::max(long(line) + 1, long(value) + delta)); };
    for (diff::ChangeMark &run : m_runs) {
        if (run.firstLine > line)
            run.firstLine = moved(run.firstLine);
        else if (line < run.firstLine + run.lineCount) // the edit is inside it
            run.lineCount = size_t(std::max(1L, long(run.lineCount) + delta));
    }
    for (size_t &deletion : m_deletions)
        if (deletion > line)
            deletion = moved(deletion);
}

TextView::GutterMark EditView::gutterMarkFor(size_t line) const
{
    GutterMark mark;
    if (!m_hasBase)
        return mark;
    auto next = std::upper_bound(m_runs.begin(), m_runs.end(), line,
                                 [](size_t l, const diff::ChangeMark &run) { return l < run.firstLine; });
    if (next != m_runs.begin()) {
        const diff::ChangeMark &run = *(next - 1);
        if (line < run.firstLine + run.lineCount)
            mark.bar = m_markColors[run.kind == diff::ChangeKind::Added ? 0 : 1];
    }
    mark.deletedColor = m_markColors[2];
    mark.deletedAbove = std::binary_search(m_deletions.begin(), m_deletions.end(), line);
    mark.deletedBelow = line + 1 == m_session.rope().lineCount() &&
                        std::binary_search(m_deletions.begin(), m_deletions.end(), line + 1);
    return mark;
}

// The observer runs right after each edit, with the buffer as it is then, so
// the lines it touched can be measured here. The scroll range only grows.
void EditView::noteChange(const TextChange &change)
{
    if (!m_resetting) {
        m_highlights.applyChange(change.offset, change.oldLength, change.newLength);
#ifdef PANIC_HAVE_TREE_SITTER
        if (m_highlighter)
            m_highlighter->edited(m_session.rope(), change);
#endif
    }
    const Rope &rope = m_session.rope();
    if (!m_resetting) {
        const size_t lines = rope.lineCount();
        const long delta = long(lines) - long(m_marksLineCount);
        m_marksLineCount = lines;
        const size_t line = rope.lineOfOffset(std::min(change.offset, rope.size()));
        adjustFoldsForEdit(line, delta);
        wrapForEdit(rope, change.offset, change.newLength, delta);
        if (m_hasBase)
            shiftMarks(line, delta);
    }
    const size_t first = rope.lineOfOffset(std::min(change.offset, rope.size()));
    const size_t last = rope.lineOfOffset(std::min(change.offset + change.newLength, rope.size()));
    for (size_t line = first; line <= last; ++line) {
        const size_t bytes = rope.lineEnd(line) - rope.lineStart(line);
        // Measuring a line of megabytes on every keystroke is what makes typing in it
        // slow. Its length in bytes stands in for the scroll range until the exact
        // width comes from a thread of its own (submitWidth), once typing pauses.
        m_pendingLongest = std::max(m_pendingLongest, bytes > kLongLineBytes ? bytes : cell::lineColumnsOf(rope, line, tabWidth()));
        if (bytes > kLongLineBytes)
            m_widthDirty = true;
    }
}

void EditView::setPlainText(const QString &text)
{
    if (hasPreedit()) {
        clearPreedit();
        QGuiApplication::inputMethod()->reset();
    }
    m_syncing = true;
    m_resetting = true; // not an edit: the highlighter starts over below
    m_session.reset(toUtf8(text));
    m_resetting = false;
    if (const std::string unit = EditSession::detectIndentUnit(m_session.rope()); !unit.empty())
        m_session.setIndentUnit(unit); // a file keeps the indentation it has
    setRope(m_session.rope());
    m_syncing = false;
    m_highlights.clear();
#ifdef PANIC_HAVE_TREE_SITTER
    // A new text may be too large to parse, or small enough to parse again.
    if (!updateLanguage() && m_highlighter) {
        m_highlighter->setDocument(m_session.rope());
        wantHighlights();
    }
#endif
    m_pendingLongest = 0;
    m_widthDirty = false;
    ++m_widthVersion; // a width measured for the old text is not wanted
    updateBracketMatch();
    m_lastModified = false;
    m_runs.clear();
    m_deletions.clear();
    m_marksLineCount = m_session.rope().lineCount();
    submitChanges();
    if (!m_highlighter)
        submitIndentFolds();
    scheduleSearch();
    emit textChanged();
    emit modifiedChanged(false);
    emit cursorPositionChanged();
}

QString EditView::toPlainText() const
{
    const std::string text = m_session.buffer().text();
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

void EditView::setReadOnly(bool readOnly)
{
    m_readOnly = readOnly;
}

void EditView::setModified(bool modified)
{
    if (modified) // there is no way to mark text changed without changing it
        return;
    m_session.buffer().markSaved();
    if (m_lastModified) {
        m_lastModified = false;
        emit modifiedChanged(false);
    }
}

void EditView::setIndentUnit(const QString &unit)
{
    m_session.setIndentUnit(toUtf8(unit));
}

void EditView::setTabWidth(int tabWidth)
{
    m_session.setTabWidth(tabWidth);
    TextView::setTabWidth(tabWidth);
}

EditView::CursorPosition EditView::cursorPosition() const
{
    const Rope &rope = m_session.rope();
    const size_t head = m_session.selections().primary().head;
    const size_t line = rope.lineOfOffset(head);
    return {int(line), int(rope.utf16Distance(rope.lineStart(line), head))};
}

void EditView::setCursorPosition(CursorPosition position)
{
    const Rope &rope = m_session.rope();
    const size_t line = size_t(std::clamp(position.line, 0, int(std::min<size_t>(rope.lineCount() - 1, INT_MAX))));
    const size_t offset = rope.advanceUtf16(rope.lineStart(line), size_t(std::max(0, position.column)), rope.lineEnd(line));
    m_session.setSelections(SelectionSet(Selection{offset, offset, std::nullopt}));
    afterCommand(false);
}

// ---- commands -----------------------------------------------------------------

template<class Command>
void EditView::edit(Command &&command)
{
    if (m_readOnly)
        return;
    afterCommand(command());
}

// Brings the view in line with the session: the text if it changed, always the
// selections, and keeps the primary caret in view.
void EditView::afterCommand(bool changed)
{
    m_syncing = true;
    if (changed) {
        setRopeAfterEdit(m_session.rope(), m_pendingLongest);
        m_pendingLongest = 0;
        if (m_widthDirty)
            submitWidth();
        submitChanges();
        if (!m_highlighter)
            submitIndentFolds();
        scheduleSearch();
    }
    setSelections(m_session.selections());
    m_syncing = false;
    ensureOffsetVisible(m_session.selections().primary().head);
    if (changed) {
        wantHighlights(); // text added past the colored part
        emit textChanged();
    }
    const bool modified = isModified();
    if (modified != m_lastModified) {
        m_lastModified = modified;
        emit modifiedChanged(modified);
    }
    refreshFindMarks();
    updateBracketMatch();
    emit cursorPositionChanged();
}

// The mouse changed the selection: tell the session, which may adjust it.
void EditView::viewChangedSelection()
{
    if (m_syncing)
        return;
    m_session.setSelections(selections());
    if (!(m_session.selections() == selections())) {
        m_syncing = true;
        setSelections(m_session.selections());
        m_syncing = false;
    }
    refreshFindMarks();
    updateBracketMatch();
    emit cursorPositionChanged();
}

void EditView::undo()
{
    edit([this] { return m_session.undo(); });
}

void EditView::redo()
{
    edit([this] { return m_session.redo(); });
}

void EditView::setClipboard(const EditSession::ClipboardText &text) const
{
    auto *mime = new QMimeData;
    mime->setText(QString::fromUtf8(text.text.data(), static_cast<qsizetype>(text.text.size())));
    if (text.lines)
        mime->setData(QString::fromLatin1(kLinesMime), "1");
    QApplication::clipboard()->setMimeData(mime);
}

void EditView::copy() const
{
    setClipboard(m_session.copyText());
}

void EditView::cut()
{
    if (m_readOnly) {
        copy();
        return;
    }
    // The session says what it took, so the clipboard gets exactly that.
    const EditSession::ClipboardText taken = m_session.cut();
    setClipboard(taken);
    afterCommand(true);
}

void EditView::replaceWholeText(const QString &text)
{
    const std::string bytes = toUtf8(text);
    const size_t length = m_session.buffer().size();
    if (length == 0 && bytes.empty())
        return;
    if (m_session.replaceRanges({EditSession::RangeEdit{0, length, bytes}}))
        afterCommand(true);
}

void EditView::pasteText(const QString &raw, bool lines)
{
    QString text = raw;
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    if (text.isEmpty())
        return;
    const std::string bytes = toUtf8(text);
    edit([&] { return m_session.paste(bytes, lines); });
}

void EditView::paste()
{
    const QMimeData *mime = QApplication::clipboard()->mimeData();
    if (!mime || !mime->hasText())
        return;
    pasteText(mime->text(), mime->hasFormat(QString::fromLatin1(kLinesMime)));
}

// ---- events -------------------------------------------------------------------

void EditView::focusInEvent(QFocusEvent *event)
{
    TextView::focusInEvent(event);
    viewport()->update();
}

void EditView::focusOutEvent(QFocusEvent *event)
{
    clearPreedit(); // the input method is not ours any more
    TextView::focusOutEvent(event);
    viewport()->update();
}

void EditView::mousePressEvent(QMouseEvent *event)
{
    commitPreedit();
    if (event->button() == Qt::MiddleButton) {
        setFocus(Qt::MouseFocusReason);
        QClipboard *clipboard = QApplication::clipboard();
        if (!m_readOnly && clipboard->supportsSelection()) {
            const size_t offset = offsetAt(event->pos());
            m_session.setSelections(SelectionSet(Selection{offset, offset, std::nullopt}));
            afterCommand(false);
            pasteText(clipboard->text(QClipboard::Selection), false);
        }
        event->accept();
        return;
    }
    TextView::mousePressEvent(event);
}

bool EditView::hasSelection() const
{
    const SelectionSet &set = m_session.selections();
    for (size_t i = 0; i < set.size(); ++i) {
        if (!set[i].empty())
            return true;
    }
    return false;
}

// The label shows the key the platform uses, without making it a shortcut: the
// keys themselves are handled in keyPressEvent, and an action with a shortcut
// could clash with the main window's.
static QString withKey(const QString &text, QKeySequence::StandardKey key)
{
    const QKeySequence sequence = QKeySequence(key);
    return sequence.isEmpty() ? text : text + QLatin1Char('\t') + sequence.toString(QKeySequence::NativeText);
}

QMenu *EditView::createContextMenu()
{
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const bool writable = !m_readOnly;
    const bool selected = hasSelection();
    const QMimeData *mime = QApplication::clipboard()->mimeData();
    const bool canPaste = writable && mime && mime->hasText();

    auto add = [&](const QString &text, const char *icon, bool enabled, auto &&run) {
        QAction *action = menu->addAction(QIcon::fromTheme(QString::fromLatin1(icon)), text);
        action->setEnabled(enabled);
        connect(action, &QAction::triggered, this, run);
        return action;
    };
    add(withKey(QStringLiteral("&Undo"), QKeySequence::Undo), "edit-undo", writable && m_session.buffer().canUndo(), [this] { undo(); })
        ->setObjectName("undoAction");
    add(withKey(QStringLiteral("&Redo"), QKeySequence::Redo), "edit-redo", writable && m_session.buffer().canRedo(), [this] { redo(); })
        ->setObjectName("redoAction");
    menu->addSeparator();
    add(withKey(QStringLiteral("Cu&t"), QKeySequence::Cut), "edit-cut", writable && selected, [this] { cut(); })
        ->setObjectName("cutAction");
    add(withKey(QStringLiteral("&Copy"), QKeySequence::Copy), "edit-copy", selected, [this] { copy(); })->setObjectName("copyAction");
    add(withKey(QStringLiteral("&Paste"), QKeySequence::Paste), "edit-paste", canPaste, [this] { paste(); })->setObjectName("pasteAction");
    add(QStringLiteral("&Delete"), "edit-delete", writable && selected, [this] { edit([this] { return m_session.deleteForward(); }); })
        ->setObjectName("deleteAction");
    menu->addSeparator();
    add(withKey(QStringLiteral("Select &All"), QKeySequence::SelectAll), "edit-select-all", m_session.rope().size() > 0, [this] {
        m_session.selectAll();
        afterCommand(false);
    })->setObjectName("selectAllAction");
    return menu;
}

void EditView::contextMenuEvent(QContextMenuEvent *event)
{
    commitPreedit();
    setFocus(Qt::MouseFocusReason);
    QPoint at = event->globalPos();
    if (event->reason() == QContextMenuEvent::Mouse) {
        // Right-clicking outside the selection puts the caret there first, as other
        // editors do, so that Paste and Select All act where the click was.
        const size_t offset = offsetAt(event->pos()); // viewport coordinates
        bool inside = false;
        const SelectionSet &set = m_session.selections();
        for (size_t i = 0; i < set.size() && !inside; ++i)
            inside = !set[i].empty() && offset >= set[i].start() && offset <= set[i].end();
        if (!inside) {
            m_session.setSelections(SelectionSet(Selection{offset, offset, std::nullopt}));
            afterCommand(false);
        }
    } else {
        // From the keyboard: next to the caret.
        const QRect caret = inputMethodQuery(Qt::ImCursorRectangle).toRect();
        at = viewport()->mapToGlobal(caret.bottomLeft());
    }
    createContextMenu()->popup(at);
    event->accept();
}

void EditView::keyPressEvent(QKeyEvent *event)
{
    // A key that reaches us while something is being composed was not wanted by
    // the input method, so what it has is typed first.
    const int key = event->key();
    const bool modifierOnly = key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt ||
                              key == Qt::Key_Meta || key == Qt::Key_AltGr || key == Qt::Key_CapsLock ||
                              key == Qt::Key_NumLock || key == Qt::Key_ScrollLock;
    if (!modifierOnly)
        commitPreedit();
    using Move = EditSession::Move;
    const Qt::KeyboardModifiers mods = event->modifiers();
    const size_t page = size_t(std::max(1, visibleLineCount() - 1));
    auto move = [&](Move how, bool extend, size_t lines = 1) {
        m_session.move(how, extend, lines);
        afterCommand(false);
    };

    // Folding.
    if ((mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier) && !(mods & Qt::AltModifier) &&
        (key == Qt::Key_BracketLeft || key == Qt::Key_BraceLeft || key == Qt::Key_BracketRight ||
         key == Qt::Key_BraceRight)) {
        const size_t line = m_session.rope().lineOfOffset(m_session.selections().primary().head);
        if (key == Qt::Key_BracketLeft || key == Qt::Key_BraceLeft)
            foldAt(line);
        else
            unfoldAt(line);
        event->accept();
        return;
    }

    // Multi-cursor commands.
    if ((mods & Qt::ControlModifier) && (mods & Qt::AltModifier) && !(mods & Qt::ShiftModifier) &&
        (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
        if (m_session.addCaret(event->key() == Qt::Key_Up ? -1 : +1))
            afterCommand(false);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_D && (mods & Qt::ControlModifier) && !(mods & (Qt::ShiftModifier | Qt::AltModifier))) {
        if (m_session.selectNextOccurrence())
            afterCommand(false);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && !(mods & ~Qt::KeypadModifier)) {
        if (!m_session.selections().isSingle() || m_session.selections().hasRange()) {
            SelectionSet one = m_session.selections();
            one.keepOnlyPrimary();
            const size_t head = one.primary().head;
            m_session.setSelections(SelectionSet(Selection{head, head, std::nullopt}));
            afterCommand(false);
            event->accept();
            return;
        }
        TextView::keyPressEvent(event);
        return;
    }

    // Moving and selecting.
    struct Binding {
        QKeySequence::StandardKey key;
        Move how;
        bool extend;
    };
    static const Binding moves[] = {
        {QKeySequence::MoveToNextChar, Move::Right, false},       {QKeySequence::SelectNextChar, Move::Right, true},
        {QKeySequence::MoveToPreviousChar, Move::Left, false},    {QKeySequence::SelectPreviousChar, Move::Left, true},
        {QKeySequence::MoveToNextLine, Move::Down, false},        {QKeySequence::SelectNextLine, Move::Down, true},
        {QKeySequence::MoveToPreviousLine, Move::Up, false},      {QKeySequence::SelectPreviousLine, Move::Up, true},
        {QKeySequence::MoveToNextWord, Move::WordRight, false},   {QKeySequence::SelectNextWord, Move::WordRight, true},
        {QKeySequence::MoveToPreviousWord, Move::WordLeft, false}, {QKeySequence::SelectPreviousWord, Move::WordLeft, true},
        {QKeySequence::MoveToStartOfLine, Move::LineStart, false}, {QKeySequence::SelectStartOfLine, Move::LineStart, true},
        {QKeySequence::MoveToEndOfLine, Move::LineEnd, false},    {QKeySequence::SelectEndOfLine, Move::LineEnd, true},
        {QKeySequence::MoveToStartOfDocument, Move::DocumentStart, false},
        {QKeySequence::SelectStartOfDocument, Move::DocumentStart, true},
        {QKeySequence::MoveToEndOfDocument, Move::DocumentEnd, false},
        {QKeySequence::SelectEndOfDocument, Move::DocumentEnd, true},
        {QKeySequence::MoveToNextPage, Move::PageDown, false},    {QKeySequence::SelectNextPage, Move::PageDown, true},
        {QKeySequence::MoveToPreviousPage, Move::PageUp, false},  {QKeySequence::SelectPreviousPage, Move::PageUp, true},
    };
    for (const Binding &b : moves) {
        if (event->matches(b.key)) {
            move(b.how, b.extend, page);
            event->accept();
            return;
        }
    }
    if (event->matches(QKeySequence::SelectAll)) {
        m_session.selectAll();
        afterCommand(false);
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::Copy)) {
        copy();
        event->accept();
        return;
    }

    // Everything below changes the text.
    if (event->matches(QKeySequence::Undo)) {
        undo();
    } else if (event->matches(QKeySequence::Redo) ||
               // Whatever the desktop's key theme says, both of the usual redo keys work.
               (event->key() == Qt::Key_Y && mods == Qt::ControlModifier) ||
               (event->key() == Qt::Key_Z && mods == (Qt::ControlModifier | Qt::ShiftModifier))) {
        redo();
    } else if (event->matches(QKeySequence::Cut)) {
        cut();
    } else if (event->matches(QKeySequence::Paste)) {
        paste();
    } else if (event->matches(QKeySequence::Delete)) {
        edit([this] { return m_session.deleteForward(); });
    } else if (event->matches(QKeySequence::Backspace) || (event->key() == Qt::Key_Backspace && !(mods & ~Qt::ShiftModifier))) {
        edit([this] { return m_session.backspace(); });
    } else if (event->matches(QKeySequence::DeleteStartOfWord)) {
        edit([this] { return m_session.deleteWordBackward(); });
    } else if (event->matches(QKeySequence::DeleteEndOfWord)) {
        edit([this] { return m_session.deleteWordForward(); });
    } else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        edit([this] { return m_session.insertNewline(); });
    } else if (event->key() == Qt::Key_Tab && !(mods & (Qt::ControlModifier | Qt::AltModifier))) {
        edit([this] { return m_session.indent(); });
    } else if (event->key() == Qt::Key_Backtab) {
        edit([this] { return m_session.outdent(); });
    } else {
        const QString text = event->text();
        const bool control = (mods & Qt::ControlModifier) && !(mods & Qt::AltModifier); // Ctrl+Alt is AltGr on some systems
        // Looks at the whole first character: an emoji is a surrogate pair, which is not printable half by half.
        if (!control && !(mods & Qt::MetaModifier) && !text.isEmpty() && QChar::isPrint(text.toUcs4().first())) {
            const std::string bytes = toUtf8(text);
            edit([&] { return m_session.insertText(bytes); });
        } else {
            TextView::keyPressEvent(event); // scrolling keys and the like
            return;
        }
    }
    event->accept();
}

// ---- input methods ------------------------------------------------------------

// Asks the input method to commit, which comes back as an event. If it does not
// answer, the composed text is dropped so it cannot be left on screen.
void EditView::commitPreedit()
{
    if (!hasPreedit())
        return;
    QGuiApplication::inputMethod()->commit();
    if (hasPreedit()) {
        QInputMethodEvent empty;
        QCoreApplication::sendEvent(this, &empty);
    }
}

// The primary caret's line, or the part of it around the caret when it is very long.
EditView::Surrounding EditView::surrounding() const
{
    constexpr size_t kWindow = 2048; // bytes either side
    const Rope &rope = m_session.rope();
    const Selection &primary = m_session.selections().primary();
    const size_t line = rope.lineOfOffset(primary.head);
    size_t from = rope.lineStart(line);
    size_t to = rope.lineEnd(line);
    const size_t lowest = std::min(primary.head, primary.anchor);
    const size_t highest = std::max(primary.head, primary.anchor);
    if (lowest > from + kWindow) {
        from = lowest - kWindow;
        while (from < lowest && !rope.isCharBoundary(from))
            ++from;
    }
    if (highest + kWindow < to) {
        to = highest + kWindow;
        while (to > highest && !rope.isCharBoundary(to))
            --to;
    }
    Surrounding result;
    result.start = from;
    const std::string bytes = rope.substr(from, to - from);
    result.text = QString::fromUtf8(bytes.data(), static_cast<qsizetype>(bytes.size()));
    // The anchor of a selection that begins or ends outside this window (select
    // all, say) is reported at the nearest end of the window.
    auto position = [&](size_t offset) {
        if (offset <= from)
            return 0;
        if (offset >= to)
            return int(result.text.size());
        return int(rope.utf16Distance(from, offset));
    };
    result.cursor = position(primary.head);
    result.anchor = position(primary.anchor);
    return result;
}

QVariant EditView::inputMethodQuery(Qt::InputMethodQuery query) const
{
    return inputMethodQuery(query, QVariant());
}

QVariant EditView::inputMethodQuery(Qt::InputMethodQuery query, QVariant argument) const
{
    switch (query) {
    case Qt::ImEnabled:
        return !m_readOnly;
    case Qt::ImHints:
        return int(Qt::ImhMultiLine | Qt::ImhNoPredictiveText);
    case Qt::ImCursorRectangle: {
        const QRect rect = hasPreedit() ? preeditCursorRect() : caretRect(m_session.selections().primary().head);
        return rect.translated(viewport()->pos());
    }
    case Qt::ImFont:
        return font();
    case Qt::ImCursorPosition:
        return surrounding().cursor;
    case Qt::ImAnchorPosition:
        return surrounding().anchor;
    case Qt::ImSurroundingText:
        return surrounding().text;
    case Qt::ImCurrentSelection: {
        const Selection &primary = m_session.selections().primary();
        // Not the whole of a selection of megabytes: an input method asks for this often.
        constexpr size_t kLongestSelection = 256 * 1024;
        if (primary.end() - primary.start() > kLongestSelection)
            return QString();
        const std::string bytes = m_session.rope().substr(primary.start(), primary.end() - primary.start());
        return QString::fromUtf8(bytes.data(), static_cast<qsizetype>(bytes.size()));
    }
    case Qt::ImTextBeforeCursor:
    case Qt::ImTextAfterCursor: {
        const Surrounding around = surrounding();
        const int count = std::max(0, argument.isValid() ? argument.toInt() : 0);
        return query == Qt::ImTextBeforeCursor ? around.text.left(around.cursor).right(count)
                                               : around.text.mid(around.cursor, count);
    }
    case Qt::ImMaximumTextLength:
        return QVariant(); // no limit
    default:
        return QVariant();
    }
}

void EditView::inputMethodEvent(QInputMethodEvent *event)
{
    if (m_readOnly) {
        event->ignore();
        return;
    }
    event->accept();

    // What the input method says about how to draw the composed text.
    std::vector<PreeditFormat> formats;
    int cursor = event->preeditString().size(); // at the end, unless told otherwise
    for (const QInputMethodEvent::Attribute &attribute : event->attributes()) {
        if (attribute.type == QInputMethodEvent::TextFormat) {
            const QTextCharFormat format = qvariant_cast<QTextFormat>(attribute.value).toCharFormat();
            PreeditFormat f;
            f.start = attribute.start;
            f.length = attribute.length;
            f.underline = format.underlineStyle() != QTextCharFormat::NoUnderline;
            if (format.background().style() != Qt::NoBrush)
                f.background = format.background().color();
            formats.push_back(f);
        } else if (attribute.type == QInputMethodEvent::Cursor) {
            cursor = attribute.length > 0 ? attribute.start : -1; // length 0: the caret is hidden
        }
    }

    const bool replaces = event->replacementLength() > 0;
    const bool commits = !event->commitString().isEmpty();
    clearPreedit();

    if (replaces || commits) {
        if (replaces) {
            // Text around the primary caret is to be replaced: work on that one
            // caret, with the range selected, so the commit takes its place.
            const Surrounding around = surrounding();
            const int from = std::clamp(around.cursor + event->replacementStart(), 0, int(around.text.size()));
            const int to = std::clamp(from + event->replacementLength(), from, int(around.text.size()));
            const size_t start = around.start + size_t(around.text.left(from).toUtf8().size());
            const size_t end = around.start + size_t(around.text.left(to).toUtf8().size());
            m_session.setSelections(SelectionSet(Selection{start, end, std::nullopt}));
        }
        const std::string bytes = toUtf8(event->commitString());
        afterCommand(m_session.insertText(bytes));
    }

    const QString preedit = event->preeditString();
    if (!preedit.isEmpty()) {
        // Composing over the primary selection replaces it, as typing would.
        // That is the only caret the composing is at, so the others stay as they are.
        const Selection primary = m_session.selections().primary();
        if (!primary.empty()) {
            m_session.setSelections(SelectionSet(Selection{primary.anchor, primary.head, std::nullopt}));
            afterCommand(m_session.insertText({}));
        }
        setPreedit(m_session.selections().primary().head, preedit, formats, cursor);
        ensureOffsetVisible(m_session.selections().primary().head);
    }
    // The input method is told where the caret is, to place its window.
    QGuiApplication::inputMethod()->update(Qt::ImCursorRectangle | Qt::ImCursorPosition | Qt::ImSurroundingText |
                                           Qt::ImAnchorPosition | Qt::ImCurrentSelection);
}


// ---- find and replace -----------------------------------------------------------

namespace {
constexpr size_t kMaxMatches = 100000;

std::vector<ByteRange>::const_iterator firstStartingAtOrAfter(const std::vector<ByteRange> &list, size_t offset)
{
    return std::lower_bound(list.begin(), list.end(), offset,
                            [](const ByteRange &r, size_t value) { return r.start < value; });
}
} // namespace

void EditView::setFindQuery(const QString &pattern, Editor::FindOptions options)
{
    m_findPattern = pattern;
    m_findOptions = options;
    m_query = search::Query(pattern, search::Options{options.matchCase, options.wholeWord, options.regex});
    m_matches.reset();
    m_matchesLimited = false;
    ++m_searchVersion; // an answer for the old pattern is not wanted
    setMarkedRanges(nullptr);
    if (!m_query.isValid()) {
        m_searchPending = false;
        emit findStatusChanged();
        return;
    }
    submitSearch();
}

void EditView::scheduleSearch()
{
    if (!m_query.isValid())
        return;
    m_matches.reset();
    m_searchPending = true;
    setMarkedRanges(nullptr);
    if (m_searchScheduled)
        return;
    m_searchScheduled = true;
    QTimer::singleShot(0, this, [this] {
        m_searchScheduled = false;
        if (m_query.isValid())
            submitSearch();
    });
}

void EditView::submitSearch()
{
    if (!m_searchWorker) {
        m_searchWorker = std::make_unique<LatestWorker<SearchInput, SearchResult>>(
            [](const SearchInput &in) {
                const search::Query query(in.pattern,
                                          search::Options{in.options.matchCase, in.options.wholeWord, in.options.regex});
                SearchResult out;
                out.version = in.version;
                bool limited = false;
                out.matches = std::make_shared<const std::vector<ByteRange>>(
                    search::findAll(in.text, query, kMaxMatches, {}, &limited));
                out.limited = limited;
                return out;
            },
            [this] {
                if (!m_searchPosted.exchange(true))
                    QMetaObject::invokeMethod(this, [this] { searchReady(); }, Qt::QueuedConnection);
            });
    }
    m_searchPending = true;
    m_searchWorker->submit(SearchInput{m_session.rope(), m_findPattern, m_findOptions, ++m_searchVersion});
    emit findStatusChanged();
}

void EditView::searchReady()
{
    m_searchPosted = false;
    if (!m_searchWorker)
        return;
    std::optional<SearchResult> result = m_searchWorker->take();
    if (!result || result->version != m_searchVersion)
        return; // for an older pattern or text; a newer answer is on its way
    m_matches = result->matches;
    m_matchesLimited = result->limited;
    m_searchPending = false;
    refreshFindMarks();
    emit findStatusChanged();
}

int EditView::currentMatchNumber() const
{
    if (!m_matches)
        return 0;
    const Selection &sel = m_session.selections().primary();
    const auto it = firstStartingAtOrAfter(*m_matches, sel.start());
    if (it == m_matches->end() || it->start != sel.start() || it->end != sel.end())
        return 0;
    return int(it - m_matches->begin()) + 1;
}

// The bracket at the caret (the one just before it, else the one after it) and
// the one it pairs with, marked in the view. Brackets in strings and comments do
// not count, as far as the syntax colors tell. The search stops after a limit, so
// that a caret in a huge file costs nothing noticeable.
void EditView::updateBracketMatch()
{
    const SelectionSet &selections = m_session.selections();
    const Rope &rope = m_session.rope();
    if (m_session.indentOpeners().empty() || selections.size() != 1 || !selections.primary().empty()) {
        setBracketMarks(SIZE_MAX, SIZE_MAX);
        return;
    }
    const size_t caret = selections.primary().head;
    auto bracketAt = [&](size_t offset) -> char {
        if (offset >= rope.size())
            return 0;
        const char c = rope.byteAt(offset);
        return std::strchr("()[]{}", c) && c ? c : 0;
    };
    auto isCode = [&](size_t offset) {
        std::vector<highlight::Span> spans;
        if (!m_highlights.covers(offset, offset + 1))
            return true;
        m_highlights.spansIn(offset, offset + 1, spans);
        if (spans.empty())
            return true;
        const highlight::Token token = spans.front().token;
        return token != highlight::Token::String && token != highlight::Token::Comment && token != highlight::Token::Escape;
    };
    size_t at = SIZE_MAX;
    char bracket = 0;
    if (caret > 0 && (bracket = bracketAt(caret - 1)) && isCode(caret - 1))
        at = caret - 1;
    else if ((bracket = bracketAt(caret)) && isCode(caret))
        at = caret;
    if (at == SIZE_MAX) {
        setBracketMarks(SIZE_MAX, SIZE_MAX);
        return;
    }
    constexpr size_t kLimit = 200000;
    const bool opening = bracket == '(' || bracket == '[' || bracket == '{';
    const char partner = bracket == '(' ? ')' : bracket == ')' ? '(' : bracket == '[' ? ']' : bracket == ']' ? '[' : bracket == '{' ? '}' : '{';
    size_t found = SIZE_MAX;
    int depth = 0;
    if (opening) {
        const size_t from = at + 1;
        const size_t to = std::min(rope.size(), from + kLimit);
        const std::string window = from < to ? rope.substr(from, to - from) : std::string();
        for (size_t i = 0; i < window.size() && found == SIZE_MAX; ++i) {
            if (window[i] != bracket && window[i] != partner)
                continue;
            if (!isCode(from + i))
                continue;
            if (window[i] == bracket)
                ++depth;
            else if (depth-- == 0)
                found = from + i;
        }
    } else {
        const size_t from = at > kLimit ? at - kLimit : 0;
        const std::string window = rope.substr(from, at - from);
        for (size_t i = window.size(); i-- > 0 && found == SIZE_MAX;) {
            if (window[i] != bracket && window[i] != partner)
                continue;
            if (!isCode(from + i))
                continue;
            if (window[i] == bracket)
                ++depth;
            else if (depth-- == 0)
                found = from + i;
        }
    }
    setBracketMarks(at, found);
}

void EditView::refreshFindMarks()
{
    if (!m_matches)
        return;
    setMarkedRanges(m_matches, long(currentMatchNumber()) - 1);
    emit findStatusChanged();
}

Editor::FindStatus EditView::findStatus() const
{
    Editor::FindStatus status;
    status.hasQuery = !m_findPattern.isEmpty();
    status.valid = m_query.isValid() || !status.hasQuery;
    status.error = m_query.error();
    status.total = m_matches ? m_matches->size() : 0;
    status.limited = m_matchesLimited;
    status.current = currentMatchNumber();
    status.searching = m_query.isValid() && !searchFresh();
    return status;
}

void EditView::selectMatch(const ByteRange &match)
{
    m_session.setSelections(SelectionSet(Selection{match.start, match.end, std::nullopt}));
    afterCommand(false);
}

bool EditView::findNext(bool includeCurrent)
{
    if (!m_query.isValid())
        return false;
    const Selection &sel = m_session.selections().primary();
    const size_t from = includeCurrent ? sel.start() : sel.end();
    std::optional<ByteRange> found;
    if (searchFresh()) {
        if (m_matches->empty())
            return false;
        const auto it = firstStartingAtOrAfter(*m_matches, from);
        found = it != m_matches->end() ? *it : m_matches->front();
    } else {
        found = search::findNext(m_session.rope(), m_query, from);
    }
    if (!found)
        return false;
    selectMatch(*found);
    return true;
}

bool EditView::findPrevious()
{
    if (!m_query.isValid())
        return false;
    const size_t before = m_session.selections().primary().start();
    std::optional<ByteRange> found;
    if (searchFresh()) {
        if (m_matches->empty())
            return false;
        const auto it = firstStartingAtOrAfter(*m_matches, before);
        found = it != m_matches->begin() ? *(it - 1) : m_matches->back();
    } else {
        found = search::findPrevious(m_session.rope(), m_query, before);
    }
    if (!found)
        return false;
    selectMatch(*found);
    return true;
}

bool EditView::replaceCurrent(const QString &replacement)
{
    if (m_readOnly || !m_query.isValid())
        return false;
    const Selection sel = m_session.selections().primary();
    if (!sel.empty()) {
        // Only a selection that is exactly a match is replaced.
        const Rope &rope = m_session.rope();
        const std::optional<ByteRange> match = search::findNext(rope, m_query, sel.start());
        if (match && match->start == sel.start() && match->end == sel.end()) {
            const QString text = search::replacementFor(rope, m_query, *match, replacement);
            m_session.replaceRanges({EditSession::RangeEdit{sel.start(), sel.end() - sel.start(), text.toUtf8().toStdString()}});
            afterCommand(true);
            findNext(false);
            return true;
        }
    }
    return findNext(true);
}

void EditView::replaceAll(const QString &replacement)
{
    if (m_readOnly || !m_query.isValid() || m_replaceRevision != 0) {
        emit replaceFinished(-1);
        return;
    }
    if (!m_replaceWorker) {
        m_replaceWorker = std::make_unique<LatestWorker<ReplaceInput, ReplaceResult>>(
            [](const ReplaceInput &in) {
                const search::Query query(in.pattern,
                                          search::Options{in.options.matchCase, in.options.wholeWord, in.options.regex});
                ReplaceResult out;
                out.revision = in.revision;
                for (search::Replacement &r : search::replaceAll(in.text, query, in.replacement))
                    out.edits.push_back(EditSession::RangeEdit{r.start, r.length, std::move(r.text)});
                return out;
            },
            [this] {
                if (!m_replacePosted.exchange(true))
                    QMetaObject::invokeMethod(this, [this] { replaceReady(); }, Qt::QueuedConnection);
            });
    }
    const uint64_t revision = m_session.buffer().revision();
    m_replaceRevision = revision + 1;
    m_replaceWorker->submit(ReplaceInput{m_session.rope(), m_findPattern, m_findOptions, replacement, revision});
}

void EditView::replaceReady()
{
    m_replacePosted = false;
    if (!m_replaceWorker)
        return;
    std::optional<ReplaceResult> result = m_replaceWorker->take();
    if (!result || m_replaceRevision == 0)
        return;
    m_replaceRevision = 0;
    // The text changed while the replacements were being worked out: they no
    // longer fit, and applying them could damage it.
    if (m_readOnly || m_session.buffer().revision() != result->revision) {
        emit replaceFinished(-1);
        return;
    }
    const int count = int(result->edits.size());
    if (m_session.replaceRanges(result->edits))
        afterCommand(true);
    emit replaceFinished(count);
}
