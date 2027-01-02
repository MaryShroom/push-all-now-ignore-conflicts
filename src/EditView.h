#pragma once

#include "EditSession.h"
#include "HighlightMap.h"
#include "LatestWorker.h"
#include "Search.h"
#include "Editor.h"
#include "LineDiff.h"
#include "TextView.h"

#include <QInputMethodEvent>
#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <QString>
#include <QVariant>

// An editable text view: TextView plus the editing of text/EditSession.h.
//
// - Any number of carets and selections. Alt+click adds a caret, Alt+drag adds
//   a selection, Ctrl+Alt+Up/Down adds a caret on the line above or below,
//   Ctrl+D selects the word and then the next place it occurs, Esc goes back to
//   one caret. Typing, deleting, indenting and pasting act on all of them.
// - Undo and redo (Ctrl+Z, Ctrl+Shift+Z / Ctrl+Y) put the selections back too.
// - Cut, copy and paste. With nothing selected, copy and cut take the whole
//   line, and pasting that puts it above the line. On X11 a selection made with
//   the mouse is the primary selection, and middle click pastes it.
// - The caret does not blink. Nothing runs while idle.
// - Text is '\n' separated; a paste is converted to that.
// - Syntax highlighting with tree-sitter, for the languages in highlight/Languages.h.
//   Parsing happens on a thread of its own; typing never waits for it, and the
//   colors catch up a moment later.
// - Folding: the ranges come from the syntax tree for C and C++ (blocks,
//   block comments, macros, #if), and from indentation for anything else. See
//   TextView for what folding does to lines on screen; the caret movement
//   commands skip hidden lines. Ctrl+Shift+[ folds around the caret and
//   Ctrl+Shift+] unfolds.
// - Git change marks in the gutter: given the text of the file at HEAD
//   (setChangeBase), lines that were added, modified or removed since then get a
//   green, blue or red mark. The comparison runs on a thread of its own and the
//   marks follow edits at once, then settle when it is done.
// - Input methods (Chinese, Japanese, Korean, compose keys, emoji pickers). Text
//   being composed is drawn at the primary caret and is not in the document
//   until it is committed; a commit is typed at every caret. A click, a cursor
//   key or any other change commits what is being composed first.
namespace highlight {
class QMenu;
class SyntaxHighlighter;
}

class EditView : public TextView
{
    Q_OBJECT

public:
    explicit EditView(QWidget *parent = nullptr);
    ~EditView() override;

    // The name of the file, from which the language for syntax highlighting is
    // chosen ("main.cpp"). A name with no known language turns it off.
    void setFileName(const QString &fileName);
    // "c", "cpp", or empty when there is no highlighting.
    QString languageName() const { return m_languageName; }
    // A language chosen by hand whatever the file is called: a language name
    // ("cpp"), Editor::plainTextLanguage() for none, or empty to go by the
    // file name. It also decides what Enter indents after.
    void setLanguageOverride(const QString &name);
    QString languageOverride() const { return m_languageOverride; }
    // What the file name alone gives: "cpp", or empty.
    QString detectedLanguage() const;
    // The color the text at `offset` is drawn in, or an invalid color for
    // the ordinary text color. For tests.
    QColor syntaxColorAt(size_t offset) const;

    // The text that change marks are measured against, normally the file as
    // committed (with '\n' line endings). No value: no marks.
    void setChangeBase(const std::optional<QString> &base);
    // For tests: the gutter mark that is drawn for a line.
    GutterMark gutterMarkFor(size_t line) const;

    // Replaces everything. Afterwards the text is unmodified, there is nothing
    // to undo and the caret is at the start.
    void setPlainText(const QString &text);
    QString toPlainText() const;

    bool isReadOnly() const { return m_readOnly; }
    void setReadOnly(bool readOnly);
    bool isModified() const { return m_session.buffer().isModified(); }
    void setModified(bool modified);

    // What one level of indentation is: a tab, or some spaces.
    void setIndentUnit(const QString &unit);
    QString indentUnit() const { return QString::fromStdString(m_session.indentUnit()); }
    // Tab belongs to the editor: it indents, and Shift+Tab takes a level off, instead of
    // moving the focus to the next widget.
    bool focusNextPrevChild(bool) override { return false; }
    void setTabWidth(int tabWidth);

    EditSession &session() { return m_session; }
    const EditSession &session() const { return m_session; }

    // Line and column of the primary caret, both from 0. A column counts UTF-16 units.
    struct CursorPosition {
        int line = 0;
        int column = 0;
        bool operator==(const CursorPosition &) const = default;
    };
    CursorPosition cursorPosition() const;
    void setCursorPosition(CursorPosition position);

    void undo();
    void redo();
    void cut();
    void copy() const override;
    void paste();
    // Whether anything is selected (not just carets).
    bool hasSelection() const;
    // The menu of the right mouse button (or the menu key). Public for tests.
    QMenu *createContextMenu();

