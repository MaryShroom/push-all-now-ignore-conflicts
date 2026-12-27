#pragma once

#include "Editor.h"

class EditView;

// Editor on top of EditView, the custom widget of Stage 1.5 (multi-cursor,
// input methods, no QTextDocument). Not the default yet: see createEditor().
class ViewEditor : public Editor
{
    Q_OBJECT

public:
    ViewEditor();

    QWidget *widget() const override;
    void setText(const QString &text) override;
    void setFileName(const QString &fileName) override;
    void setChangeBase(const std::optional<QString> &base) override;
    bool setWordWrap(bool on) override;
    QString text() const override;
    bool isModified() const override;
    void setModified(bool modified) override;
    bool isReadOnly() const override;
    void setReadOnly(bool readOnly) override;
    CursorPosition cursorPosition() const override;
    void setCursorPosition(CursorPosition position) override;

private:
    EditView *m_view = nullptr;
};
