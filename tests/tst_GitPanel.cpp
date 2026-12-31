#include "GitPanel.h"

#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalSpy>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

Q_DECLARE_METATYPE(GitDiffTarget)

namespace {
GitStatusEntry entry(const QString &path, GitFileState index, GitFileState worktree)
{
    GitStatusEntry e;
    e.path = path;
    e.index = index;
    e.worktree = worktree;
    return e;
}
} // namespace

class tst_GitPanel : public QObject
{
    Q_OBJECT

    static QTreeWidgetItem *find(QTreeWidget *tree, const QString &group, const QString &path)
    {
        for (int g = 0; g < tree->topLevelItemCount(); ++g) {
            QTreeWidgetItem *top = tree->topLevelItem(g);
            if (!top->text(0).startsWith(group))
                continue;
            for (int i = 0; i < top->childCount(); ++i) {
                if (top->child(i)->toolTip(1) == path)
                    return top->child(i);
            }
        }
        return nullptr;
    }

private slots:
    void initTestCase() { qRegisterMetaType<GitDiffTarget>(); }

    void clickingAFileRequestsItsDiff()
    {
        GitPanel panel;
        panel.resize(300, 400);
        GitStatus status;
        status.branch.head = "main";
        status.entries << entry("both.txt", GitFileState::Modified, GitFileState::Modified)
                       << entry("only-staged.txt", GitFileState::Added, GitFileState::Unmodified);
        GitStatusEntry untracked;
        untracked.path = "new.txt";
        untracked.untracked = true;
        status.entries << untracked;
        GitStatusEntry renamed = entry("to.txt", GitFileState::Renamed, GitFileState::Unmodified);
        renamed.origPath = "from.txt";
        status.entries << renamed;
        panel.showStatus(status);
        panel.show();

        auto *tree = panel.findChild<QTreeWidget *>();
        QVERIFY(tree);
        QSignalSpy spy(&panel, &GitPanel::diffRequested);

        auto click = [&](QTreeWidgetItem *item) {
            QVERIFY(item);
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualItemRect(item).center());
        };

        click(find(tree, "Staged", "both.txt"));
        QVERIFY(spy.count() >= 1);
        auto target = spy.last().at(0).value<GitDiffTarget>();
        QCOMPARE(target.path, QString("both.txt"));
        QVERIFY(target.side == GitDiffSide::Staged);

        click(find(tree, "Changes", "both.txt"));
        target = spy.last().at(0).value<GitDiffTarget>();
        QVERIFY(target.side == GitDiffSide::Unstaged);

        click(find(tree, "Untracked", "new.txt"));
        target = spy.last().at(0).value<GitDiffTarget>();
        QVERIFY(target.side == GitDiffSide::Untracked);

        click(find(tree, "Staged", "to.txt"));
        target = spy.last().at(0).value<GitDiffTarget>();
        QCOMPARE(target.origPath, QString("from.txt"));
        QCOMPARE(target.path, QString("to.txt"));
    }

    void clickingTheSameRowAgainAsksAgain()
    {
        GitPanel panel;
        panel.resize(300, 400);
        GitStatus status;
        status.entries << entry("a.txt", GitFileState::Unmodified, GitFileState::Modified);
        panel.showStatus(status);
        panel.show();
        auto *tree = panel.findChild<QTreeWidget *>();
        QSignalSpy spy(&panel, &GitPanel::diffRequested);
        QTreeWidgetItem *item = find(tree, "Changes", "a.txt");
        const QPoint at = tree->visualItemRect(item).center();
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, at);
        const int first = spy.count();
        QVERIFY(first >= 1);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, at);
        QVERIFY(spy.count() > first);
    }

    void groupHeadingsAndRefreshesDoNotRequest()
    {
        GitPanel panel;
        panel.resize(300, 400);
        GitStatus status;
        status.entries << entry("a.txt", GitFileState::Unmodified, GitFileState::Modified);
        panel.showStatus(status);
        panel.show();
        auto *tree = panel.findChild<QTreeWidget *>();
        QSignalSpy spy(&panel, &GitPanel::diffRequested);

        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {},
                          tree->visualItemRect(tree->topLevelItem(0)).center());
        QCOMPARE(spy.count(), 0);

        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {},
                          tree->visualItemRect(find(tree, "Changes", "a.txt")).center());
        const int before = spy.count();
        status.entries << entry("b.txt", GitFileState::Unmodified, GitFileState::Modified);
        panel.showStatus(status); // rebuild restores the current row, silently
        QCOMPARE(spy.count(), before);
    }

    static QStringList sorted(QStringList list)
    {
        list.sort();
        return list;
    }

    // A panel with one file in each group plus a staged rename.
    static GitStatus sampleStatus()
    {
        GitStatus status;
        status.entries << entry("changed.txt", GitFileState::Unmodified, GitFileState::Modified)
                       << entry("staged.txt", GitFileState::Modified, GitFileState::Unmodified)
                       << entry("both.txt", GitFileState::Modified, GitFileState::Modified);
        GitStatusEntry renamed = entry("to.txt", GitFileState::Renamed, GitFileState::Unmodified);
        renamed.origPath = "from.txt";
        status.entries << renamed;
        GitStatusEntry untracked;
        untracked.path = "new.txt";
        untracked.untracked = true;
        status.entries << untracked;
        GitStatusEntry conflict;
        conflict.path = "conflict.txt";
        conflict.unmerged = true;
        status.entries << conflict;
        return status;
    }

    static void select(QTreeWidget *tree, std::initializer_list<QTreeWidgetItem *> items)
    {
        tree->clearSelection();
        for (QTreeWidgetItem *item : items) {
            QVERIFY(item);
            item->setSelected(true);
        }
    }

