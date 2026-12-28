#include "BranchDialog.h"

#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>

Q_DECLARE_METATYPE(GitMergeMode)

namespace {
GitBranch local(const QString &name, bool current = false)
{
    GitBranch b;
    b.name = name;
    b.current = current;
    b.oid = "abc1234";
    b.subject = "subject of " + name;
    return b;
}
GitBranch remote(const QString &name)
{
    GitBranch b = local(name);
    b.remote = true;
    return b;
}

QPushButton *button(QWidget &w, const QString &startsWith)
{
    for (auto *b : w.findChildren<QPushButton *>()) {
        if (b->text().startsWith(startsWith))
            return b;
    }
    return nullptr;
}
} // namespace

class tst_BranchDialog : public QObject
{
    Q_OBJECT

    static QList<GitBranch> sample()
    {
        return {local("main", true), local("feature/login"), local("fix"), remote("origin/main"),
                remote("origin/feature/login"), remote("origin/only-remote")};
    }

private slots:
    void initTestCase()
    {
        qRegisterMetaType<GitMergeMode>();
    }

    void rebaseOntoAnotherBranchIsOfferedAndReported()
    {
        BranchDialog dialog(sample());
        QSignalSpy rebase(&dialog, &BranchDialog::rebaseRequested);
        QVERIFY(dialog.select("main"));
        QVERIFY(!dialog.rebaseButton()->isEnabled()); // not onto itself
        QVERIFY(dialog.select("feature/login"));
        QVERIFY(dialog.rebaseButton()->isEnabled());
        QVERIFY(dialog.rebaseButton()->text().contains("main")); // says what moves
        QVERIFY(dialog.select("origin/only-remote"));
        QVERIFY(dialog.rebaseButton()->isEnabled());
        dialog.rebaseButton()->click();
        QCOMPARE(rebase.count(), 1);
        QCOMPARE(rebase.last().at(0).toString(), QString("origin/only-remote"));
    }

    void noRebaseWithADetachedHead()
    {
        QList<GitBranch> branches = sample();
        branches[0].current = false; // no branch is current
        BranchDialog dialog(branches);
        QVERIFY(dialog.select("fix"));
        QVERIFY(!dialog.rebaseButton()->isEnabled());
    }

    void remoteBranchesShowHowTheyStandAgainstTheCurrentBranch()
    {
        GitBranch main = local("main", true);
        main.ahead = 1; // against its own upstream
        GitBranch both = remote("origin/both");
        both.hasHeadCompare = true;
        both.headAhead = 2;
        both.headBehind = 1;
        GitBranch same = remote("origin/main");
        same.hasHeadCompare = true;
        GitBranch unknown = remote("origin/unknown"); // an old git could not say
        GitBranch ahead = remote("origin/ahead");
        ahead.hasHeadCompare = true;
        ahead.headAhead = 1;
        BranchDialog dialog({main, both, same, unknown, ahead});
        dialog.show();
        QVERIFY2(dialog.rowText("main").contains("\u21911"), qPrintable(dialog.rowText("main")));
        QVERIFY(!dialog.rowText("main").contains("\u2193"));
        QVERIFY2(dialog.rowText("origin/both").contains("\u21912  \u21931"), qPrintable(dialog.rowText("origin/both")));
        QVERIFY(!dialog.rowText("origin/main").contains("\u2191"));
        QVERIFY(!dialog.rowText("origin/main").contains("\u2193"));
        QVERIFY(!dialog.rowText("origin/unknown").contains("\u2191"));
        QVERIFY(!dialog.rowText("origin/unknown").contains("\u2193"));

        QVERIFY(dialog.select("origin/both"));
        QVERIFY2(dialog.detailsText().contains("2 commits ahead of and 1 commit behind main"), qPrintable(dialog.detailsText()));
        QVERIFY(dialog.select("origin/ahead"));
        QVERIFY2(dialog.detailsText().contains("1 commit ahead of and 0 commits behind main"), qPrintable(dialog.detailsText()));
        QVERIFY(dialog.select("origin/main"));
        QVERIFY2(dialog.detailsText().contains("Same as main"), qPrintable(dialog.detailsText()));
        QVERIFY(dialog.select("origin/unknown"));
        QVERIFY(!dialog.detailsText().contains("ahead of"));
        QVERIFY(!dialog.detailsText().contains("Same as"));
    }

