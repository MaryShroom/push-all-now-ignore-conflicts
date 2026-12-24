#include "CommitPanel.h"

#include <QCheckBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>

class tst_CommitPanel : public QObject
{
    Q_OBJECT

    static QPushButton *commitButton(CommitPanel &panel)
    {
        for (auto *b : panel.findChildren<QPushButton *>()) {
            if (b->text() == "Commit" || b->text() == "Amend")
                return b;
        }
        return nullptr;
    }
    static QPlainTextEdit *messageBox(CommitPanel &panel)
    {
        for (auto *e : panel.findChildren<QPlainTextEdit *>()) {
            if (!e->isReadOnly())
                return e;
        }
        return nullptr;
    }
    static QCheckBox *amendBox(CommitPanel &panel) { return panel.findChild<QCheckBox *>(); }

private slots:
    void commitNeedsStagedFilesAndAMessage()
    {
        CommitPanel panel;
        panel.show();
        auto *button = commitButton(panel);
        QVERIFY(button);
        QVERIFY(!button->isEnabled());

        panel.setState(2, true, false, 0);
        QVERIFY(!button->isEnabled()); // files, but no message

        panel.setMessage("a message");
        QVERIFY(button->isEnabled());

        panel.setMessage("   \n  ");
        QVERIFY(!button->isEnabled()); // only whitespace

        panel.setMessage("a message");
        panel.setState(0, true, false, 0);
        QVERIFY(!button->isEnabled()); // a message, but nothing staged
    }

