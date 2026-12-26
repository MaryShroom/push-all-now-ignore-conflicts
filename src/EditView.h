#pragma once

#include "EditSession.h"
#include "HighlightMap.h"
#include "TextView.h"

#include <QInputMethodEvent>
#include <array>
#include <atomic>
#include <memory>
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
// - Input methods (Chinese, Japanese, Korean, compose keys, emoji pickers). Text
//   being composed is drawn at the primary caret and is not in the document
//   until it is committed; a commit is typed at every caret. A click, a cursor
//   key or any other change commits what is being composed first.
namespace highlight {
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
    // The color the text at `offset` is drawn in, or an invalid color for
    // the ordinary text color. For tests.
    QColor syntaxColorAt(size_t offset) const;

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

    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    Q_INVOKABLE QVariant inputMethodQuery(Qt::InputMethodQuery query, QVariant argument) const;

signals:
    void textChanged();
    void modifiedChanged(bool modified);
    void cursorPositionChanged();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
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
    void buildTheme();
    struct Surrounding {
        size_t start = 0; // byte offset of the text in the document
        QString text;     // part of the primary caret's line
        int cursor = 0;   // UTF-16 positions in text
        int anchor = 0;
    };
    Surrounding surrounding() const;

    EditSession m_session;
    bool m_readOnly = false;
    bool m_syncing = false;       // we are the one changing the view's selections
    bool m_lastModified = false;
    size_t m_pendingLongest = 0;  // widest line touched by edits not yet shown
    int m_observer = 0;

    struct TokenStyle {
        QColor color;
        bool italic = false;
    };
    std::array<TokenStyle, size_t(highlight::Token::Count)> m_theme;
    highlight::HighlightMap m_highlights;
    QString m_languageName;
    bool m_resetting = false;
    std::atomic<bool> m_highlightPosted{false};
    std::unique_ptr<highlight::SyntaxHighlighter> m_highlighter; // null without a language
};