    void listsLocalThenRemoteAndSelectsAFirstBranch()
    {
        BranchDialog dialog(sample());
        dialog.show();
        QCOMPARE(dialog.visibleBranchCount(), 6);
        QVERIFY(!dialog.selectedName().isEmpty());
        QVERIFY(dialog.select("origin/fix") == false);
        QVERIFY(dialog.select("fix"));
        QCOMPARE(dialog.selectedName(), QString("fix"));
    }

    void filterNarrowsTheListAndKeepsASurvivingSelection()
    {
        BranchDialog dialog(sample());
        dialog.show();
        QVERIFY(dialog.select("feature/login"));
        dialog.setFilter("LOGIN");
        QCOMPARE(dialog.visibleBranchCount(), 2);
        QCOMPARE(dialog.selectedName(), QString("feature/login"));
        dialog.setFilter("zzz");
        QCOMPARE(dialog.visibleBranchCount(), 0);
        QVERIFY(dialog.selectedName().isEmpty());
        QVERIFY(!button(dialog, "Switch")->isEnabled());
        dialog.setFilter("");
        QCOMPARE(dialog.visibleBranchCount(), 6);
    }

    void switchingToTheCurrentBranchIsNotOffered()
    {
        BranchDialog dialog(sample());
        dialog.show();
        QVERIFY(dialog.select("main"));
        QVERIFY(!button(dialog, "Switch")->isEnabled());
        QVERIFY(!button(dialog, "Merge")->isEnabled());
        QVERIFY(!button(dialog, "Delete")->isEnabled());
    }

