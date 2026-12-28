#pragma once

#include "git/GitTypes.h"

#include <QDialog>

class QLabel;
class QPushButton;
class QTableWidget;

// Plans a rebase: which commits move onto the other branch, in what order, and
// what happens to each (keep, drop, squash or fixup into the one before). Left
// as it is, the plan is a plain rebase.
class RebaseDialog : public QDialog
{
    Q_OBJECT

public:
    // `commits` are the ones that will be replayed, oldest first.
    // `pushed`: how many of them are known to be on the remote already.
    RebaseDialog(const QString &branch, const QString &onto, const QList<GitCommit> &commits, int pushed,
                 QWidget *parent = nullptr);

    QList<GitRebaseStep> steps() const;
    // The plan is every commit, in order, kept. Then no todo list is needed.
    bool isPlain() const;

    // For tests.
    int rowCount() const { return int(m_steps.size()); }
    void setAction(int row, GitRebaseAction action);
    void moveRow(int row, int delta); // -1 up, +1 down
    void selectRow(int row);
    QString problemText() const; // why Rebase is disabled, or empty
    QString noteText() const;
    QString rowSubject(int row) const;
    QPushButton *rebaseButton() const { return m_rebase; }

private:
    void rebuild();
    void validate();

    QList<GitRebaseStep> m_steps;
    QList<GitRebaseStep> m_original;
    QTableWidget *m_table = nullptr;
    QLabel *m_note = nullptr;
    QLabel *m_problem = nullptr;
    QPushButton *m_up = nullptr;
    QPushButton *m_down = nullptr;
    QPushButton *m_rebase = nullptr;
};
