#pragma once

#include "git/GitTypes.h"

#include <QSet>
#include <QWidget>

#include <optional>

class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

// Shows a repository's branch and its changes in groups: conflicts, staged,
// unstaged and untracked. It only displays what it is given.
class GitPanel : public QWidget
{
    Q_OBJECT

public:
    explicit GitPanel(QWidget *parent = nullptr);

    // Replaces the list with a message such as "Not a git repository".
    void showMessage(const QString &text);
    void showStatus(const GitStatus &status);

signals:
    // The user picked a file to look at.
    void diffRequested(const GitDiffTarget &target);

private:
    enum Group { Conflicts, Staged, Unstaged, Untracked, GroupCount };

    void emitTarget(const QTreeWidgetItem *item);
    void rebuild(const GitStatus &status);
    void showList(bool list);
    static QString branchText(const GitBranchInfo &branch);

    QLabel *m_branch = nullptr;
    QLabel *m_message = nullptr;
    QTreeWidget *m_tree = nullptr;
    QSet<int> m_collapsed;
    bool m_rebuilding = false;
    std::optional<GitStatus> m_shown;
};
