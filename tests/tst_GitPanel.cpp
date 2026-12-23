#include "GitPanel.h"

#include <QSignalSpy>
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
};

QTEST_MAIN(tst_GitPanel)
#include "tst_GitPanel.moc"
