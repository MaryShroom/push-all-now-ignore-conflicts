#pragma once

#include "Editor.h"

class EditView;

// Editor on top of EditView, the custom widget of Stage 1.5 (multi-cursor,
// input methods, no QTextDocument). The only implementation of Editor.
class ViewEditor : public Editor
{
    Q_OBJECT

public:
    ViewEditor();

    QWidget *widget() const override;
    void setText(const QString &text) override;
    void replaceAllText(const QString &text) override;
    void setFileName(const QString &fileName) override;
    bool canChooseLanguage() const override { return true; }
    QString language() const override;
    QString detectedLanguage() const override;
    QString languageOverride() const override;
    void setLanguageOverride(const QString &name) override;
    void setChangeBase(const std::optional<QString> &base) override;
    bool setWordWrap(bool on) override;
    QString text() const override;
    bool isModified() const override;
    void setModified(bool modified) override;
    bool isReadOnly() const override;
    void setReadOnly(bool readOnly) override;
    CursorPosition cursorPosition() const override;
    void setCursorPosition(CursorPosition position) override;
    QString selectedText() const override;
    void setFindQuery(const QString &pattern, FindOptions options) override;
    FindStatus findStatus() const override;
    bool findNext(bool includeCurrent) override;
    bool findPrevious() override;
    bool replaceCurrent(const QString &replacement) override;
    void replaceAll(const QString &replacement) override;

private:
    EditView *m_view = nullptr;
};