private slots:
    void aConflictRowOpensTheResolveViewNotADiff()
    {
        GitPanel panel;
        panel.resize(300, 400);
        panel.showStatus(sampleStatus());
        panel.show();
        auto *tree = panel.findChild<QTreeWidget *>();
        QSignalSpy conflicts(&panel, &GitPanel::conflictRequested);
        QSignalSpy diffs(&panel, &GitPanel::diffRequested);
        tree->setCurrentItem(find(tree, "Merge Conflicts", "conflict.txt"));
        QCOMPARE(conflicts.count(), 1);
        QCOMPARE(conflicts.last().at(0).toString(), QString("conflict.txt"));
        QCOMPARE(diffs.count(), 0);
        tree->setCurrentItem(find(tree, "Changes", "changed.txt"));
        QCOMPARE(conflicts.count(), 1);
        QCOMPARE(diffs.count(), 1);
    }

    void theContextMenuOfConflictsTakesASide()
    {
        GitPanel panel;
        panel.resize(300, 400);
        GitStatus status = sampleStatus();
        GitStatusEntry second;
        second.path = "second.txt";
        second.unmerged = true;
        status.entries << second;
        panel.showStatus(status);
        panel.show();
        auto *tree = panel.findChild<QTreeWidget *>();
        QSignalSpy sides(&panel, &GitPanel::takeSideRequested);
        QSignalSpy conflicts(&panel, &GitPanel::conflictRequested);

        auto choose = [&](const QString &text) {
            QTimer::singleShot(0, [text] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                QVERIFY(menu);
                for (QAction *action : menu->actions())
                    if (action->text() == text)
                        action->trigger();
                menu->close();
            });
            const QRect rect = tree->visualItemRect(tree->selectedItems().first());
            emit tree->customContextMenuRequested(rect.center());
        };

        // Both files, by selecting the group heading.
        QTreeWidgetItem *group = nullptr;
        for (int i = 0; i < tree->topLevelItemCount(); ++i)
            if (tree->topLevelItem(i)->text(0).startsWith("Merge Conflicts"))
                group = tree->topLevelItem(i);
        QVERIFY(group);
        select(tree, {group});
        choose("Use Incoming (theirs)");
        QCOMPARE(sides.count(), 1);
        QCOMPARE(sides.last().at(0).toStringList(), (QStringList{"conflict.txt", "second.txt"}));
        QCOMPARE(sides.last().at(1).toBool(), false);

        select(tree, {find(tree, "Merge Conflicts", "second.txt")});
        choose("Use Current (ours)");
        QCOMPARE(sides.count(), 2);
        QCOMPARE(sides.last().at(0).toStringList(), (QStringList{"second.txt"}));
        QCOMPARE(sides.last().at(1).toBool(), true);

        const int before = conflicts.count();
        choose("Resolve\u2026");
        QCOMPARE(conflicts.count(), before + 1);
        QCOMPARE(conflicts.last().at(0).toString(), QString("second.txt"));

        // Other rows have no conflict entries in the menu.
        select(tree, {find(tree, "Changes", "changed.txt")});
        QTimer::singleShot(0, [] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            for (QAction *action : menu->actions())
                QVERIFY2(!action->text().startsWith("Use "), qPrintable(action->text()));
            menu->close();
        });
        emit tree->customContextMenuRequested(tree->visualItemRect(tree->selectedItems().first()).center());
        QCOMPARE(sides.count(), 2);
    }

    void buttonsFollowTheSelection()
    {
        GitPanel panel;
        panel.resize(300, 400);
        panel.showStatus(sampleStatus());
        panel.show();
        auto *tree = panel.findChild<QTreeWidget *>();
        QList<QToolButton *> buttons; // the three for changes, not Fetch, Pull and Push
        for (auto *b : panel.findChildren<QToolButton *>()) {
            if (b->text() == "Stage" || b->text() == "Unstage" || b->text() == "Discard")
                buttons << b;
        }
        QCOMPARE(buttons.size(), 3);
        QToolButton *stage = nullptr, *unstage = nullptr, *discard = nullptr;
        for (auto *b : buttons) {
            if (b->text() == "Stage") stage = b;
            if (b->text() == "Unstage") unstage = b;
            if (b->text() == "Discard") discard = b;
        }
        QVERIFY(stage && unstage && discard);

        tree->clearSelection();
        QVERIFY(!stage->isEnabled() && !unstage->isEnabled() && !discard->isEnabled());

        select(tree, {find(tree, "Changes", "changed.txt")});
        QVERIFY(stage->isEnabled() && discard->isEnabled());
        QVERIFY(!unstage->isEnabled());

        select(tree, {find(tree, "Staged", "staged.txt")});
        QVERIFY(unstage->isEnabled());
        QVERIFY(!stage->isEnabled() && !discard->isEnabled());

        select(tree, {find(tree, "Merge Conflicts", "conflict.txt")});
        QVERIFY(stage->isEnabled()); // marks it resolved
        QVERIFY(!discard->isEnabled()); // there is nothing sensible to discard in a conflict

        select(tree, {find(tree, "Untracked", "new.txt")});
        QVERIFY(stage->isEnabled() && discard->isEnabled());
    }

    void stageUnstageAndDiscardSendTheRightPaths()
    {
        GitPanel panel;
        panel.resize(300, 400);
        panel.showStatus(sampleStatus());
        panel.show();
        auto *tree = panel.findChild<QTreeWidget *>();
        QSignalSpy stage(&panel, &GitPanel::stageRequested);
        QSignalSpy unstage(&panel, &GitPanel::unstageRequested);
        QSignalSpy discard(&panel, &GitPanel::discardRequested);
        auto button = [&](const QString &text) {
            for (auto *b : panel.findChildren<QToolButton *>()) {
                if (b->text() == text)
                    return b;
            }
            return static_cast<QToolButton *>(nullptr);
        };

        select(tree, {find(tree, "Changes", "changed.txt"), find(tree, "Untracked", "new.txt"),
                      find(tree, "Changes", "both.txt")});
        button("Stage")->click();
        QCOMPARE(stage.count(), 1);
        QCOMPARE(sorted(stage.at(0).at(0).toStringList()), QStringList({"both.txt", "changed.txt", "new.txt"}));

        button("Discard")->click();
        QCOMPARE(discard.count(), 1);
        QCOMPARE(sorted(discard.at(0).at(0).toStringList()), QStringList({"both.txt", "changed.txt"}));
        QCOMPARE(discard.at(0).at(1).toStringList(), QStringList({"new.txt"}));

        // A staged rename is two paths in the index.
        select(tree, {find(tree, "Staged", "to.txt")});
        button("Unstage")->click();
        QCOMPARE(unstage.count(), 1);
        QCOMPARE(sorted(unstage.at(0).at(0).toStringList()), QStringList({"from.txt", "to.txt"}));
        QCOMPARE(stage.count(), 1); // nothing else was sent
    }

    void aGroupHeadingStandsForItsFiles()
    {
        GitPanel panel;
        panel.resize(300, 400);
        panel.showStatus(sampleStatus());
        panel.show();
        auto *tree = panel.findChild<QTreeWidget *>();
        QSignalSpy unstage(&panel, &GitPanel::unstageRequested);
        QTreeWidgetItem *staged = nullptr;
        for (int g = 0; g < tree->topLevelItemCount(); ++g) {
            if (tree->topLevelItem(g)->text(0).startsWith("Staged"))
                staged = tree->topLevelItem(g);
        }
        select(tree, {staged});
        for (auto *b : panel.findChildren<QToolButton *>()) {
            if (b->text() == "Unstage")
                b->click();
        }
        QCOMPARE(unstage.count(), 1);
        const QStringList paths = unstage.at(0).at(0).toStringList();
        QVERIFY(paths.contains("staged.txt"));
        QVERIFY(paths.contains("both.txt"));
        QVERIFY(paths.contains("from.txt"));
        QVERIFY(paths.contains("to.txt"));
        QVERIFY(!paths.contains("changed.txt"));
    }

    void buttonsAreGoneWhenThereIsNoList()
    {
        GitPanel panel;
        panel.show();
        panel.showMessage("Not a git repository");
        for (auto *b : panel.findChildren<QToolButton *>())
            QVERIFY(!b->isVisible());
    }

    void branchButtonAndMergeBanner()
    {
        GitPanel panel;
        panel.resize(300, 400);
        panel.show();
        QSignalSpy branches(&panel, &GitPanel::branchesRequested);
        QSignalSpy abort(&panel, &GitPanel::abortMergeRequested);

        QPushButton *branch = nullptr;
        QPushButton *abortButton = nullptr;
        GitStatus status;
        status.branch.head = "main";
        status.entries << entry("a.txt", GitFileState::Modified, GitFileState::Unmodified);
        panel.showStatus(status);
        for (auto *b : panel.findChildren<QPushButton *>()) {
            if (b->text().startsWith("main"))
                branch = b;
            if (b->text() == "Abort merge")
                abortButton = b;
        }
        QVERIFY(branch);
        QVERIFY(abortButton);
        QVERIFY(!abortButton->isVisible()); // no merge, no banner
        branch->click();
        QCOMPARE(branches.count(), 1);

        GitStatusEntry conflict;
        conflict.path = "c.txt";
        conflict.unmerged = true;
        status.entries << conflict;
        status.merging = true;
        panel.showStatus(status);
        QVERIFY(abortButton->isVisible());
        QLabel *banner = panel.findChild<QWidget *>("mergeBanner")->findChild<QLabel *>();
        QVERIFY(banner->text().contains("1 file(s) with conflicts"));
        abortButton->click();
        QCOMPARE(abort.count(), 1);

        status.entries.removeLast();
        panel.showStatus(status);
        QVERIFY(banner->text().contains("commit to finish"));

        status.merging = false;
        panel.showStatus(status);
        QVERIFY(!abortButton->isVisible());

        status.merging = true;
        panel.showStatus(status);
        panel.showMessage("Not a git repository");
        QVERIFY(!abortButton->isVisible());
        QVERIFY(!branch->isVisible());
    }

    void theRebaseBannerShowsProgressAndTheRightButtons()
    {
        GitPanel panel;
        panel.resize(380, 400);
        panel.show();
        QSignalSpy cont(&panel, &GitPanel::continueRebaseRequested);
        QSignalSpy skip(&panel, &GitPanel::skipRebaseRequested);
        QSignalSpy abort(&panel, &GitPanel::abortRebaseRequested);
        GitStatus status;
        status.branch.head = "topic";
        status.branch.upstream = "origin/topic";
        status.entries << entry("a.txt", GitFileState::Modified, GitFileState::Unmodified);
        panel.showStatus(status);
        QWidget *banner = panel.findChild<QWidget *>("rebaseBanner");
        QVERIFY(banner);
        QVERIFY(!banner->isVisible());
        for (QToolButton *b : panel.findChildren<QToolButton *>())
            if (b->text().startsWith("Pull"))
                QVERIFY(b->isEnabled()); // it works when no rebase waits

        GitStatusEntry conflict;
        conflict.path = "c.txt";
        conflict.unmerged = true;
        status.entries << conflict;
        status.rebase = {true, 2, 5, "topic"};
        panel.showStatus(status);
        QVERIFY(banner->isVisible());
        QVERIFY(!panel.findChild<QWidget *>("mergeBanner")->isVisible());
        const QString text = banner->findChild<QLabel *>()->text();
        QVERIFY2(text.contains("Rebasing topic") && text.contains("2 of 5") && text.contains("1 file(s) with conflicts"),
                 qPrintable(text));
        auto button = [&](const QString &name) {
            for (QPushButton *b : banner->findChildren<QPushButton *>())
                if (b->text() == name)
                    return b;
            return static_cast<QPushButton *>(nullptr);
        };
        QVERIFY(button("Continue") && button("Skip") && button("Abort rebase"));
        QVERIFY(!button("Continue")->isEnabled()); // conflicts are still open
        QVERIFY(button("Skip")->isEnabled() && button("Abort rebase")->isEnabled());
        button("Skip")->click();
        button("Abort rebase")->click();
        QCOMPARE(skip.count(), 1);
        QCOMPARE(abort.count(), 1);
        QCOMPARE(cont.count(), 0);

        // Pulling is not possible in the middle of a rebase.
        auto pull = [&]() -> QToolButton * {
            for (QToolButton *b : panel.findChildren<QToolButton *>())
                if (b->text().startsWith("Pull"))
                    return b;
            return nullptr;
        };
        QVERIFY(pull());
        QVERIFY(!pull()->isEnabled());

        status.entries.removeLast();
        panel.showStatus(status);
        QVERIFY(button("Continue")->isEnabled());
        QVERIFY(banner->findChild<QLabel *>()->text().contains("ready to continue"));
        button("Continue")->click();
        QCOMPARE(cont.count(), 1);

        status.rebase = {};
        panel.showStatus(status);
        QVERIFY(!banner->isVisible());

        status.rebase = {true, 1, 1, QString()}; // a detached HEAD has no branch name
        panel.showStatus(status);
        QVERIFY(banner->findChild<QLabel *>()->text().startsWith("Rebase in progress"));
        panel.showMessage("Not a git repository");
        QVERIFY(!banner->isVisible());
    }

    void fetchButtonMenuOpensRemotesAndTags()
    {
        GitPanel panel;
        panel.resize(320, 400);
        panel.show();
        GitStatus status;
        status.branch.head = "main";
        status.branch.oid = "abc1234";
        panel.showStatus(status);
        QToolButton *fetchButton = nullptr;
        for (auto *b : panel.findChildren<QToolButton *>()) {
            if (b->text() == "Fetch")
                fetchButton = b;
        }
        QVERIFY(fetchButton);
        QVERIFY(fetchButton->menu());
        QSignalSpy remotes(&panel, &GitPanel::remotesRequested);
        QSignalSpy tags(&panel, &GitPanel::tagsRequested);
        QSignalSpy fetch(&panel, &GitPanel::fetchRequested);
        QAction *remotesAction = nullptr, *tagsAction = nullptr;
        for (auto *a : fetchButton->menu()->actions()) {
            if (a->text().startsWith("Remotes"))
                remotesAction = a;
            if (a->text().startsWith("Tags"))
                tagsAction = a;
        }
        QVERIFY(remotesAction && tagsAction);
        remotesAction->trigger();
        QCOMPARE(remotes.count(), 1);
        QCOMPARE(tags.count(), 0);
        tagsAction->trigger();
        QCOMPARE(tags.count(), 1);
        QCOMPARE(fetch.count(), 0); // the menu entries are not a fetch
        fetchButton->click();
        QCOMPARE(fetch.count(), 1);
    }

    void busyTextDoesNotWidenThePanel()
    {
        GitPanel panel;
        panel.resize(320, 400);
        panel.show();
        GitStatus status;
        status.branch.head = "main";
        status.branch.oid = "abc1234";
        status.branch.upstream = "github/main";
        panel.showStatus(status);
        const int before = panel.minimumSizeHint().width();
        panel.setBusy("Pushing to github and gitlab and a remote with a very long name...");
        QCOMPARE(panel.minimumSizeHint().width(), before);
        // and the text is on its own row, under the buttons
        QLabel *text = nullptr;
        for (auto *l : panel.findChildren<QLabel *>()) {
            if (l->text().startsWith("Pushing"))
                text = l;
        }
        QVERIFY(text);
        QVERIFY(text->isVisible());
        QToolButton *push = nullptr;
        for (auto *b : panel.findChildren<QToolButton *>()) {
            if (b->text() == "Push")
                push = b;
        }
        QVERIFY(push);
        QVERIFY(text->mapTo(&panel, QPoint(0, 0)).y() >= push->mapTo(&panel, QPoint(0, 0)).y() + push->height());
        panel.setBusy(QString());
        QVERIFY(!text->isVisible());
    }

    void remoteButtonsFollowTheBranch()
    {
        GitPanel panel;
        panel.resize(320, 400);
        panel.show();
        QSignalSpy fetch(&panel, &GitPanel::fetchRequested);
        QSignalSpy pull(&panel, &GitPanel::pullRequested);
        QSignalSpy push(&panel, &GitPanel::pushRequested);
        QSignalSpy cancel(&panel, &GitPanel::cancelRemoteRequested);
        auto button = [&](const QString &startsWith) -> QToolButton * {
            for (auto *b : panel.findChildren<QToolButton *>()) {
                if (b->text().startsWith(startsWith) && b->isVisible())
                    return b;
            }
            return nullptr;
        };
        QVERIFY(!button("Fetch")); // nothing shown before a status

        GitStatus status;
        status.branch.head = "main";
        status.branch.oid = "abc1234";
        panel.showStatus(status);
        QVERIFY(button("Fetch")->isEnabled());
        QVERIFY(!button("Pull")->isEnabled()); // nothing to follow yet
        QCOMPARE(button("Publish")->text(), QString("Publish"));
        QVERIFY(button("Publish")->isEnabled());
        button("Publish")->click();
        QCOMPARE(push.count(), 1);
        QCOMPARE(push.at(0).at(0).toBool(), false);

        status.branch.upstream = "origin/main";
        status.branch.ahead = 2;
        status.branch.behind = 3;
        panel.showStatus(status);
        QCOMPARE(button("Push")->text(), QString("Push \u21912"));
        QCOMPARE(button("Pull")->text(), QString("Pull \u21933"));
        QVERIFY(button("Pull")->isEnabled());
        button("Pull")->click();
        button("Fetch")->click();
        QCOMPARE(pull.count(), 1);
        QCOMPARE(fetch.count(), 1);

        // The force entry is in the menu and asks for the lease.
        QToolButton *pushButton = button("Push");
        QVERIFY(pushButton->menu());
        QAction *forceAction = nullptr;
        for (auto *a : pushButton->menu()->actions()) {
            if (a->text().startsWith("Force push"))
                forceAction = a;
        }
        QVERIFY(forceAction);
        forceAction->trigger();
        QCOMPARE(push.count(), 2);
        QCOMPARE(push.at(1).at(0).toBool(), true);

        // Several remotes: the first menu entry.
        QSignalSpy several(&panel, &GitPanel::pushToRemotesRequested);
        QAction *severalAction = nullptr;
        for (auto *a : pushButton->menu()->actions()) {
            if (a->text().startsWith("Push to remotes"))
                severalAction = a;
        }
        QVERIFY(severalAction);
        QVERIFY(severalAction->isEnabled());
        severalAction->trigger();
        QCOMPARE(several.count(), 1);

        // One click for the remotes chosen before, when there are several.
        QSignalSpy remembered(&panel, &GitPanel::pushToRememberedRequested);
        auto quick = [&]() -> QAction * {
            for (auto *a : pushButton->menu()->actions()) {
                if (a->text().startsWith("Push to ") && !a->text().startsWith("Push to remotes"))
                    return a;
            }
            return nullptr;
        };
        QVERIFY(!quick() || !quick()->isVisible());
        panel.setQuickPushRemotes({"github"}); // one is just the ordinary Push
        QVERIFY(!quick() || !quick()->isVisible());
        panel.setQuickPushRemotes({"github", "gitlab"});
        QVERIFY(quick());
        QVERIFY(quick()->isVisible());
        QCOMPARE(quick()->text(), QString("Push to github, gitlab"));
        quick()->trigger();
        QCOMPARE(remembered.count(), 1);

        // Busy: everything off, a label and a Cancel button.
        panel.setBusy("Fetching...");
        QVERIFY(!button("Fetch")->isEnabled());
        QVERIFY(!button("Pull")->isEnabled());
        QVERIFY(!button("Push")->isEnabled());
        QVERIFY(!severalAction->isEnabled());
        QVERIFY(!quick()->isEnabled());
        QPushButton *cancelButton = nullptr;
        for (auto *b : panel.findChildren<QPushButton *>()) {
            if (b->text() == "Cancel" && b->isVisible())
                cancelButton = b;
        }
        QVERIFY(cancelButton);
        cancelButton->click();
        QCOMPARE(cancel.count(), 1);
        panel.setBusy(QString());
        QVERIFY(button("Fetch")->isEnabled());
        QVERIFY(!cancelButton->isVisible());

        // No pulling in the middle of a merge, no pushing from a detached HEAD.
        status.merging = true;
        panel.showStatus(status);
        QVERIFY(!button("Pull")->isEnabled());
        status.merging = false;
        status.branch.detached = true;
        status.branch.head.clear();
        panel.showStatus(status);
        QVERIFY(!button("Push")->isEnabled());

        panel.showMessage("Not a git repository");
        QVERIFY(!button("Fetch"));
    }
};

QTEST_MAIN(tst_GitPanel)
#include "tst_GitPanel.moc"