    void commitSendsTheMessage()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(1, true, false, 0);
        panel.setMessage("subject\n\nbody");
        QSignalSpy spy(&panel, &CommitPanel::commitRequested);
        commitButton(panel)->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), QString("subject\n\nbody"));
        QCOMPARE(spy.at(0).at(1).toBool(), false);
    }

    void controlEnterCommitsAndPlainEnterDoesNot()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(1, true, false, 0);
        panel.setMessage("msg");
        QSignalSpy spy(&panel, &CommitPanel::commitRequested);
        auto *box = messageBox(panel);
        box->setFocus();
        QTest::keyClick(box, Qt::Key_Return);
        QCOMPARE(spy.count(), 0);
        QVERIFY(box->toPlainText().contains('\n')); // a newline was typed
        panel.setMessage("msg");
        QTest::keyClick(box, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), QString("msg"));
    }

    void controlEnterDoesNothingWhenCommitIsNotPossible()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(0, true, false, 0);
        panel.setMessage("msg");
        QSignalSpy spy(&panel, &CommitPanel::commitRequested);
        QTest::keyClick(messageBox(panel), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(spy.count(), 0);
    }

    void busyDisablesEverything()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(1, true, false, 0);
        panel.setMessage("msg");
        panel.setBusy(true);
        QVERIFY(!commitButton(panel)->isEnabled());
        QVERIFY(!messageBox(panel)->isEnabled());
        QVERIFY(!amendBox(panel)->isEnabled());
        QSignalSpy spy(&panel, &CommitPanel::commitRequested);
        QTest::keyClick(messageBox(panel), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(spy.count(), 0);
        panel.setBusy(false);
        QVERIFY(commitButton(panel)->isEnabled());
    }

    void amendIsUnavailableBeforeTheFirstCommit()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(1, false, false, 0);
        QVERIFY(!amendBox(panel)->isEnabled());
        panel.setState(1, true, false, 0);
        QVERIFY(amendBox(panel)->isEnabled());
    }

    void amendWithAnEmptyBoxLoadsTheLastMessage()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(0, true, false, 0);
        QSignalSpy spy(&panel, &CommitPanel::lastMessageRequested);
        amendBox(panel)->setChecked(true);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(commitButton(panel)->text(), QString("Amend"));
        QVERIFY(!commitButton(panel)->isEnabled()); // no message yet

        panel.setAmendMessage("old subject\n\nold body");
        QCOMPARE(panel.message(), QString("old subject\n\nold body"));
        QVERIFY(commitButton(panel)->isEnabled()); // amend works with nothing staged

        QSignalSpy commit(&panel, &CommitPanel::commitRequested);
        commitButton(panel)->click();
        QCOMPARE(commit.at(0).at(1).toBool(), true);
    }

    void unticklingAmendGivesBackTheDraftOnlyIfTheMessageWasNotEdited()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(1, true, false, 0);
        amendBox(panel)->setChecked(true);
        panel.setAmendMessage("old");
        amendBox(panel)->setChecked(false);
        QCOMPARE(panel.message(), QString()); // the box was empty before

        // The user edits the loaded message, then changes their mind about amending.
        amendBox(panel)->setChecked(true);
        panel.setAmendMessage("old");
        panel.setMessage("old, but edited");
        amendBox(panel)->setChecked(false);
        QCOMPARE(panel.message(), QString("old, but edited")); // their words are kept
    }

    void amendKeepsWhatWasTyped()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(1, true, false, 0);
        panel.setMessage("my new words");
        QSignalSpy spy(&panel, &CommitPanel::lastMessageRequested);
        amendBox(panel)->setChecked(true);
        QCOMPARE(spy.count(), 0);
        QCOMPARE(panel.message(), QString("my new words"));
        panel.setAmendMessage("late answer"); // arrives anyway: must not overwrite
        QCOMPARE(panel.message(), QString("my new words"));
    }

    void aLateAnswerAfterAmendWasSwitchedOffIsIgnored()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(1, true, false, 0);
        amendBox(panel)->setChecked(true);
        amendBox(panel)->setChecked(false);
        panel.setAmendMessage("late");
        QCOMPARE(panel.message(), QString());
    }

    void amendIsSwitchedOffWhenTheBranchHasNoCommit()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(1, true, false, 0);
        amendBox(panel)->setChecked(true);
        panel.setState(1, false, false, 0);
        QVERIFY(!panel.amend());
    }

    void resultIsShownAndHidden()
    {
        CommitPanel panel;
        panel.show();
        QVERIFY(!panel.resultVisible());
        panel.showResult(false, "Commit failed", "hook said no\nline two");
        QVERIFY(panel.resultVisible());
        QCOMPARE(panel.resultText(), QString("hook said no\nline two"));
        panel.hideResult();
        QVERIFY(!panel.resultVisible());
        QCOMPARE(panel.resultText(), QString());
    }

    void clearAfterCommitEmptiesTheBoxAndAmend()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(1, true, false, 0);
        panel.setMessage("done");
        amendBox(panel)->setChecked(true);
        panel.clearAfterCommit();
        QCOMPARE(panel.message(), QString());
        QVERIFY(!panel.amend());
        QCOMPARE(commitButton(panel)->text(), QString("Commit"));
    }

    void infoLineExplainsWhyAndWarnsAboutPublishedCommits()
    {
        CommitPanel panel;
        panel.show();
        QLabel *info = nullptr;
        for (auto *l : panel.findChildren<QLabel *>()) {
            if (l->wordWrap())
                info = l;
        }
        QVERIFY(info);
        panel.setState(0, true, false, 0);
        QVERIFY(info->text().contains("Nothing is staged"));
        panel.setState(3, true, false, 0);
        QVERIFY(info->text().contains("3 file(s) staged"));
        panel.setState(3, true, false, 2);
        QVERIFY(info->text().contains("conflicts"));
        panel.setState(3, true, true, 0);
        amendBox(panel)->setChecked(true);
        QVERIFY(info->text().contains("forced push"));
    }

    void aMergeFillsTheBoxAndCommitsWithNothingStaged()
    {
        CommitPanel panel;
        panel.show();
        QSignalSpy asked(&panel, &CommitPanel::mergeMessageRequested);
        auto *button = commitButton(panel);
        panel.setState(0, true, false, 0, false);
        QCOMPARE(asked.count(), 0);
        panel.setState(0, true, false, 0, true);
        QCOMPARE(asked.count(), 1);
        panel.setState(0, true, false, 0, true); // a refresh must not ask again
        QCOMPARE(asked.count(), 1);

        panel.setMergeMessage("Merge branch 'topic'");
        QCOMPARE(messageBox(panel)->toPlainText(), QString("Merge branch 'topic'"));
        QVERIFY(button->isEnabled()); // nothing staged, but the merge needs its commit
        QVERIFY(!amendBox(panel)->isEnabled());
    }

    void aMergeMessageNeverReplacesWhatWasTyped()
    {
        CommitPanel panel;
        panel.show();
        QSignalSpy asked(&panel, &CommitPanel::mergeMessageRequested);
        messageBox(panel)->setPlainText("my own words");
        panel.setState(0, true, false, 0, true);
        QCOMPARE(asked.count(), 0);
        panel.setMergeMessage("Merge branch 'topic'");
        QCOMPARE(messageBox(panel)->toPlainText(), QString("my own words"));

        // Nor does a late answer arrive after the merge is gone.
        CommitPanel other;
        other.setState(0, true, false, 0, true);
        other.setState(0, true, false, 0, false);
        other.setMergeMessage("Merge branch 'late'");
        QVERIFY(messageBox(other)->toPlainText().isEmpty());
    }

    void theMergeMessageGoesWhenTheMergeEndsUnlessEdited()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(0, true, false, 0, true);
        panel.setMergeMessage("Merge branch 'topic'");
        panel.setState(0, true, false, 0, false); // aborted
        QVERIFY(messageBox(panel)->toPlainText().isEmpty());

        panel.setState(0, true, false, 0, true);
        panel.setMergeMessage("Merge branch 'topic'");
        messageBox(panel)->appendPlainText("\nextra");
        panel.setState(0, true, false, 0, false);
        QVERIFY(messageBox(panel)->toPlainText().contains("extra"));
    }

    void amendingIsOfferedAgainAfterTheMerge()
    {
        CommitPanel panel;
        panel.show();
        panel.setState(0, true, false, 0, true);
        QVERIFY(!amendBox(panel)->isEnabled());
        panel.setState(0, true, false, 0, false);
        QVERIFY(amendBox(panel)->isEnabled());
    }

    void infoLineMentionsTheMerge()
    {
        CommitPanel panel;
        panel.show();
        QLabel *info = nullptr;
        for (auto *l : panel.findChildren<QLabel *>()) {
            if (l->wordWrap())
                info = l;
        }
        QVERIFY(info);
        panel.setState(0, true, false, 0, true);
        QVERIFY(info->text().contains("Merge in progress"));
        panel.setState(0, true, false, 2, true);
        QVERIFY(info->text().contains("conflicts")); // the conflicts matter more
    }
};

QTEST_MAIN(tst_CommitPanel)
#include "tst_CommitPanel.moc"
