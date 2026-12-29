#include "ViewEditor.h"

#include "EditView.h"

ViewEditor::ViewEditor()
{
    m_view = new EditView;
    attachTo(m_view);

    connect(m_view, &EditView::modifiedChanged, this, &Editor::modifiedChanged);
    connect(m_view, &EditView::cursorPositionChanged, this, &Editor::cursorPositionChanged);
}

QWidget *ViewEditor::widget() const
{
    return m_view;
}

void ViewEditor::setText(const QString &text)
{
    m_view->setPlainText(text);
}

void ViewEditor::setChangeBase(const std::optional<QString> &base)
{
    m_view->setChangeBase(base);
}

bool ViewEditor::setWordWrap(bool on)
{
    return m_view->setWordWrap(on) && m_view->wordWrap() == on;
}

void ViewEditor::setFileName(const QString &fileName)
{
    m_view->setFileName(fileName);
}

QString ViewEditor::text() const
{
    return m_view->toPlainText();
}

bool ViewEditor::isModified() const
{
    return m_view->isModified();
}

void ViewEditor::setModified(bool modified)
{
    m_view->setModified(modified);
}

bool ViewEditor::isReadOnly() const
{
    return m_view->isReadOnly();
}

void ViewEditor::setReadOnly(bool readOnly)
{
    m_view->setReadOnly(readOnly);
}

Editor::CursorPosition ViewEditor::cursorPosition() const
{
    const EditView::CursorPosition position = m_view->cursorPosition();
    return {position.line, position.column};
}

void ViewEditor::setCursorPosition(CursorPosition position)
{
    m_view->setCursorPosition({position.line, position.column});
}

Editor *createEditor()
{
    return new ViewEditor;
}
