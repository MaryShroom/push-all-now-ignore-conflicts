#include "ConflictView.h"
#include "GitCli.h"
#include "GitJobRunner.h"
#include "TestRepo.h"

#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>

using conflict::Choice;

namespace {

std::unique_ptr<GitBackend> cli(const QString &dir) { return std::make_unique<GitCli>(dir); }

// main and topic change the file in two places each, so merging conflicts twice.
void makeTwoConflicts(TestRepo &repo, const QByteArray &eol = "\n")
{
    auto text = [&](const QByteArray &a, const QByteArray &b) {
        QByteArray t = "head" + eol + a + eol;
        for (int i = 0; i < 150; ++i)
            t += "filler " + QByteArray::number(i) + eol;
        t += b + eol + "tail" + eol;
        return t;
    };
    repo.write("f.txt", text("a0", "b0"));
    repo.commitAll("base");
    repo.git({"switch", "-q", "-c", "topic"});
    repo.write("f.txt", text("a-topic", "b-topic"));
    repo.commitAll("topic");
    repo.git({"switch", "-q", "main"});
    repo.write("f.txt", text("a-main", "b-main"));
    repo.commitAll("main");
    repo.git({"merge", "topic"});
}

bool unmerged(GitCli &git, const QString &path)
{
    const auto status = git.status();
    for (const GitStatusEntry &e : status.value().entries)
        if (e.path == path)
            return e.unmerged;
    return false;
}

} // namespace

