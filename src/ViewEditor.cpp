#include "ViewEditor.h"

#include "EditView.h"

ViewEditor::ViewEditor()
{
    m_view = new EditView;
    attachTo(m_view);

    connect(m_view, &EditView::textChanged, this, &Editor::textChanged);
    connect(m_view, &EditView::modifiedChanged, this, &Editor::modifiedChanged);
    connect(m_view, &EditView::cursorPositionChanged, this, &Editor::cursorPositionChanged);
    connect(m_view, &EditView::findStatusChanged, this, &Editor::findStatusChanged);
    connect(m_view, &EditView::replaceFinished, this, &Editor::replaceFinished);
}

void ViewEditor::replaceAllText(const QString &text)
{
    m_view->replaceWholeText(text);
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

QString ViewEditor::language() const { return m_view->languageName(); }
QString ViewEditor::detectedLanguage() const { return m_view->detectedLanguage(); }
QString ViewEditor::languageOverride() const { return m_view->languageOverride(); }
void ViewEditor::setLanguageOverride(const QString &name) { m_view->setLanguageOverride(name); }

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

QString ViewEditor::selectedText() const
{
    return m_view->selectedText();
}

void ViewEditor::setFindQuery(const QString &pattern, FindOptions options)
{
    m_view->setFindQuery(pattern, options);
}

Editor::FindStatus ViewEditor::findStatus() const
{
    return m_view->findStatus();
}

bool ViewEditor::findNext(bool includeCurrent)
{
    return m_view->findNext(includeCurrent);
}

bool ViewEditor::findPrevious()
{
    return m_view->findPrevious();
}

bool ViewEditor::replaceCurrent(const QString &replacement)
{
    return m_view->replaceCurrent(replacement);
}

void ViewEditor::replaceAll(const QString &replacement)
{
    m_view->replaceAll(replacement);
}

Editor *createEditor()
{
    return new ViewEditor;
}
