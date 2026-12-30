#pragma once

#include "Editor.h"

#include <QPointer>
#include <QWidget>

class QLabel;
class QLineEdit;
class QToolButton;
class QPushButton;

// The Find and Find & Replace bar under the editor tabs. One bar for the
// window: it works on whichever editor is current (setEditor).
//
// - Typing marks every match in the editor and selects the first one from the
//   caret on, as you type. Enter / Shift+Enter (or F3 / Shift+F3, which also
//   work with the bar closed) go to the next / previous match.
// - Aa matches case, W matches whole words, .* reads the pattern as a regular
//   expression (and `\1` / `$1` in the replacement as its groups).
// - Esc closes the bar and gives the focus back to the editor.
class FindBar : public QWidget
{
    Q_OBJECT

public:
    explicit FindBar(QWidget *parent = nullptr);

    // The editor the bar works on, or null (no tab open).
    void setEditor(Editor *editor);

    // Shows the bar and focuses the pattern; `seed` (a selection) fills it when
    // not empty. openReplace also shows the replace row.
    void openFind(const QString &seed = {});
    void openReplace(const QString &seed = {});
    void closeBar();
    // Shows the bar with this pattern and options (without moving the focus) and
    // selects the match at the caret. For a match picked in Find in Files.
    void showMatch(const QString &pattern, Editor::FindOptions options);

    // F3 and Shift+F3: with the bar closed too, using the last pattern.
    void findNext();
    void findPrevious();

    QString pattern() const;
    Editor::FindOptions options() const;
    bool replaceRowVisible() const;

signals:
    void closed();

private:
    void open(const QString &seed, bool replace);
    void patternEdited();
    void optionsChanged();
    void applyQuery();
    void updateStatus();
    void replaceOne();
    void replaceEverything();
    void replaceFinished(int count);
    void saveOptions() const;
    void setFieldError(bool error);

    QPointer<Editor> m_editor;
    QLineEdit *m_pattern = nullptr;
    QLineEdit *m_replacement = nullptr;
    QToolButton *m_case = nullptr;
    QToolButton *m_word = nullptr;
    QToolButton *m_regex = nullptr;
    QToolButton *m_next = nullptr;
    QToolButton *m_previous = nullptr;
    QToolButton *m_close = nullptr;
    QLabel *m_status = nullptr;
    QWidget *m_replaceRow = nullptr;
    QPushButton *m_replaceButton = nullptr;
    QPushButton *m_replaceAllButton = nullptr;
    QString m_notice; // "Replaced 3 occurrences", until the next change
};
