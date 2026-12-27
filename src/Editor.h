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

    ~Editor() override;

    virtual QWidget *widget() const = 0;

    // Replaces everything. Afterwards the text is unmodified, there is nothing
    // to undo and the cursor is at the start.
    virtual void setText(const QString &text) = 0;
    // The text exactly as set plus any edits. Anything that was set must come
    // back unchanged, or saving could corrupt a file: callers compare the two
    // and make the editor read-only when they differ.
    virtual QString text() const = 0;

    // The file the text belongs to, by name ("main.cpp"), for editors that
    // color syntax. Call it after opening; it does nothing by default.
    virtual void setFileName(const QString &fileName) { Q_UNUSED(fileName); }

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

    // The Editor that owns this widget, or null.
    static Editor *fromWidget(QWidget *widget);

signals:
    void modifiedChanged(bool modified);
    void cursorPositionChanged();

protected:
    Editor() = default;
    // Call this once from the constructor with the widget being exposed.
    void attachTo(QWidget *view);
};

// The one place that picks which implementation the app uses.
Editor *createEditor();