    // ---- find and replace (see Editor for what each does) ----
    // Every match is marked in the text, found on a thread of its own.
    void setFindQuery(const QString &pattern, Editor::FindOptions options);
    Editor::FindStatus findStatus() const;
    bool findNext(bool includeCurrent = false);
    bool findPrevious();
    bool replaceCurrent(const QString &replacement);
    void replaceAll(const QString &replacement);
    // The whole text replaced by `text` (LF line ends) as one undoable edit.
    void replaceWholeText(const QString &text);

    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    Q_INVOKABLE QVariant inputMethodQuery(Qt::InputMethodQuery query, QVariant argument) const;

signals:
    void textChanged();
    void modifiedChanged(bool modified);
    void cursorPositionChanged();
    void findStatusChanged();
    void replaceFinished(int count);

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    template<class Command>
    void edit(Command &&command);
    void afterCommand(bool changed);
    void viewChangedSelection();
    void setClipboard(const EditSession::ClipboardText &text) const;
    void pasteText(const QString &text, bool lines);
    void noteChange(const TextChange &change);
    void commitPreedit();
    void highlightsReady();
    void wantHighlights();
    bool updateLanguage();
    void buildTheme();
    void submitChanges();
    void changesReady();
    void shiftMarks(size_t line, long delta);
    void submitIndentFolds();
    void indentFoldsReady();
    struct Surrounding {
        size_t start = 0; // byte offset of the text in the document
        QString text;     // part of the primary caret's line
        int cursor = 0;   // UTF-16 positions in text
        int anchor = 0;
    };
    Surrounding surrounding() const;

    // Find and replace.
    struct SearchInput {
        Rope text;
        QString pattern;
        Editor::FindOptions options;
        uint64_t version = 0;
    };
    struct SearchResult {
        uint64_t version = 0;
        std::shared_ptr<const std::vector<ByteRange>> matches;
        bool limited = false;
    };
    struct ReplaceInput {
        Rope text;
        QString pattern;
        Editor::FindOptions options;
        QString replacement;
        uint64_t revision = 0; // the buffer's revision the replacements are for
    };
    struct ReplaceResult {
        uint64_t revision = 0;
        std::vector<EditSession::RangeEdit> edits;
    };
    void scheduleSearch();
    void submitSearch();
    void searchReady();
    void replaceReady();
    void selectMatch(const ByteRange &match);
    bool searchFresh() const { return m_matches && !m_searchPending; }
    void refreshFindMarks();
    void updateBracketMatch();
    int currentMatchNumber() const;
    QString m_findPattern;
    search::Query m_query;
    Editor::FindOptions m_findOptions;
    std::unique_ptr<LatestWorker<SearchInput, SearchResult>> m_searchWorker;
    std::unique_ptr<LatestWorker<ReplaceInput, ReplaceResult>> m_replaceWorker;
    std::atomic<bool> m_searchPosted{false};
    std::atomic<bool> m_replacePosted{false};
    bool m_searchScheduled = false;
    bool m_searchPending = false; // a search for the current text is running
    uint64_t m_searchVersion = 0;
    uint64_t m_replaceRevision = 0; // 1 + the revision a running replace-all was asked for; 0: none running
    std::shared_ptr<const std::vector<ByteRange>> m_matches;
    bool m_matchesLimited = false;

    EditSession m_session;
    bool m_readOnly = false;
    bool m_syncing = false;       // we are the one changing the view's selections
    bool m_lastModified = false;
    size_t m_pendingLongest = 0;  // widest line touched by edits not yet shown

    // The exact width of the text, when edits touched a line too long to measure.
    struct WidthInput {
        Rope text;
        int tabWidth = 4;
        uint64_t version = 0;
    };
    struct WidthResult {
        uint64_t version = 0;
        size_t columns = 0;
    };
    void submitWidth();
    void widthReady();
    std::unique_ptr<LatestWorker<WidthInput, WidthResult>> m_widthWorker;
    std::atomic<bool> m_widthPosted{false};
    bool m_widthDirty = false; // the scroll width is an estimate
    uint64_t m_widthVersion = 0;
    int m_observer = 0;

    struct TokenStyle {
        QColor color;
        bool italic = false;
        bool bold = false;
    };
    std::array<TokenStyle, size_t(highlight::Token::Count)> m_theme;
    highlight::HighlightMap m_highlights;
    QString m_languageName;
    QString m_languageOverride;
    std::string indentOpeners() const;
    QString m_fileName;
    bool m_resetting = false;
    std::atomic<bool> m_highlightPosted{false};
    std::unique_ptr<highlight::SyntaxHighlighter> m_highlighter; // null without a language

    // Fold ranges by indentation, for text without a grammar.
    struct FoldInput {
        Rope text;
        int tabWidth = 4;
        uint64_t version = 0;
    };
    struct FoldResult {
        uint64_t version = 0;
        std::vector<FoldRange> ranges;
    };
    std::unique_ptr<LatestWorker<FoldInput, FoldResult>> m_foldWorker;
    std::atomic<bool> m_foldsPosted{false};
    uint64_t m_foldVersion = 0;

    // Git change marks.
    struct ChangeInput {
        Rope text;
        Rope base;
        uint64_t baseId = 0;
        uint64_t version = 0;
    };
    struct ChangeResult {
        uint64_t baseId = 0;
        uint64_t version = 0;
        std::vector<diff::ChangeMark> marks;
    };
    std::unique_ptr<LatestWorker<ChangeInput, ChangeResult>> m_changeWorker;
    std::atomic<bool> m_changesPosted{false};
    bool m_hasBase = false;
    Rope m_base;
    uint64_t m_baseId = 0;        // bumped when the base changes, so old results are dropped
    uint64_t m_changeVersion = 0; // bumped on every submit
    std::vector<diff::ChangeMark> m_runs;  // Added and Modified, sorted
    std::vector<size_t> m_deletions;       // lines that have removed lines above them, sorted
    size_t m_marksLineCount = 1;
    std::array<QColor, 3> m_markColors;    // added, modified, deleted
};
