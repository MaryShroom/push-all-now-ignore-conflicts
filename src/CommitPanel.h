#pragma once

#include <QString>
#include <QWidget>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QToolButton;

// The commit box under the status list: a message, an Amend switch, and a
// Commit button, plus a place to show what git printed (hook output, errors).
//
// It does not run git. It asks through its signals and is told what happened,
// so the window decides how the work is done.
class CommitPanel : public QWidget
{
    Q_OBJECT

public:
    explicit CommitPanel(QWidget *parent = nullptr);

    // From each status refresh. `canAmend` is false before the first commit.
    // `amendsPublished` warns that the last commit is already on the upstream.
    // `merging`: a merge is waiting to be finished. Committing concludes it, even
    // with nothing staged, and amending is not possible.
    void setState(int stagedFiles, bool canAmend, bool amendsPublished, int conflicts, bool merging = false);

    // Disables everything while git works.
    void setBusy(bool busy);
    bool isBusy() const { return m_busy; }

    QString message() const;
    void setMessage(const QString &text);
    bool amend() const;

    // The message of the commit being amended, answering lastMessageRequested().
    void setAmendMessage(const QString &text);
    // The message git prepared for the merge, answering mergeMessageRequested().
    void setMergeMessage(const QString &text);

    // Shows what git printed. `success` picks the heading and the color.
    void showResult(bool success, const QString &heading, const QString &details);
    void hideResult();
    QString resultText() const;
    bool resultVisible() const;

    // After a commit went through: empty box, Amend off.
    void clearAfterCommit();

    bool canCommit() const;

signals:
    void commitRequested(const QString &message, bool amend);
    // Amend was switched on with an empty box: send the last message back
    // through setAmendMessage().
    void lastMessageRequested();
    // A merge just began and the box is empty: send git's merge message back
    // through setMergeMessage().
    void mergeMessageRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void onAmendToggled(bool on);
    void update();
    void submit();

    QPlainTextEdit *m_text = nullptr;
    QCheckBox *m_amend = nullptr;
    QPushButton *m_commit = nullptr;
    QLabel *m_info = nullptr;
    QLabel *m_resultHeading = nullptr;
    QToolButton *m_resultHide = nullptr;
    QPlainTextEdit *m_result = nullptr;

    int m_staged = 0;
    int m_conflicts = 0;
    bool m_canAmend = false;
    bool m_amendsPublished = false;
    bool m_merging = false;
    bool m_busy = false;
    QString m_draft;         // what was typed before Amend filled the box
    QString m_loadedMessage; // the last commit's message, while it is in the box
    QString m_mergeLoaded;   // the merge message, while it is in the box
};
