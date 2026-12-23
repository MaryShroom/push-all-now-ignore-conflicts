#include "DiffView.h"
#include "GitCli.h"
#include "GitJobRunner.h"
#include "TestRepo.h"

#include <QScrollBar>
#include <QSignalSpy>
#include <QtTest>

namespace {
std::unique_ptr<GitBackend> cli(const QString &dir) { return std::make_unique<GitCli>(dir); }
} // namespace

Q_DECLARE_METATYPE(DiffView::PatchAction)

class tst_DiffView : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        TestRepo::setUpEnvironment();
        qRegisterMetaType<DiffView::PatchAction>();
    }

    // Line numbers of the "@@" lines in the view.
    static QList<size_t> hunkLines(DiffView &view)
    {
        QList<size_t> lines;
        const Rope &rope = view.textView()->rope();
        for (size_t line = 0; line < rope.lineCount(); ++line) {
            const size_t start = rope.lineStart(line);
            if (rope.lineEnd(line) - start >= 2 && rope.substr(start, 2) == "@@")
                lines << line;
        }
        return lines;
    }

    static QByteArray twoHunkFile(bool changed)
    {
        QByteArray text;
        for (int i = 0; i < 60; ++i)
            text += (changed && (i == 5 || i == 50) ? "CHANGED " : "line ") + QByteArray::number(i) + "\n";
        return text;
    }

    void showsAnUnstagedChange()
    {
        TestRepo repo;
        repo.write("a.txt", "one\ntwo\nthree\n");
        repo.commitAll("c");
        repo.write("a.txt", "one\nTWO\nthree\n");
        GitJobRunner runner(cli(repo.path()));

        DiffView view;
        view.resize(600, 300);
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged});
        QTRY_VERIFY(view.showsDiff());

        QVERIFY(view.titleText().contains("a.txt"));
        QVERIFY(view.titleText().contains("Changes"));
        QVERIFY(view.titleText().contains("+1"));
        QVERIFY(view.titleText().contains("\u22121"));

        const QString text = QString::fromStdString(view.textView()->rope().toString());
        QVERIFY(text.contains("-two\n+TWO\n"));

        // Find the removed and added lines and check their style and gutter.
        const Rope &rope = view.textView()->rope();
        size_t removed = 0, added = 0;
        for (size_t line = 0; line < rope.lineCount(); ++line) {
            const std::string t = rope.substr(rope.lineStart(line), rope.lineEnd(line) - rope.lineStart(line));
            if (t == "-two")
                removed = line;
            if (t == "+TWO")
                added = line;
        }
        const auto r = view.styleForLine(removed);
        const auto a = view.styleForLine(added);
        QVERIFY(r.background.isValid() && a.background.isValid());
        QVERIFY(r.background.red() > r.background.green()); // reddish
        QVERIFY(a.background.green() > a.background.red()); // greenish
        QCOMPARE(r.gutter.value().trimmed(), QString("2"));
        QCOMPARE(a.gutter.value().trimmed(), QString("2"));
        QVERIFY(r.gutter.value() != a.gutter.value()); // old column versus new column
        QVERIFY(view.styleForLine(0).bold); // the "diff --git" line
        QCOMPARE(view.styleForLine(0).gutter.value(), QString()); // headers have no number
    }

    void stagedSideAndUntrackedSide()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("c");
        repo.write("a.txt", "two\n");
        repo.git({"add", "a.txt"});
        repo.write("u.txt", "fresh\nfile\n");
        GitJobRunner runner(cli(repo.path()));

        DiffView view;
        view.load(&runner, {"a.txt", {}, GitDiffSide::Staged});
        QTRY_VERIFY(view.showsDiff());
        QVERIFY(view.titleText().contains("Staged"));
        QVERIFY(QString::fromStdString(view.textView()->rope().toString()).contains("+two"));

        view.load(&runner, {"u.txt", {}, GitDiffSide::Untracked});
        QTRY_VERIFY(view.titleText().contains("Untracked"));
        QTRY_VERIFY(QString::fromStdString(view.textView()->rope().toString()).contains("+fresh"));
        QVERIFY(view.titleText().contains("+2"));
    }

    void renameShowsBothNames()
    {
        TestRepo repo;
        repo.write("old.txt", "a\nb\nc\nd\n");
        repo.commitAll("c");
        repo.git({"mv", "old.txt", "new.txt"});
        GitJobRunner runner(cli(repo.path()));

        DiffView view;
        view.load(&runner, {"new.txt", "old.txt", GitDiffSide::Staged});
        QTRY_VERIFY(view.showsDiff());
        QVERIFY(view.titleText().contains("old.txt \u2192 new.txt"));
        QVERIFY(QString::fromStdString(view.textView()->rope().toString()).contains("rename from old.txt"));
    }

    void binaryFile()
    {
        TestRepo repo;
        repo.write("a.txt", "x\n");
        repo.commitAll("c");
        repo.write("b.bin", QByteArray("\0\1\2\0", 4));
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.load(&runner, {"b.bin", {}, GitDiffSide::Untracked});
        QTRY_VERIFY(view.showsDiff());
        QVERIFY(view.titleText().contains("binary"));
    }

    void noChangesShowsAMessage()
    {
        TestRepo repo;
        repo.write("a.txt", "x\n");
        repo.commitAll("c");
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged});
        QTRY_COMPARE(view.messageText(), QString("No changes"));
        QVERIFY(!view.showsDiff());
    }

    void reloadFollowsTheFile()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("c");
        repo.write("a.txt", "two\n");
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged});
        QTRY_VERIFY(view.showsDiff());

        repo.write("a.txt", "three\n");
        view.reload();
        QTRY_VERIFY(QString::fromStdString(view.textView()->rope().toString()).contains("+three"));

        repo.git({"add", "a.txt"}); // now nothing is unstaged
        view.reload();
        QTRY_VERIFY(!view.showsDiff());
        QCOMPARE(view.messageText(), QString("No changes"));
    }

    void reloadKeepsTheScrollPositionAndTheSelectionWhenNothingChanged()
    {
        TestRepo repo;
        QByteArray before, after;
        for (int i = 0; i < 400; ++i) {
            before += "line " + QByteArray::number(i) + "\n";
            after += "LINE " + QByteArray::number(i) + "\n"; // every line changes: a long diff
        }
        repo.write("a.txt", before);
        repo.commitAll("c");
        repo.write("a.txt", after);
        GitJobRunner runner(cli(repo.path()));

        DiffView view;
        view.resize(500, 200);
        view.show();
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged});
        QTRY_VERIFY(view.showsDiff());
        view.textView()->selectAll();
        view.textView()->scrollToLine(5);

        view.reload();
        QTest::qWait(300);
        QVERIFY(view.textView()->hasSelection()); // untouched: same bytes
        QCOMPARE(view.textView()->firstVisibleLine(), size_t(5));

        repo.write("a.txt", after + "one more\n");
        view.reload();
        QTRY_VERIFY(!view.textView()->hasSelection()); // new text replaced the old
        QCOMPARE(view.textView()->firstVisibleLine(), size_t(5)); // but the position stayed
    }

    void hunkButtonsOnTheUnstagedSide()
    {
        TestRepo repo;
        repo.write("a.txt", twoHunkFile(false));
        repo.commitAll("c");
        repo.write("a.txt", twoHunkFile(true));
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.resize(700, 400);
        view.show();
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged});
        QTRY_VERIFY(view.showsDiff());

        const QList<size_t> hunks = hunkLines(view);
        QCOMPARE(hunks.size(), 2);
        QCOMPARE(view.styleForLine(hunks[0]).actions, QStringList({"Stage hunk", "Discard hunk"}));
        QVERIFY(view.styleForLine(0).actions.isEmpty()); // only hunk lines have buttons
        QVERIFY(view.styleForLine(hunks[0] + 1).actions.isEmpty());

        QSignalSpy spy(&view, &DiffView::patchRequested);
        view.textView()->grab(); // paint, so the buttons have places
        const QRect stage = view.textView()->actionRect(hunks[1], 0);
        QVERIFY(stage.isValid());
        QTest::mouseClick(view.textView()->viewport(), Qt::LeftButton, {}, stage.center());
        QCOMPARE(spy.count(), 1);
        QVERIFY(spy.at(0).at(0).value<DiffView::PatchAction>() == DiffView::PatchAction::Stage);
        const QByteArray patch = spy.at(0).at(1).toByteArray();
        QVERIFY(patch.contains("+CHANGED 50"));
        QVERIFY(!patch.contains("CHANGED 5\n")); // only the second hunk
        QVERIFY(patch.startsWith("diff --git a/a.txt b/a.txt"));
        QVERIFY(!view.textView()->hasSelection()); // the click was a click on a button

        const QRect discard = view.textView()->actionRect(hunks[0], 1);
        QTest::mouseClick(view.textView()->viewport(), Qt::LeftButton, {}, discard.center());
        QCOMPARE(spy.count(), 2);
        QVERIFY(spy.at(1).at(0).value<DiffView::PatchAction>() == DiffView::PatchAction::Discard);
        QVERIFY(spy.at(1).at(1).toByteArray().contains("+CHANGED 5\n"));
    }

    void hunkButtonOnTheStagedSideUnstages()
    {
        TestRepo repo;
        repo.write("a.txt", twoHunkFile(false));
        repo.commitAll("c");
        repo.write("a.txt", twoHunkFile(true));
        repo.git({"add", "a.txt"});
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.resize(700, 400);
        view.show();
        view.load(&runner, {"a.txt", {}, GitDiffSide::Staged});
        QTRY_VERIFY(view.showsDiff());
        const QList<size_t> hunks = hunkLines(view);
        QCOMPARE(view.styleForLine(hunks[0]).actions, QStringList({"Unstage hunk"}));

        QSignalSpy spy(&view, &DiffView::patchRequested);
        view.textView()->grab();
        QTest::mouseClick(view.textView()->viewport(), Qt::LeftButton, {},
                          view.textView()->actionRect(hunks[0], 0).center());
        QCOMPARE(spy.count(), 1);
        QVERIFY(spy.at(0).at(0).value<DiffView::PatchAction>() == DiffView::PatchAction::Unstage);
    }

    void noHunkButtonsForUntrackedFiles()
    {
        TestRepo repo;
        repo.write("a.txt", "x\n");
        repo.commitAll("c");
        repo.write("u.txt", "1\n2\n");
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.resize(700, 300);
        view.show();
        view.load(&runner, {"u.txt", {}, GitDiffSide::Untracked});
        QTRY_VERIFY(view.showsDiff());
        for (size_t hunk : hunkLines(view))
            QVERIFY(view.styleForLine(hunk).actions.isEmpty());
    }

    void switchingFilesStartsAtTheTop()
    {
        TestRepo repo;
        QByteArray before, after;
        for (int i = 0; i < 300; ++i) {
            before += "line " + QByteArray::number(i) + "\n";
            after += "LINE " + QByteArray::number(i) + "\n";
        }
        repo.write("a.txt", before);
        repo.write("b.txt", before);
        repo.commitAll("c");
        repo.write("a.txt", after);
        repo.write("b.txt", after);
        GitJobRunner runner(cli(repo.path()));

        DiffView view;
        view.resize(500, 200);
        view.show();
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged});
        QTRY_VERIFY(view.showsDiff());
        view.textView()->scrollToLine(50);
        QCOMPARE(view.textView()->firstVisibleLine(), size_t(50));

        view.load(&runner, {"b.txt", {}, GitDiffSide::Unstaged});
        QTRY_VERIFY(view.titleText().contains("+300"));
        QTRY_COMPARE(view.textView()->firstVisibleLine(), size_t(0));
    }

    void aNewerRequestWins()
    {
        TestRepo repo;
        repo.write("a.txt", "a\n");
        repo.write("b.txt", "b\n");
        repo.commitAll("c");
        repo.write("a.txt", "A\n");
        repo.write("b.txt", "B\n");
        GitJobRunner runner(cli(repo.path()));

        DiffView view;
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged});
        view.load(&runner, {"b.txt", {}, GitDiffSide::Unstaged});
        QTRY_VERIFY(view.showsDiff());
        QTest::qWait(200);
        const QString text = QString::fromStdString(view.textView()->rope().toString());
        QVERIFY(text.contains("+B"));
        QVERIFY(!text.contains("+A"));
        QVERIFY(view.titleText().contains("b.txt"));
    }

    void untrackedFolderExplainsItself()
    {
        TestRepo repo;
        repo.write("a.txt", "x\n");
        repo.commitAll("c");
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.load(&runner, {"dir/", {}, GitDiffSide::Untracked});
        QVERIFY(view.messageText().contains("folder"));
        QVERIFY(!view.showsDiff());
    }

    void errorsAreShown()
    {
        TestRepo plain(false);
        GitJobRunner runner(cli(plain.path()));
        DiffView view;
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged});
        QTRY_VERIFY(view.messageText().startsWith("Could not read the diff"));
    }

    void hugeDiffIsCutAndQuick()
    {
        QByteArray raw = "diff --git a/f b/f\n--- a/f\n+++ b/f\n@@ -0,0 +1,3000000 @@\n";
        raw.reserve(60 * 1024 * 1024);
        for (int i = 0; i < 3'000'000; ++i)
            raw += "+0123456789\n";
        QVERIFY(raw.size() > DiffDocument::kMaxBytes);

        QElapsedTimer timer;
        timer.start();
        const auto doc = DiffDocument::build(raw);
        QVERIFY2(timer.elapsed() < 5000, qPrintable(QString::number(timer.elapsed())));
        QVERIFY(doc->truncated);
        QVERIFY(doc->raw.size() <= DiffDocument::kMaxBytes + 100);
        QVERIFY(doc->raw.endsWith("show in full]\n"));
        QVERIFY(doc->added() > 1'000'000);
        // The cut falls on a line break: no half line before the notice.
        QVERIFY(doc->raw.contains("\n[diff cut here"));
    }

    void smallDiffIsNotCut()
    {
        const auto doc = DiffDocument::build("diff --git a/f b/f\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n");
        QVERIFY(!doc->truncated);
        QCOMPARE(doc->added(), 1);
        QCOMPARE(doc->removed(), 1);
    }

    void destroyingTheViewWhileGitRunsIsSafe()
    {
        TestRepo repo;
        repo.write("a.txt", "a\n");
        repo.commitAll("c");
        repo.write("a.txt", "b\n");
        GitJobRunner runner(cli(repo.path()));
        {
            DiffView view;
            view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged});
        } // gone before the answer arrives
        QTest::qWait(300); // the callback must not touch the dead view
    }
};

QTEST_MAIN(tst_DiffView)
#include "tst_DiffView.moc"
