#pragma once

#include "git/GitTypes.h"

#include <QSet>
#include <QWidget>

#include <optional>

class QAction;
class QLabel;
class QPushButton;
class QMenu;
class QToolButton;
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

    // While a fetch, pull or push runs, `what` is shown ("Fetching...") with a
    // Cancel button and the other buttons are off. An empty text ends it.
    void setBusy(const QString &what);

    // The remotes chosen last time for "push to several". With two or more the
    // Push menu offers them in one click.
    void setQuickPushRemotes(const QStringList &remotes);

signals:
    // The user picked a file to look at.
    void diffRequested(const GitDiffTarget &target);
    // The user picked a file with a merge conflict: it opens in its own view.
    void conflictRequested(const QString &path);
    // "Use Current" or "Use Incoming" in the context menu: take that side of
    // each file whole and stage it.
    void takeSideRequested(const QStringList &paths, bool ours);

    // What the buttons and the context menu ask for. Paths are relative to the
    // repository. Unstaging a rename lists both of its paths.
    void stageRequested(const QStringList &paths);
    void unstageRequested(const QStringList &paths);
    // Tracked files get their changes thrown away. Untracked files get deleted.
    void discardRequested(const QStringList &trackedPaths, const QStringList &untrackedPaths);

    // The branch name was clicked.
    void branchesRequested();
    // The remote buttons. Push with lease overwrites the remote branch (the
    // menu entry): the window asks first.
    void fetchRequested();
    void pullRequested();
    void pushRequested(bool forceWithLease);
    // "Push to remotes...": choose several remotes to send this branch to.
    void pushToRemotesRequested();
    // The one-click entry for the remembered set.
    void pushToRememberedRequested();
    // The entries of the menu next to Fetch: the remotes and the tags.
    void remotesRequested();
    void tagsRequested();
    void cancelRemoteRequested();
    // "Abort merge" was clicked while a merge waits to be finished.
    void abortMergeRequested();
    // The buttons of the banner shown while a rebase waits.
    void continueRebaseRequested();
    void skipRebaseRequested();
    void abortRebaseRequested();

private:
    enum Group { Conflicts, Staged, Unstaged, Untracked, GroupCount };

    struct Selection {
        QStringList stage;
        QStringList unstage;
        QStringList discardTracked;
        QStringList discardUntracked;
        bool canDiscard() const { return !discardTracked.isEmpty() || !discardUntracked.isEmpty(); }
    };
    Selection selection() const; // the selected rows, group headings standing for all their rows
    QStringList selectedConflicts() const;
    void updateButtons();
    void showContextMenu(const QPoint &point);
    void emitTarget(const QTreeWidgetItem *item);
    void rebuild(const GitStatus &status);
    void showList(bool list);
    void updateSync();
    static QString branchText(const GitBranchInfo &branch);

    QPushButton *m_branch = nullptr; // shows the branch, opens the branch list
    QWidget *m_mergeBanner = nullptr;
    QLabel *m_mergeText = nullptr;
    QWidget *m_rebaseBanner = nullptr;
    QLabel *m_rebaseText = nullptr;
    QPushButton *m_rebaseContinue = nullptr;
    QLabel *m_message = nullptr;
    QTreeWidget *m_tree = nullptr;
    QWidget *m_sync = nullptr; // Fetch, Pull, Push
    QToolButton *m_fetchButton = nullptr;
    QAction *m_manageRemotes = nullptr;
    QAction *m_manageTags = nullptr;
    QToolButton *m_pullButton = nullptr;
    QToolButton *m_pushButton = nullptr;
    QAction *m_forcePush = nullptr;
    QAction *m_pushToRemotes = nullptr;
    QAction *m_pushRemembered = nullptr;
    QStringList m_quickRemotes;
    QWidget *m_busyRow = nullptr; // the running operation and its Cancel button
    QPushButton *m_cancelRemote = nullptr;
    QLabel *m_busyText = nullptr;
    QString m_busy;
    QWidget *m_buttons = nullptr;
    QToolButton *m_stageButton = nullptr;
    QToolButton *m_unstageButton = nullptr;
    QToolButton *m_discardButton = nullptr;
    QSet<int> m_collapsed;
    bool m_rebuilding = false;
    std::optional<GitStatus> m_shown;
};