class tst_ConflictView : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { TestRepo::setUpEnvironment(); }

    void showsEachConflictColoredWithActions()
    {
        TestRepo repo;
        makeTwoConflicts(repo);
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.resize(700, 400);
        view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);
        QVERIFY(view.showsText());
        QCOMPARE(view.conflictCount(), 2);
        QCOMPARE(view.settledCount(), 0);
        QVERIFY(view.titleText().contains("0 of 2"));
        QVERIFY(!view.canSave());

        // Lines: 0 head, 1 <<<<<<<, 2 a-main, 3 =======, 4 a-topic, 5 >>>>>>>
        const auto start = view.styleForLine(1);
        QCOMPARE(start.actions.size(), 3);
        QVERIFY(start.bold);
        QVERIFY(view.styleForLine(2).background.isValid());
        QVERIFY(view.styleForLine(2).background != view.styleForLine(4).background); // ours and theirs differ
        QVERIFY(view.styleForLine(0).actions.isEmpty());
        QVERIFY(view.styleForLine(2).actions.isEmpty());
        QVERIFY(view.styleForLine(100000).actions.isEmpty()); // past the end is safe
    }

    void choicesChangeTheTextAndCanBeUndone()
    {
        TestRepo repo;
        makeTwoConflicts(repo);
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.resize(700, 400);
        view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);

        view.choose(0, Choice::Theirs);
        QCOMPARE(view.settledCount(), 1);
        QVERIFY(view.resultBytes().contains("a-topic"));
        QVERIFY(!view.resultBytes().contains("a-main"));
        QVERIFY(view.resultBytes().contains("a0") == false);
        QVERIFY(view.resultBytes().contains("<<<<<<<")); // the second is still open
        QVERIFY(view.canUndo());
        QVERIFY(view.titleText().contains("1 of 2"));

        view.choose(1, Choice::Both);
        QCOMPARE(view.settledCount(), 2);
        QVERIFY(view.canSave());
        QVERIFY(!view.resultBytes().contains("<<<<<<<"));
        const int main = view.resultBytes().indexOf("b-main");
        const int topic = view.resultBytes().indexOf("b-topic");
        QVERIFY(main >= 0 && topic > main); // current first, then incoming

        view.undo();
        QCOMPARE(view.settledCount(), 1);
        QVERIFY(!view.canSave());
        view.undo();
        QCOMPARE(view.settledCount(), 0);
        QVERIFY(!view.canUndo());
        QVERIFY(view.resultBytes().contains("<<<<<<<"));
    }

    void thePerConflictLinksChoose()
    {
        TestRepo repo;
        makeTwoConflicts(repo);
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.resize(700, 400);
        view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);
        emit view.textView()->lineActionTriggered(1, 0); // Accept Current on the first conflict
        QCOMPARE(view.settledCount(), 1);
        QVERIFY(view.resultBytes().contains("a-main"));
        QVERIFY(!view.resultBytes().contains("a-topic"));
        // The second conflict's start marker has moved up by the lines that went away.
        int line = 0;
        const QList<QByteArray> lines = view.resultBytes().split('\n');
        for (int i = 0; i < lines.size(); ++i)
            if (lines[i].startsWith("<<<<<<<"))
                line = i;
        emit view.textView()->lineActionTriggered(size_t(line), 1); // Accept Incoming
        QCOMPARE(view.settledCount(), 2);
        QVERIFY(view.resultBytes().contains("b-topic"));
        QVERIFY(!view.resultBytes().contains("b-main"));
        // A click on a line with no link does nothing.
        view.undo();
        emit view.textView()->lineActionTriggered(0, 0);
        QCOMPARE(view.settledCount(), 1);
    }

    void acceptAllOnlyTouchesOpenConflicts()
    {
        TestRepo repo;
        makeTwoConflicts(repo);
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.resize(700, 400);
        view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);
        view.choose(0, Choice::Theirs);
        view.acceptAll(Choice::Ours);
        QCOMPARE(view.settledCount(), 2);
        QVERIFY(view.resultBytes().contains("a-topic")); // the first one stays as chosen
        QVERIFY(view.resultBytes().contains("b-main"));
        view.undo(); // one step undoes the whole accept-all
        QCOMPARE(view.settledCount(), 1);
    }

    void nextAndPreviousSkipSettledConflictsAndWrap()
    {
        TestRepo repo;
        makeTwoConflicts(repo);
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.resize(700, 300);
        view.show();
        view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);
        QVERIFY(view.textView()->firstVisibleLine() < 5); // opens at the first conflict
        view.goToNext(true);
        QVERIFY2(view.textView()->firstVisibleLine() > 100, qPrintable(QString::number(view.textView()->firstVisibleLine())));
        view.goToNext(true); // wraps
        QVERIFY(view.textView()->firstVisibleLine() < 5);
        view.goToNext(false);
        QVERIFY(view.textView()->firstVisibleLine() > 100);
        view.choose(1, Choice::Ours); // settling the second moves to the other open one
        QVERIFY(view.textView()->firstVisibleLine() < 5);
    }

    void nextSkipsTheConflictsThatAreSettled()
    {
        TestRepo repo;
        QByteArray text;
        for (int c = 0; c < 3; ++c) {
            text += "<<<<<<< a\nours" + QByteArray::number(c) + "\n=======\ntheirs" + QByteArray::number(c) + "\n>>>>>>> b\n";
            for (int i = 0; i < 120; ++i)
                text += "filler\n";
        }
        repo.write("m.txt", text);
        ConflictView view;
        view.resize(700, 300);
        view.show();
        view.load(nullptr, repo.path(), "m.txt", GitConflictKind::BothModified);
        QCOMPARE(view.conflictCount(), 3);
        QVERIFY(view.textView()->firstVisibleLine() < 5); // on the first
        view.choose(1, Choice::Ours); // settling the middle one moves on to the third
        QVERIFY2(view.textView()->firstVisibleLine() > 200, qPrintable(QString::number(view.textView()->firstVisibleLine())));
        view.goToNext(false); // back: over the settled one, to the first
        QVERIFY(view.textView()->firstVisibleLine() < 5);
        view.goToNext(true); // and forward again, over the settled one
        QVERIFY(view.textView()->firstVisibleLine() > 200);
    }

    void savingWritesAndStagesTheFile()
    {
        TestRepo repo;
        makeTwoConflicts(repo);
        GitCli git(repo.path());
        QVERIFY(unmerged(git, "f.txt"));
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);
        QSignalSpy resolved(&view, &ConflictView::resolved);

        view.save(); // refused while conflicts are open
        QTest::qWait(100);
        QCOMPARE(resolved.count(), 0);
        QVERIFY(repo.read("f.txt").contains("<<<<<<<"));

        view.choose(0, Choice::Theirs);
        view.choose(1, Choice::Both);
        QVERIFY(repo.read("f.txt").contains("<<<<<<<")); // nothing is written before saving
        view.save();
        QTRY_COMPARE(resolved.count(), 1);
        QCOMPARE(resolved.last().at(0).toString(), QString("f.txt"));
        const QByteArray written = repo.read("f.txt");
        QVERIFY(!written.contains("<<<<<<<"));
        QVERIFY(written.contains("a-topic") && written.contains("b-main") && written.contains("b-topic"));
        QCOMPARE(written, view.resultBytes());
        QVERIFY(!unmerged(git, "f.txt"));
        QVERIFY(git.commit("merged", false));
    }

    void crlfSurvivesSaving()
    {
        TestRepo repo;
        makeTwoConflicts(repo, "\r\n");
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);
        QCOMPARE(view.conflictCount(), 2);
        view.acceptAll(Choice::Theirs);
        QSignalSpy resolved(&view, &ConflictView::resolved);
        view.save();
        QTRY_COMPARE(resolved.count(), 1);
        const QByteArray written = repo.read("f.txt");
        QCOMPARE(written.count("\r\n"), written.count("\n")); // every line still ends in CRLF
        QVERIFY(written.contains("a-topic\r\n"));
    }

    void aFileWithNoMarkersLeftCanBeMarkedResolved()
    {
        TestRepo repo;
        makeTwoConflicts(repo);
        repo.write("f.txt", "settled by hand\n"); // as if edited in the editor
        GitCli git(repo.path());
        QVERIFY(unmerged(git, "f.txt"));
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);
        QVERIFY(view.showsText());
        QCOMPARE(view.conflictCount(), 0);
        QVERIFY(view.canSave());
        QVERIFY(view.saveButton()->text().contains("Mark Resolved"));
        QVERIFY(view.messageText().contains("No conflict markers"));
        QSignalSpy resolved(&view, &ConflictView::resolved);
        view.save();
        QTRY_COMPARE(resolved.count(), 1);
        QCOMPARE(repo.read("f.txt"), QByteArray("settled by hand\n")); // untouched
        QVERIFY(!unmerged(git, "f.txt"));
    }

    void reloadReadsTheFileAgainAndDropsChoices()
    {
        TestRepo repo;
        makeTwoConflicts(repo);
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);
        view.choose(0, Choice::Ours);
        QByteArray changed = repo.read("f.txt");
        changed.replace("a-main", "a-edited");
        repo.write("f.txt", changed);
        view.reload();
        QCOMPARE(view.settledCount(), 0);
        QVERIFY(!view.canUndo());
        QVERIFY(view.resultBytes().contains("a-edited"));
    }

    void aFileDeletedOnOneSideOffersTheTwoOutcomes()
    {
        TestRepo repo;
        repo.write("a.txt", "base\n");
        repo.write("keep.txt", "k\n");
        repo.commitAll("base");
        repo.git({"switch", "-q", "-c", "topic"});
        repo.write("a.txt", "topic\n");
        repo.commitAll("topic");
        repo.git({"switch", "-q", "main"});
        repo.git({"rm", "-q", "a.txt"});
        repo.commitAll("main deletes");
        repo.git({"merge", "topic"});
        GitCli git(repo.path());
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.load(&runner, repo.path(), "a.txt", GitConflictKind::DeletedByUs);
        QVERIFY(view.showsWholeFile());
        QVERIFY(!view.showsText());
        QVERIFY(view.messageText().contains("You deleted"));
        QVERIFY(view.useCurrentButton()->text().contains("delete"));
        QVERIFY(view.useIncomingButton()->text().contains("keep"));

        QSignalSpy resolved(&view, &ConflictView::resolved);
        view.useIncomingButton()->click();
        QTRY_COMPARE(resolved.count(), 1);
        QCOMPARE(repo.read("a.txt"), QByteArray("topic\n"));
        QVERIFY(!unmerged(git, "a.txt"));
    }

    void deletingTheFileSettlesIt()
    {
        TestRepo repo;
        repo.write("a.txt", "base\n");
        repo.commitAll("base");
        repo.git({"switch", "-q", "-c", "topic"});
        repo.git({"rm", "-q", "a.txt"});
        repo.commitAll("topic deletes");
        repo.git({"switch", "-q", "main"});
        repo.write("a.txt", "main\n");
        repo.commitAll("main changes");
        repo.git({"merge", "topic"});
        GitCli git(repo.path());
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.load(&runner, repo.path(), "a.txt", GitConflictKind::DeletedByThem);
        QVERIFY(view.showsWholeFile());
        QVERIFY(view.useCurrentButton()->text().contains("keep"));
        QVERIFY(view.useIncomingButton()->text().contains("delete"));
        QSignalSpy resolved(&view, &ConflictView::resolved);
        view.useIncomingButton()->click();
        QTRY_COMPARE(resolved.count(), 1);
        QVERIFY(!QFileInfo::exists(repo.file("a.txt")));
    }

    void theWholeFilePageSpeaksOfARebaseWhenOneIsWaiting()
    {
        TestRepo repo;
        repo.write("a.txt", "x\n");
        ConflictView view;
        view.load(nullptr, repo.path(), "a.txt", GitConflictKind::DeletedByUs);
        QVERIFY(view.messageText().contains("You deleted"));
        view.setRebasing(true);
        view.load(nullptr, repo.path(), "a.txt", GitConflictKind::DeletedByUs);
        QVERIFY2(view.messageText().contains("The branch you are rebasing onto deleted this file")
                     && view.messageText().contains("your commit being replayed changed it"),
                 qPrintable(view.messageText()));
        view.load(nullptr, repo.path(), "a.txt", GitConflictKind::DeletedByThem);
        QVERIFY(view.messageText().contains("your commit being replayed deleted it"));
        view.load(nullptr, repo.path(), "a.txt", GitConflictKind::AddedByThem);
        QVERIFY(view.messageText().startsWith("Only your commit being replayed"));
    }

    void binaryAndHugeFilesGoToTheWholeFilePage()
    {
        TestRepo repo;
        repo.write("b.bin", QByteArray("a\0b\n<<<<<<< x\n=======\n>>>>>>> y\n", 30));
        ConflictView view;
        view.load(nullptr, repo.path(), "b.bin", GitConflictKind::BothModified);
        QVERIFY(view.showsWholeFile());
        QVERIFY(view.messageText().contains("binary"));
        QVERIFY(view.useCurrentButton()->text().contains("keep"));

        repo.write("big.txt", QByteArray(int(ConflictView::kMaxBytes) + 1, 'x'));
        view.load(nullptr, repo.path(), "big.txt", GitConflictKind::BothModified);
        QVERIFY(view.showsWholeFile());
        QVERIFY(view.messageText().contains("too big"));

        view.load(nullptr, repo.path(), "missing.txt", GitConflictKind::BothModified);
        QVERIFY(view.showsWholeFile());
        QVERIFY(view.messageText().contains("cannot be read"));
    }

    void loadingAnotherFileStartsFresh()
    {
        TestRepo repo;
        makeTwoConflicts(repo);
        repo.write("g.txt", "<<<<<<< a\nx\n=======\ny\n>>>>>>> b\n");
        GitJobRunner runner(cli(repo.path()));
        ConflictView view;
        view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);
        view.choose(0, Choice::Ours);
        view.load(&runner, repo.path(), "g.txt", GitConflictKind::BothModified);
        QCOMPARE(view.conflictCount(), 1);
        QCOMPARE(view.settledCount(), 0);
        QCOMPARE(view.path(), QString("g.txt"));
        QVERIFY(!view.canUndo());
    }

    void destroyingTheViewWhileGitRunsIsSafe()
    {
        TestRepo repo;
        makeTwoConflicts(repo);
        GitJobRunner runner(cli(repo.path()));
        {
            ConflictView view;
            view.load(&runner, repo.path(), "f.txt", GitConflictKind::BothModified);
            view.acceptAll(Choice::Ours);
            view.save();
        }
        QTest::qWait(300);
    }
};

QTEST_MAIN(tst_ConflictView)
#include "tst_ConflictView.moc"
