#include "RebaseDialog.h"

#include <QComboBox>
#include <QPushButton>
#include <QTableWidget>
#include <QtTest>

namespace {

QList<GitCommit> commits(int n)
{
    QList<GitCommit> list;
    for (int i = 1; i <= n; ++i) {
        GitCommit c;
        c.hash = QString::number(i).repeated(40).left(40);
        c.subject = QStringLiteral("commit %1").arg(i);
        list << c;
    }
    return list;
}

} // namespace

class tst_RebaseDialog : public QObject
{
    Q_OBJECT

private slots:
    void leftAloneItIsAPlainRebase()
    {
        RebaseDialog dialog("topic", "main", commits(3), 0);
        QCOMPARE(dialog.rowCount(), 3);
        QVERIFY(dialog.isPlain());
        QVERIFY(dialog.rebaseButton()->isEnabled());
        QVERIFY(dialog.problemText().isEmpty());
        QVERIFY(dialog.windowTitle().contains("topic") && dialog.windowTitle().contains("main"));
        const auto steps = dialog.steps();
        QCOMPARE(steps.size(), 3);
        QCOMPARE(steps[0].subject, QString("commit 1")); // oldest first
        QVERIFY(steps[2].action == GitRebaseAction::Pick);
        QVERIFY(!dialog.noteText().contains("already on the remote"));
    }

    void anyChangeMakesItInteractive()
    {
        RebaseDialog dialog("topic", "main", commits(3), 0);
        dialog.setAction(1, GitRebaseAction::Drop);
        QVERIFY(!dialog.isPlain());
        dialog.setAction(1, GitRebaseAction::Pick);
        QVERIFY(dialog.isPlain()); // put back: plain again
        dialog.moveRow(0, +1);
        QVERIFY(!dialog.isPlain());
        QCOMPARE(dialog.rowSubject(0), QString("commit 2"));
        QCOMPARE(dialog.rowSubject(1), QString("commit 1"));
        dialog.moveRow(1, -1);
        QVERIFY(dialog.isPlain());
    }

    void movesStayInsideTheList()
    {
        RebaseDialog dialog("topic", "main", commits(3), 0);
        dialog.moveRow(0, -1);
        dialog.moveRow(2, +1);
        dialog.moveRow(7, -1);
        dialog.moveRow(-1, +1);
        QVERIFY(dialog.isPlain());
    }

    void theMoveButtonsFollowTheSelection()
    {
        RebaseDialog dialog("topic", "main", commits(3), 0);
        auto button = [&](const QString &text) {
            for (QPushButton *b : dialog.findChildren<QPushButton *>())
                if (b->text() == text)
                    return b;
            return static_cast<QPushButton *>(nullptr);
        };
        dialog.selectRow(0);
        QVERIFY(!button("Move Up")->isEnabled());
        QVERIFY(button("Move Down")->isEnabled());
        button("Move Down")->click();
        QCOMPARE(dialog.rowSubject(1), QString("commit 1"));
        QVERIFY(button("Move Up")->isEnabled());
        button("Move Down")->click();
        QVERIFY(!button("Move Down")->isEnabled()); // at the bottom
        QCOMPARE(dialog.rowSubject(2), QString("commit 1"));
    }

    void theComboBoxesChangeTheAction()
    {
        RebaseDialog dialog("topic", "main", commits(3), 0);
        dialog.show();
        auto *table = dialog.findChild<QTableWidget *>();
        auto *combo = qobject_cast<QComboBox *>(table->cellWidget(2, 0));
        QVERIFY(combo);
        combo->setCurrentIndex(combo->findText("Fixup"));
        emit combo->activated(combo->currentIndex());
        QVERIFY(dialog.steps()[2].action == GitRebaseAction::Fixup);
        QVERIFY(dialog.steps()[0].action == GitRebaseAction::Pick);
        QVERIFY(dialog.problemText().isEmpty());
        // The rows were rebuilt: the new combo shows the same.
        auto *again = qobject_cast<QComboBox *>(table->cellWidget(2, 0));
        QCOMPARE(again->currentText(), QString("Fixup"));
    }

    void aFirstCommitThatCannotFoldIntoAnythingIsRefused()
    {
        RebaseDialog dialog("topic", "main", commits(3), 0);
        dialog.setAction(0, GitRebaseAction::Squash);
        QVERIFY(!dialog.rebaseButton()->isEnabled());
        QVERIFY(dialog.problemText().contains("first commit"));
        dialog.setAction(0, GitRebaseAction::Fixup);
        QVERIFY(!dialog.rebaseButton()->isEnabled());
        // Dropping the first makes the second the first.
        dialog.setAction(0, GitRebaseAction::Drop);
        QVERIFY(dialog.rebaseButton()->isEnabled());
        dialog.setAction(1, GitRebaseAction::Squash);
        QVERIFY(!dialog.rebaseButton()->isEnabled());
        dialog.moveRow(1, +1); // commit 3 (a pick) is now above the squash, so it has something to fold into
        QCOMPARE(dialog.rowSubject(1), QString("commit 3"));
        QVERIFY(dialog.rebaseButton()->isEnabled());
        QVERIFY(dialog.problemText().isEmpty());
    }

    void droppingEverythingIsRefused()
    {
        RebaseDialog dialog("topic", "main", commits(2), 0);
        dialog.setAction(0, GitRebaseAction::Drop);
        dialog.setAction(1, GitRebaseAction::Drop);
        QVERIFY(!dialog.rebaseButton()->isEnabled());
        QVERIFY(dialog.problemText().contains("dropped"));
        dialog.setAction(1, GitRebaseAction::Pick);
        QVERIFY(dialog.rebaseButton()->isEnabled());
        QVERIFY(dialog.problemText().isEmpty());
    }

    void warnsAboutCommitsThatAreAlreadyPushed()
    {
        RebaseDialog dialog("topic", "main", commits(3), 2);
        QVERIFY(dialog.noteText().contains("At least 2 of these commits are already on the remote"));
        QVERIFY(dialog.noteText().contains("force push"));
    }

    void nothingToReplayStillAllowsAFastForward()
    {
        RebaseDialog dialog("topic", "main", {}, 0);
        QCOMPARE(dialog.rowCount(), 0);
        QVERIFY(dialog.isPlain());
        QVERIFY(dialog.rebaseButton()->isEnabled());
        QVERIFY(dialog.problemText().isEmpty());
        QVERIFY(dialog.noteText().contains("no commits to replay"));
        dialog.moveRow(0, +1); // no rows: harmless
    }

    void acceptingAndCancelling()
    {
        RebaseDialog dialog("topic", "main", commits(1), 0);
        dialog.show();
        QSignalSpy accepted(&dialog, &QDialog::accepted);
        dialog.rebaseButton()->click();
        QCOMPARE(accepted.count(), 1);
        RebaseDialog other("topic", "main", commits(1), 0);
        other.show();
        QSignalSpy rejected(&other, &QDialog::rejected);
        other.reject();
        QCOMPARE(rejected.count(), 1);
    }
};

QTEST_MAIN(tst_RebaseDialog)
#include "tst_RebaseDialog.moc"
