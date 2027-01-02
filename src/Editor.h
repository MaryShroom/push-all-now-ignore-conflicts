#pragma once

#include <QObject>
#include <optional>
#include <QString>

class QWidget;

// What the rest of the app needs from a text editor, and nothing more. Today
// one implementation sits behind it (a QPlainTextEdit). The custom editor of
// Stage 1.5 can replace it without MainWindow noticing.
//
// - An Editor belongs to its widget: deleting widget() deletes the Editor.
//   Put widget() in a layout or tab, and find the Editor again with
//   fromWidget().
// - Text is plain text with '\n' between lines. Line endings and the BOM are
//   the file's business, not the editor's.
class Editor : public QObject
{
    Q_OBJECT

public:
    // Line and column, both counted from 0. A column counts UTF-16 units, which
    // is what Qt strings and most language tools use.
    struct CursorPosition {
        int line = 0;
        int column = 0;
        bool operator==(const CursorPosition &) const = default;
    };

    // Find and replace. An editor that cannot search ignores all of this.
    struct FindOptions {
        bool matchCase = false;
        bool wholeWord = false;
        bool regex = false;
        bool operator==(const FindOptions &) const = default;
    };
    struct FindStatus {
        bool hasQuery = false;   // a pattern is set
        bool valid = true;       // false: a regular expression that does not compile
        QString error;           // why, when it does not
        size_t total = 0;        // matches found so far (see limited)
        bool limited = false;    // there are more than `total`
        int current = 0;         // 1-based number of the match that is selected, 0 if none
        bool searching = false;  // the count is still being worked out
    };

    ~Editor() override;

    virtual QWidget *widget() const = 0;

    // Replaces everything. Afterwards the text is unmodified, there is nothing
    // to undo and the cursor is at the start.
    virtual void setText(const QString &text) = 0;
    // Makes `text` the text as an edit of what is shown now, so the editor counts as
    // modified (and undo goes back to what was shown). How unsaved text comes back.
    virtual void replaceAllText(const QString &text) = 0;
    // The text exactly as set plus any edits. Anything that was set must come
    // back unchanged, or saving could corrupt a file: callers compare the two
    // and make the editor read-only when they differ.
    virtual QString text() const = 0;

    // The file the text belongs to, by name ("main.cpp"), for editors that
    // color syntax. Call it after opening; it does nothing by default.
    virtual void setFileName(const QString &fileName) { Q_UNUSED(fileName); }

    // Choosing the language by hand, for editors that color syntax. The name is
    // one of language names ("cpp"), plainTextLanguage() for none, or empty to go
    // by the file name again. language() is what is in use ("" for none) and
    // detectedLanguage() what the file name alone would give. Nothing by default.
    virtual bool canChooseLanguage() const { return false; }
    virtual QString language() const { return {}; }
    virtual QString detectedLanguage() const { return {}; }
    virtual QString languageOverride() const { return {}; }
    virtual void setLanguageOverride(const QString &name) { Q_UNUSED(name); }
    static QString plainTextLanguage() { return QStringLiteral("none"); }

    // The text of the file as committed, for editors that mark changed lines in
    // the gutter. No value: no marks. Does nothing by default.
    virtual void setChangeBase(const std::optional<QString> &base) { Q_UNUSED(base); }

    // Soft wrap: long lines continue on the next row instead of scrolling
    // sideways. Returns whether the editor wraps now; an editor that cannot (the
    // default), or a document that is too large to, returns false.
    virtual bool setWordWrap(bool on) { Q_UNUSED(on); return false; }

    // Whether the text differs from what was last marked saved. Editing sets
    // it, setModified(false) is how a save clears it, and undoing back to the
    // saved text clears it too.
    virtual bool isModified() const = 0;
    virtual void setModified(bool modified) = 0;

    virtual bool isReadOnly() const = 0;
    virtual void setReadOnly(bool readOnly) = 0;

    virtual CursorPosition cursorPosition() const = 0;
    // Moves the cursor and scrolls it into view. Out-of-range values are clamped.
    virtual void setCursorPosition(CursorPosition position) = 0;

    // The selected text (several selections joined with a line break).
    virtual QString selectedText() const { return {}; }

    // Sets what to look for and starts marking every match in the text. An
    // empty pattern clears the marks. Counting happens on a thread of its own;
    // findStatusChanged() says when there is news.
    virtual void setFindQuery(const QString &pattern, FindOptions options) { Q_UNUSED(pattern); Q_UNUSED(options); }
    virtual FindStatus findStatus() const { return {}; }
    // Selects the next / previous match, going round at the end. With
    // `includeCurrent` a match that is already selected counts, so typing more of
    // a pattern keeps the match. False when nothing matches.
    virtual bool findNext(bool includeCurrent = false) { Q_UNUSED(includeCurrent); return false; }
    virtual bool findPrevious() { return false; }
    // Replaces the selected match (if the selection is one) and selects the next.
    virtual bool replaceCurrent(const QString &replacement) { Q_UNUSED(replacement); return false; }
    // Replaces every match as one undo step. Works on a thread of its own;
    // replaceFinished() gives the count, or -1 when it could not be done (the
    // text changed meanwhile, the pattern is not valid, or the editor is read-only).
    virtual void replaceAll(const QString &replacement) { Q_UNUSED(replacement); emit replaceFinished(-1); }

    // The Editor that owns this widget, or null.
    static Editor *fromWidget(QWidget *widget);

signals:
    void textChanged();
    void modifiedChanged(bool modified);
    void cursorPositionChanged();
    void findStatusChanged();
    void replaceFinished(int count);

protected:
    Editor() = default;
    // Call this once from the constructor with the widget being exposed.
    void attachTo(QWidget *view);
};

// The one place that picks which implementation the app uses.
Editor *createEditor();