    void switchToALocalBranch()
    {
        BranchDialog dialog(sample());
        dialog.show();
        QSignalSpy spy(&dialog, &BranchDialog::switchRequested);
        QVERIFY(dialog.select("fix"));
        button(dialog, "Switch")->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().first().toString(), QString("fix"));
        QVERIFY(!dialog.isVisible()); // it closes once it has handed over
    }

    void aRemoteTwinOfTheCurrentBranchHasNothingToSwitchTo()
    {
        BranchDialog dialog(sample());
        dialog.show();
        QSignalSpy sw(&dialog, &BranchDialog::switchRequested);
        QSignalSpy create(&dialog, &BranchDialog::createRequested);
        QVERIFY(dialog.select("origin/main")); // we are on main
        QPushButton *switchButton = button(dialog, "Switch");
        QVERIFY(!switchButton->isEnabled());
        QVERIFY(switchButton->toolTip().contains("already on main"));
        switchButton->click();
        QCOMPARE(sw.count(), 0);
        QCOMPARE(create.count(), 0);
        QVERIFY(dialog.isVisible()); // the dialog stays: nothing happened on purpose
        QVERIFY(dialog.select("origin/feature/login"));
        QVERIFY(switchButton->isEnabled());
        QVERIFY(switchButton->toolTip().isEmpty());
    }

    void aRemoteBranchWithALocalTwinSwitchesToTheTwin()
    {
        BranchDialog dialog(sample());
        dialog.show();
        QSignalSpy sw(&dialog, &BranchDialog::switchRequested);
        QSignalSpy create(&dialog, &BranchDialog::createRequested);
        QVERIFY(dialog.select("origin/feature/login"));
        button(dialog, "Switch")->click();
        QCOMPARE(create.count(), 0);
        QCOMPARE(sw.count(), 1);
        QCOMPARE(sw.first().first().toString(), QString("feature/login"));
    }

    void aRemoteOnlyBranchBecomesATrackingLocalOne()
    {
        BranchDialog dialog(sample());
        dialog.show();
        QSignalSpy sw(&dialog, &BranchDialog::switchRequested);
        QSignalSpy create(&dialog, &BranchDialog::createRequested);
        QVERIFY(dialog.select("origin/only-remote"));
        button(dialog, "Switch")->click();
        QCOMPARE(sw.count(), 0);
        QCOMPARE(create.count(), 1);
        QCOMPARE(create.first().at(0).toString(), QString("only-remote"));
        QCOMPARE(create.first().at(1).toString(), QString("origin/only-remote"));
        QCOMPARE(create.first().at(2).toBool(), true);
    }

    void deleteOnlyForOtherLocalBranches()
    {
        BranchDialog dialog(sample());
        dialog.show();
        QVERIFY(dialog.select("origin/main"));
        QVERIFY(!button(dialog, "Delete")->isEnabled());
        QSignalSpy spy(&dialog, &BranchDialog::deleteRequested);
        QVERIFY(dialog.select("fix"));
        QVERIFY(button(dialog, "Delete")->isEnabled());
        button(dialog, "Delete")->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().first().toString(), QString("fix"));
    }

    void newBranchNameIsCheckedWhileTyping()
    {
        BranchDialog dialog(sample());
        dialog.show();
        auto *name = dialog.findChild<QLineEdit *>(QString(), Qt::FindChildrenRecursively);
        QList<QLineEdit *> edits = dialog.findChildren<QLineEdit *>();
        QLineEdit *newName = nullptr;
        for (auto *e : edits) {
            if (e->placeholderText() == "New branch name")
                newName = e;
        }
        Q_UNUSED(name);
        QVERIFY(newName);
        QPushButton *create = button(dialog, "Create");
        QVERIFY(!create->isEnabled()); // nothing typed

        for (const char *bad : {"a b", "-x", "a..b", "HEAD", "fix", "x.lock"}) {
            newName->setText(bad);
            QVERIFY2(!create->isEnabled(), bad);
            QVERIFY2(!dialog.createProblem().isEmpty(), bad);
        }
        newName->setText("good/name");
        QVERIFY(dialog.createProblem().isEmpty());
        QVERIFY(create->isEnabled());
    }

    void createStartsAtTheSelectedBranchAndCanStayPut()
    {
        BranchDialog dialog(sample());
        dialog.show();
        QSignalSpy spy(&dialog, &BranchDialog::createRequested);
        QLineEdit *newName = nullptr;
        for (auto *e : dialog.findChildren<QLineEdit *>()) {
            if (e->placeholderText() == "New branch name")
                newName = e;
        }
        QVERIFY(newName);
        QVERIFY(dialog.select("fix"));
        newName->setText("topic");
        QPushButton *create = button(dialog, "Create and switch");
        QVERIFY(create);
        create->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().at(0).toString(), QString("topic"));
        QCOMPARE(spy.first().at(1).toString(), QString("fix"));
        QCOMPARE(spy.first().at(2).toBool(), true);
    }

    void mergeOptionsDialogReportsItsChoices()
    {
        MergeOptionsDialog dialog("topic", "main");
        QCOMPARE(dialog.mode(), GitMergeMode::FastForwardIfPossible);
        QVERIFY(dialog.message().isEmpty());
        auto *combo = dialog.findChild<QComboBox *>();
        QVERIFY(combo);
        combo->setCurrentIndex(1);
        QCOMPARE(dialog.mode(), GitMergeMode::NoFastForward);
        dialog.findChild<QLineEdit *>()->setText("  Join topic  ");
        QCOMPARE(dialog.message(), QString("Join topic"));
        combo->setCurrentIndex(2);
        QCOMPARE(dialog.mode(), GitMergeMode::FastForwardOnly);
        QVERIFY(dialog.message().isEmpty()); // a fast-forward has no message
    }
};

QTEST_MAIN(tst_BranchDialog)
#include "tst_BranchDialog.moc"
