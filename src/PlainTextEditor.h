#pragma once

#include "Editor.h"

class CodeEditor;

// Editor on top of CodeEditor, which is a QPlainTextEdit.
class PlainTextEditor : public Editor
{
    Q_OBJECT

public:
    PlainTextEditor();

    QWidget *widget() const override;
    void setText(const QString &text) override;
    QString text() const override;
    bool isModified() const override;
    void setModified(bool modified) override;
    bool isReadOnly() const override;
    void setReadOnly(bool readOnly) override;
    CursorPosition cursorPosition() const override;
    void setCursorPosition(CursorPosition position) override;

private:
    CodeEditor *m_view = nullptr;
};
