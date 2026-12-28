#pragma once

#include "git/GitTypes.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;

// Asks how to merge: with a merge commit or not, and under what message.
class MergeOptionsDialog : public QDialog
{
    Q_OBJECT

public:
    MergeOptionsDialog(const QString &branch, const QString &into, QWidget *parent = nullptr);

    GitMergeMode mode() const;
    QString message() const; // empty: git's own "Merge branch ..." message

private:
    class QComboBox *m_mode = nullptr;
    QLineEdit *m_message = nullptr;
};

// The list of branches, and what you can do with them: switch, create, merge,
// delete. It runs nothing itself. It reports the choice through a signal and
// closes, and the window carries it out.
class BranchDialog : public QDialog
{
    Q_OBJECT

public:
    explicit BranchDialog(const QList<GitBranch> &branches, QWidget *parent = nullptr);

    // For tests.
    QString selectedName() const;
    bool select(const QString &name);
    void setFilter(const QString &text);
    int visibleBranchCount() const;
    QString rowText(const QString &branch) const; // the list line of a branch
    QString detailsText() const;
    QPushButton *rebaseButton() const { return m_rebase; }
    QString createProblem() const; // why the typed new name is not usable, or empty

signals:
    // Switch to an existing local branch.
    void switchRequested(const QString &name);
    // Make a branch at startPoint (empty: where HEAD is). Also used to switch to
    // a remote branch for the first time: it gets a local branch that tracks it.
    void createRequested(const QString &name, const QString &startPoint, bool switchAfter);
    void mergeRequested(const QString &branch, GitMergeMode mode, const QString &message);
    void rebaseRequested(const QString &onto); // rebase the current branch onto this one
    void deleteRequested(const QString &name);

private:
    const GitBranch *selected() const;
    void populate();
    void updateButtons();
    void doSwitch();
    void doMerge();
    void doRebase();
    void doDelete();
    void doCreate();
    QString localNameFor(const GitBranch &branch) const;
    bool localExists(const QString &name) const;

    QList<GitBranch> m_branches;
    QString m_current; // empty when HEAD is detached

    QLineEdit *m_filter = nullptr;
    QListWidget *m_list = nullptr;
    QLabel *m_details = nullptr;
    QPushButton *m_switch = nullptr;
    QPushButton *m_merge = nullptr;
    QPushButton *m_rebase = nullptr;
    QPushButton *m_delete = nullptr;
    QLineEdit *m_newName = nullptr;
    QLabel *m_newFrom = nullptr;
    QLabel *m_newProblem = nullptr;
    QCheckBox *m_switchAfter = nullptr;
    QPushButton *m_create = nullptr;
};
