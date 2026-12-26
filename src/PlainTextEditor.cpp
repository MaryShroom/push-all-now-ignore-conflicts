#include "PlainTextEditor.h"

#include "CodeEditor.h"
#include "ViewEditor.h"

#include <QProcessEnvironment>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

#include <algorithm>

PlainTextEditor::PlainTextEditor()
{
    m_view = new CodeEditor;
    attachTo(m_view);

    connect(m_view->document(), &QTextDocument::modificationChanged, this,
            &Editor::modifiedChanged);
    connect(m_view, &QPlainTextEdit::cursorPositionChanged, this, &Editor::cursorPositionChanged);
}

QWidget *PlainTextEditor::widget() const
{
    return m_view;
}

void PlainTextEditor::setText(const QString &text)
{
    m_view->setPlainText(text); // also drops the undo history and moves the cursor to the start
    m_view->document()->setModified(false);
}

// Rebuilds the text block by block. Unlike QTextDocument::toPlainText() this
// keeps non-breaking spaces as they are.
QString PlainTextEditor::text() const
{
    const QTextDocument *doc = m_view->document();
    QString out;
    out.reserve(static_cast<qsizetype>(doc->characterCount()));
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        if (block != doc->begin())
            out += QLatin1Char('\n');
        out += block.text();
    }
    return out;
}

bool PlainTextEditor::isModified() const
{
    return m_view->document()->isModified();
}

void PlainTextEditor::setModified(bool modified)
{
    m_view->document()->setModified(modified);
}

bool PlainTextEditor::isReadOnly() const
{
    return m_view->isReadOnly();
}

void PlainTextEditor::setReadOnly(bool readOnly)
{
    m_view->setReadOnly(readOnly);
}

Editor::CursorPosition PlainTextEditor::cursorPosition() const
{
    const QTextCursor cursor = m_view->textCursor();
    return {cursor.blockNumber(), cursor.positionInBlock()};
}

void PlainTextEditor::setCursorPosition(CursorPosition position)
{
    QTextDocument *doc = m_view->document();
    const int line = std::clamp(position.line, 0, doc->blockCount() - 1);
    const QTextBlock block = doc->findBlockByNumber(line);
    const int column = std::clamp(position.column, 0, block.length() - 1); // length() counts the separator

    QTextCursor cursor(doc);
    cursor.setPosition(block.position() + column);
    m_view->setTextCursor(cursor);
    m_view->ensureCursorVisible();
}

Editor *createEditor()
{
    // The custom editor (EditView) is the editor. The old one, QPlainTextEdit
    // underneath, stays for now as a way out: start with PANIC_EDITOR=plain.
    if (qEnvironmentVariable("PANIC_EDITOR") != QLatin1String("plain"))
        return new ViewEditor;
    return new PlainTextEditor;
}
