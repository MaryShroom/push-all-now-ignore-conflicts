#include "DiffView.h"
#include "GitCli.h"
#include "GitJobRunner.h"
#include "TestRepo.h"

#include <QPushButton>
#include <QTemporaryDir>
#include <QScrollBar>
#include <QSignalSpy>
#include <QtTest>

namespace {
std::unique_ptr<GitBackend> cli(const QString &dir) { return std::make_unique<GitCli>(dir); }
QByteArray sixtyLines(bool changed)
{
    QByteArray text;
    for (int i = 0; i < 60; ++i)
        text += (changed && (i == 5 || i == 50) ? "CHANGED " : "line ") + QByteArray::number(i) + "\n";
    return text;
}

// A repository with a.txt changed in two places, and that change as a patch file
// next to it (outside the work tree, as a downloaded patch would be).
struct PatchFixture {
    TestRepo repo;
    QTemporaryDir dir;
    QString patchPath;
    QByteArray patch;
    PatchFixture()
    {
        repo.write("a.txt", sixtyLines(false));
        repo.commitAll("c");
        repo.write("a.txt", sixtyLines(true));
        patch = repo.git({"diff"});
        repo.git({"checkout", "--", "."});
        patchPath = dir.path() + "/fix.patch";
        QFile f(patchPath);
        if (f.open(QIODevice::WriteOnly))
            f.write(patch);
    }
};
} // namespace

Q_DECLARE_METATYPE(DiffView::PatchAction)
Q_DECLARE_METATYPE(DiffView::PatchTask)

class tst_DiffView : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        TestRepo::setUpEnvironment();
        qRegisterMetaType<DiffView::PatchAction>();
        qRegisterMetaType<DiffView::PatchTask>();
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
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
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
        view.load(&runner, {"a.txt", {}, GitDiffSide::Staged, {}});
        QTRY_VERIFY(view.showsDiff());
        QVERIFY(view.titleText().contains("Staged"));
        QVERIFY(QString::fromStdString(view.textView()->rope().toString()).contains("+two"));

        view.load(&runner, {"u.txt", {}, GitDiffSide::Untracked, {}});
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
        view.load(&runner, {"new.txt", "old.txt", GitDiffSide::Staged, {}});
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
        view.load(&runner, {"b.bin", {}, GitDiffSide::Untracked, {}});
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
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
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
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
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
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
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
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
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
        view.load(&runner, {"a.txt", {}, GitDiffSide::Staged, {}});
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

    // ---- patch files
    void aPatchFileIsShownLikeADiff()
    {
        PatchFixture fx;
        QVERIFY(!fx.patch.isEmpty());
        DiffView view;
        view.resize(700, 400);
        view.show();
        view.showPatchFile(fx.patchPath);
        QVERIFY(view.isPatchFile());
        QVERIFY(view.showsDiff());
        QVERIFY(view.titleText().contains("fix.patch"));
        QVERIFY(view.titleText().contains("Patch"));
        QVERIFY(view.titleText().contains("1 file"));
        QVERIFY(view.titleText().contains("+2"));
        QCOMPARE(QString::fromStdString(view.textView()->rope().toString()).toUtf8(), fx.patch);
        QCOMPARE(hunkLines(view).size(), 2);
        // the buttons above it
        for (const char *name : {"patchCheck", "patchApply", "patchApplyStage", "patchRevert", "patchEdit"}) {
            auto *button = view.findChild<QPushButton *>(name);
            QVERIFY2(button, name);
            QVERIFY2(button->isVisible(), name);
            QVERIFY2(button->isEnabled(), name);
        }
        QCOMPARE(view.styleForLine(hunkLines(view)[0]).actions, QStringList({"Apply hunk", "Stage hunk"}));
    }
    void patchButtonsSendTheWholePatch()
    {
        PatchFixture fx;
        DiffView view;
        view.show();
        view.showPatchFile(fx.patchPath);
        QSignalSpy spy(&view, &DiffView::patchTaskRequested);
        const std::pair<const char *, DiffView::PatchTask> buttons[] = {
            {"patchCheck", DiffView::PatchTask::Check},
            {"patchApply", DiffView::PatchTask::Apply},
            {"patchApplyStage", DiffView::PatchTask::ApplyAndStage},
            {"patchRevert", DiffView::PatchTask::Revert},
        };
        int n = 0;
        for (const auto &[name, task] : buttons) {
            view.findChild<QPushButton *>(name)->click();
            QCOMPARE(spy.count(), ++n);
            QVERIFY(spy.last().at(0).value<DiffView::PatchTask>() == task);
            QCOMPARE(spy.last().at(1).toByteArray(), fx.patch);
            QCOMPARE(spy.last().at(2).toString(), QString("fix.patch"));
        }
        QSignalSpy edit(&view, &DiffView::editAsTextRequested);
        view.findChild<QPushButton *>("patchEdit")->click();
        QCOMPARE(edit.count(), 1);
        QCOMPARE(edit.first().first().toString(), fx.patchPath);
    }
    void patchHunkButtonsApplyOrStageJustThatHunk()
    {
        PatchFixture fx;
        DiffView view;
        view.resize(700, 400);
        view.show();
        view.showPatchFile(fx.patchPath);
        const QList<size_t> hunks = hunkLines(view);
        QSignalSpy spy(&view, &DiffView::patchRequested);
        view.textView()->grab();
        QTest::mouseClick(view.textView()->viewport(), Qt::LeftButton, {}, view.textView()->actionRect(hunks[1], 0).center());
        QCOMPARE(spy.count(), 1);
        QVERIFY(spy.at(0).at(0).value<DiffView::PatchAction>() == DiffView::PatchAction::Apply);
        const QByteArray second = spy.at(0).at(1).toByteArray();
        QVERIFY(second.contains("+CHANGED 50"));
        QVERIFY(!second.contains("CHANGED 5\n"));
        QTest::mouseClick(view.textView()->viewport(), Qt::LeftButton, {}, view.textView()->actionRect(hunks[0], 1).center());
        QCOMPARE(spy.count(), 2);
        QVERIFY(spy.at(1).at(0).value<DiffView::PatchAction>() == DiffView::PatchAction::Stage);
        QVERIFY(spy.at(1).at(1).toByteArray().contains("+CHANGED 5\n"));
        // and what they send really applies, to the files and to the index
        GitCli git(fx.repo.path());
        QVERIFY(git.applyToWorktree(spy.at(0).at(1).toByteArray(), GitPatchDirection::Apply));
        QVERIFY(git.applyToIndex(spy.at(1).at(1).toByteArray(), GitPatchDirection::Apply));
        QVERIFY(fx.repo.read("a.txt").contains("CHANGED 50"));
        QVERIFY(!fx.repo.read("a.txt").contains("CHANGED 5\n"));
        QVERIFY(git.diff({}, GitDiffSide::Staged).value().contains("+CHANGED 5\n"));
    }
    void patchLineButtonsFollowTheSelection()
    {
        PatchFixture fx;
        DiffView view;
        view.resize(700, 400);
        view.show();
        view.showPatchFile(fx.patchPath);
        QPushButton *apply = buttonWith(view, "Apply lines");
        QVERIFY(apply);
        QVERIFY(!apply->isEnabled());
        const size_t added = lineWith(view, "+CHANGED 5");
        const size_t removed = lineWith(view, "-line 5");
        QVERIFY(added != SIZE_MAX && removed != SIZE_MAX);
        selectLines(view, removed, added);
        QTRY_COMPARE(apply->text(), QString("Apply 2 lines"));
        QPushButton *stage = buttonWith(view, "Stage 2");
        QVERIFY(stage);
        QSignalSpy spy(&view, &DiffView::patchRequested);
        apply->click();
        QCOMPARE(spy.count(), 1);
        QVERIFY(spy.at(0).at(0).value<DiffView::PatchAction>() == DiffView::PatchAction::Apply);
        QVERIFY(spy.at(0).at(1).toByteArray().contains("+CHANGED 5\n"));
        QVERIFY(!spy.at(0).at(1).toByteArray().contains("CHANGED 50"));
        QVERIFY(spy.at(0).at(2).toString() == "2 lines");
        stage->click();
        QCOMPARE(spy.count(), 2);
        QVERIFY(spy.at(1).at(0).value<DiffView::PatchAction>() == DiffView::PatchAction::Stage);
        GitCli git(fx.repo.path()); // only the chosen lines apply, to the files
        QVERIFY(git.applyToWorktree(spy.at(0).at(1).toByteArray(), GitPatchDirection::Apply));
        QVERIFY(fx.repo.read("a.txt").contains("CHANGED 5\n"));
        QVERIFY(!fx.repo.read("a.txt").contains("CHANGED 50"));
    }
    void applyingOnlyTheAddedLineKeepsTheOldOne()
    {
        PatchFixture fx;
        DiffView view;
        view.resize(700, 400);
        view.show();
        view.showPatchFile(fx.patchPath);
        selectLines(view, lineWith(view, "+CHANGED 5"), lineWith(view, "+CHANGED 5"));
        QPushButton *apply = buttonWith(view, "Apply 1 line");
        QTRY_VERIFY(apply);
        QSignalSpy spy(&view, &DiffView::patchRequested);
        apply->click();
        QCOMPARE(spy.count(), 1);
        // the removed line was not chosen, so it stays where it is: apply must not fail on it
        GitCli git(fx.repo.path());
        const auto result = git.applyToWorktree(spy.at(0).at(1).toByteArray(), GitPatchDirection::Apply);
        QVERIFY2(result, result ? "" : qPrintable(result.error().message));
        const QByteArray text = fx.repo.read("a.txt");
        QVERIFY(text.contains("line 5\n"));
        QVERIFY(text.contains("CHANGED 5\n"));
        QVERIFY(!text.contains("CHANGED 50"));
    }
    void patchButtonsAreOffWithoutARepository()
    {
        PatchFixture fx;
        DiffView view;
        view.resize(700, 400);
        view.show();
        view.setPatchApplyEnabled(false);
        view.showPatchFile(fx.patchPath);
        QVERIFY(view.showsDiff()); // still readable
        for (const char *name : {"patchCheck", "patchApply", "patchApplyStage", "patchRevert"}) {
            QVERIFY2(!view.findChild<QPushButton *>(name)->isEnabled(), name);
            QVERIFY2(view.findChild<QPushButton *>(name)->toolTip().contains("repository"), name);
        }
        QVERIFY(view.findChild<QPushButton *>("patchEdit")->isEnabled()); // text is always there
        QVERIFY(view.styleForLine(hunkLines(view)[0]).actions.isEmpty());
        QVERIFY(!buttonWith(view, "Apply lines"));
        QSignalSpy spy(&view, &DiffView::patchTaskRequested);
        view.findChild<QPushButton *>("patchApply")->click();
        QCOMPARE(spy.count(), 0);
        view.setPatchApplyEnabled(true); // a folder was opened
        QVERIFY(view.findChild<QPushButton *>("patchApply")->isEnabled());
        QCOMPARE(view.styleForLine(hunkLines(view)[0]).actions.size(), 2);
    }
    void patchFilesThatAreNotPatchesSaySo()
    {
        QTemporaryDir dir;
        auto write = [&](const char *name, const QByteArray &content) {
            QFile f(dir.path() + "/" + name);
            if (f.open(QIODevice::WriteOnly))
                f.write(content);
            return dir.path() + "/" + name;
        };
        DiffView view;
        view.show();
        view.showPatchFile(write("notes.patch", "just some notes\nabout a change\n"));
        QVERIFY(!view.showsDiff());
        QVERIFY2(view.messageText().contains("No diff"), qPrintable(view.messageText()));
        QVERIFY(view.findChild<QPushButton *>("patchEdit")->isVisible());
        QVERIFY(!view.findChild<QPushButton *>("patchApply")->isEnabled());

        view.showPatchFile(write("empty.diff", ""));
        QVERIFY(view.messageText().contains("empty"));

        view.showPatchFile(dir.path() + "/missing.patch");
        QVERIFY2(view.messageText().contains("Cannot read"), qPrintable(view.messageText()));
    }
    void aHugePatchIsCutAndCannotBeApplied()
    {
        QTemporaryDir dir;
        QFile f(dir.path() + "/huge.patch");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("diff --git a/x b/x\n--- a/x\n+++ b/x\n@@ -1,1000000 +1,1000000 @@\n");
        const QByteArray line(63, 'x');
        const QByteArray block = (" " + line + "\n").repeated(1024);
        for (qint64 written = 0; written < DiffDocument::kMaxBytes + 1024 * 1024; written += block.size())
            f.write(block);
        f.close();
        DiffView view;
        view.resize(700, 400);
        view.show();
        view.showPatchFile(f.fileName());
        QVERIFY(view.showsDiff());
        QVERIFY(view.titleText().contains("cut"));
        for (const char *name : {"patchCheck", "patchApply", "patchApplyStage", "patchRevert"}) {
            QVERIFY2(!view.findChild<QPushButton *>(name)->isEnabled(), name);
            QVERIFY2(view.findChild<QPushButton *>(name)->toolTip().contains("too big"), name);
        }
        QVERIFY(view.styleForLine(hunkLines(view)[0]).actions.isEmpty());
        QVERIFY(view.findChild<QPushButton *>("patchEdit")->isEnabled());
    }
    void aMailedPatchKeepsItsHeaderAndStillParses()
    {
        TestRepo repo;
        repo.write("a.txt", "one\ntwo\n");
        repo.commitAll("first");
        repo.write("a.txt", "one\nTWO\n");
        repo.commitAll("Shout two");
        const QByteArray mail = repo.git({"format-patch", "-1", "--stdout"});
        QVERIFY(mail.startsWith("From "));
        QTemporaryDir dir;
        QFile f(dir.path() + "/0001.patch");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(mail);
        f.close();
        DiffView view;
        view.show();
        view.showPatchFile(f.fileName());
        QVERIFY(view.showsDiff());
        QVERIFY(QString::fromStdString(view.textView()->rope().toString()).contains("Subject: [PATCH] Shout two"));
        QCOMPARE(hunkLines(view).size(), 1);
        QVERIFY(view.titleText().contains("1 file"));
    }
    void aChangedPatchFileIsReadAgain()
    {
        PatchFixture fx;
        DiffView view;
        view.show();
        view.showPatchFile(fx.patchPath);
        QVERIFY(view.titleText().contains("+2"));
        {
            QFile f(fx.patchPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            // truncated: the file is empty now
        }
        view.reload();
        QVERIFY(!view.showsDiff()); // now empty
        QVERIFY(view.messageText().contains("empty"));
        {
            QFile f(fx.patchPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(fx.patch);
        }
        view.reload();
        QVERIFY(view.showsDiff());
        QCOMPARE(QString::fromStdString(view.textView()->rope().toString()).toUtf8(), fx.patch);
    }
    void gitDiffViewsHaveNoPatchButtons()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("c");
        repo.write("a.txt", "two\n");
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.show();
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
        QTRY_VERIFY(view.showsDiff());
        QVERIFY(!view.isPatchFile());
        QVERIFY(!view.findChild<QPushButton *>("patchApply")->isVisible());
        QVERIFY(view.styleForLine(lineWith(view, "@@ -1 +1 @@")).actions.contains("Stage hunk"));
    }

    static QPushButton *buttonWith(DiffView &view, const QString &startsWith)
    {
        for (auto *b : view.findChildren<QPushButton *>()) {
            if (b->text().startsWith(startsWith) && b->isVisible())
                return b;
        }
        return nullptr;
    }
    // Selects whole lines first..last (view line numbers), the way a drag over them would.
    static void selectLines(DiffView &view, size_t first, size_t last, bool throughNextLineStart = false)
    {
        const Rope &rope = view.textView()->rope();
        const size_t end = throughNextLineStart ? rope.lineStart(last + 1) : rope.lineEnd(last);
        view.textView()->select(rope.lineStart(first), end);
    }
    static size_t lineWith(DiffView &view, const QByteArray &text)
    {
        const Rope &rope = view.textView()->rope();
        for (size_t l = 0; l < rope.lineCount(); ++l) {
            if (rope.substr(rope.lineStart(l), rope.lineEnd(l) - rope.lineStart(l)) == text.toStdString())
                return l;
        }
        return SIZE_MAX;
    }

    void lineButtonsFollowTheSelection()
    {
        TestRepo repo;
        repo.write("a.txt", twoHunkFile(false));
        repo.commitAll("c");
        repo.write("a.txt", twoHunkFile(true));
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.resize(700, 400);
        view.show();
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
        QTRY_VERIFY(view.showsDiff());

        QPushButton *stage = buttonWith(view, "Stage");
        QPushButton *discard = buttonWith(view, "Discard");
        QVERIFY(stage);
        QVERIFY(discard);
        QVERIFY(!stage->isEnabled()); // nothing selected
        QVERIFY(!discard->isEnabled());

        const size_t removed = lineWith(view, "-line 5");
        const size_t added = lineWith(view, "+CHANGED 5");
        QVERIFY(removed != SIZE_MAX && added == removed + 1);
        selectLines(view, removed, removed);
        QTRY_COMPARE(stage->text(), QString("Stage 1 line"));
        QVERIFY(stage->isEnabled());
        selectLines(view, removed, added);
        QCOMPARE(stage->text(), QString("Stage 2 lines"));
        QCOMPARE(discard->text(), QString("Discard 2 lines"));

        // Only context selected: nothing to act on.
        const size_t context = removed - 1;
        selectLines(view, context, context);
        QVERIFY(!stage->isEnabled());
        QCOMPARE(stage->text(), QString("Stage lines"));

        // A selection that ends at the start of the next line does not include that line.
        selectLines(view, context, removed - 1, true);
        QVERIFY(!stage->isEnabled());
        selectLines(view, removed, removed, true);
        QCOMPARE(stage->text(), QString("Stage 1 line"));
        view.textView()->clearSelection();
        QVERIFY(!stage->isEnabled());
    }

    void stagingSelectedLinesSendsAPatchWithJustThem()
    {
        TestRepo repo;
        repo.write("a.txt", twoHunkFile(false));
        repo.commitAll("c");
        repo.write("a.txt", twoHunkFile(true));
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.resize(700, 400);
        view.show();
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
        QTRY_VERIFY(view.showsDiff());

        QSignalSpy spy(&view, &DiffView::patchRequested);
        selectLines(view, lineWith(view, "+CHANGED 50"), lineWith(view, "+CHANGED 50"));
        buttonWith(view, "Stage")->click();
        QCOMPARE(spy.count(), 1);
        QVERIFY(spy.at(0).at(0).value<DiffView::PatchAction>() == DiffView::PatchAction::Stage);
        const QByteArray patch = spy.at(0).at(1).toByteArray();
        QCOMPARE(spy.at(0).at(2).toString(), QString("1 line"));
        QVERIFY(patch.contains("+CHANGED 50\n"));
        QVERIFY(patch.contains("\n line 50\n")); // the replaced line is context now
        QVERIFY(!patch.contains("-line 50\n"));
        QVERIFY(!patch.contains("CHANGED 5\n"));

        // Across both hunks, and for discard.
        selectLines(view, lineWith(view, "-line 5"), lineWith(view, "+CHANGED 50"));
        buttonWith(view, "Discard")->click();
        QCOMPARE(spy.count(), 2);
        QVERIFY(spy.at(1).at(0).value<DiffView::PatchAction>() == DiffView::PatchAction::Discard);
        QCOMPARE(spy.at(1).at(2).toString(), QString("4 lines"));
        const QByteArray both = spy.at(1).at(1).toByteArray();
        QVERIFY(both.contains("+CHANGED 5\n") && both.contains("+CHANGED 50\n"));
        QCOMPARE(both.count("\n@@"), 2);

        // Discard works on the new side too: the unchosen "-" line is not in the file.
        const size_t only = lineWith(view, "+CHANGED 5");
        selectLines(view, only, only);
        buttonWith(view, "Discard")->click();
        QCOMPARE(spy.count(), 3);
        const QByteArray one = spy.at(2).at(1).toByteArray();
        QVERIFY(one.contains("+CHANGED 5\n"));
        QVERIFY(!one.contains("\n line 5\n"));
    }

    void stagedSideOffersUnstageLinesOnly()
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
        view.load(&runner, {"a.txt", {}, GitDiffSide::Staged, {}});
        QTRY_VERIFY(view.showsDiff());
        QVERIFY(buttonWith(view, "Unstage"));
        QVERIFY(!buttonWith(view, "Discard")); // the working tree is not involved
        QSignalSpy spy(&view, &DiffView::patchRequested);
        const size_t line = lineWith(view, "+CHANGED 5");
        selectLines(view, line, line);
        buttonWith(view, "Unstage")->click();
        QCOMPARE(spy.count(), 1);
        QVERIFY(spy.at(0).at(0).value<DiffView::PatchAction>() == DiffView::PatchAction::Unstage);
        // Unchosen "-" line is gone from a reverse patch: only the "+" line and context remain.
        const QByteArray patch = spy.at(0).at(1).toByteArray();
        QVERIFY(!patch.contains("-line 5\n"));
        QVERIFY(!patch.contains("\n line 5\n")); // it would be context in a forward patch
        QVERIFY(patch.contains("+CHANGED 5\n"));
    }

    void noLineButtonsForUntrackedFiles()
    {
        TestRepo repo;
        repo.write("a.txt", "x\n");
        repo.commitAll("c");
        repo.write("u.txt", "1\n2\n");
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.resize(700, 300);
        view.show();
        view.load(&runner, {"u.txt", {}, GitDiffSide::Untracked, {}});
        QTRY_VERIFY(view.showsDiff());
        QVERIFY(!buttonWith(view, "Stage"));
        QVERIFY(!buttonWith(view, "Discard"));
    }

    void aWholeNewFileCannotBeSplitByLines()
    {
        TestRepo repo;
        repo.write("a.txt", "x\n");
        repo.commitAll("c");
        repo.write("n.txt", "1\n2\n3\n");
        repo.git({"add", "n.txt"});
        GitJobRunner runner(cli(repo.path()));
        DiffView view;
        view.resize(700, 300);
        view.show();
        view.load(&runner, {"n.txt", {}, GitDiffSide::Staged, {}});
        QTRY_VERIFY(view.showsDiff());
        QSignalSpy spy(&view, &DiffView::patchRequested);
        const size_t one = lineWith(view, "+2");
        selectLines(view, one, one);
        buttonWith(view, "Unstage")->click();
        QCOMPARE(spy.count(), 0); // refused: use the hunk button for the whole file
        selectLines(view, lineWith(view, "+1"), lineWith(view, "+3"));
        buttonWith(view, "Unstage")->click();
        QCOMPARE(spy.count(), 1);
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
        view.load(&runner, {"u.txt", {}, GitDiffSide::Untracked, {}});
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
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
        QTRY_VERIFY(view.showsDiff());
        view.textView()->scrollToLine(50);
        QCOMPARE(view.textView()->firstVisibleLine(), size_t(50));

        view.load(&runner, {"b.txt", {}, GitDiffSide::Unstaged, {}});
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
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
        view.load(&runner, {"b.txt", {}, GitDiffSide::Unstaged, {}});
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
        view.load(&runner, {"dir/", {}, GitDiffSide::Untracked, {}});
        QVERIFY(view.messageText().contains("folder"));
        QVERIFY(!view.showsDiff());
    }

    void errorsAreShown()
    {
        TestRepo plain(false);
        GitJobRunner runner(cli(plain.path()));
        DiffView view;
        view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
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

    void showsACommitReadOnly()
    {
        TestRepo repo;
        repo.write("a.txt", "one\ntwo\n");
        repo.write("b.txt", "bee\n");
        repo.commitAll("first");
        repo.write("a.txt", "one\nTWO\n");
        repo.write("b.txt", "bee\nbuzz\n");
        repo.commitAll("second");
        const QString head = QString::fromUtf8(repo.git({"rev-parse", "HEAD"}).trimmed());
        GitJobRunner runner(cli(repo.path()));

        DiffView view;
        view.resize(600, 300);
        view.load(&runner, {QString(), {}, GitDiffSide::Commit, head});
        QTRY_VERIFY(view.showsDiff());

        // An empty path means every file of the commit.
        const QString text = QString::fromStdString(view.textView()->rope().toString());
        QVERIFY(text.contains("+TWO"));
        QVERIFY(text.contains("+buzz"));
        QVERIFY(view.titleText().contains("Commit"));
        QVERIFY(view.titleText().contains(head.left(10)));

        // Read only: no stage or revert buttons, and no line actions.
        QVERIFY(hunkLines(view).size() == 2);
        QSignalSpy spy(&view, &DiffView::patchRequested);
        view.textView()->selectAll();
        QTest::keyClick(view.textView(), Qt::Key_Return);
        QCOMPARE(spy.count(), 0);
        for (QPushButton *button : view.findChildren<QPushButton *>())
            QVERIFY2(!button->isVisible(), qPrintable(button->text()));
    }

    void aCommitCanBeLimitedToOneFile()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.write("b.txt", "bee\n");
        repo.commitAll("first");
        repo.write("a.txt", "two\n");
        repo.write("b.txt", "buzz\n");
        repo.commitAll("second");
        const QString head = QString::fromUtf8(repo.git({"rev-parse", "HEAD"}).trimmed());
        GitJobRunner runner(cli(repo.path()));

        DiffView view;
        view.load(&runner, {"b.txt", {}, GitDiffSide::Commit, head});
        QTRY_VERIFY(view.showsDiff());
        const QString text = QString::fromStdString(view.textView()->rope().toString());
        QVERIFY(text.contains("+buzz"));
        QVERIFY(!text.contains("+two"));
    }

    void anEmptyCommitSaysSo()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("first");
        repo.git({"commit", "-q", "--allow-empty", "-m", "nothing"});
        const QString head = QString::fromUtf8(repo.git({"rev-parse", "HEAD"}).trimmed());
        GitJobRunner runner(cli(repo.path()));

        DiffView view;
        view.load(&runner, {QString(), {}, GitDiffSide::Commit, head});
        QTRY_VERIFY(view.messageText().contains("changes no files"));
    }

    void aBadRevisionIsAnErrorNotAnOption()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("first");
        GitJobRunner runner(cli(repo.path()));

        DiffView view;
        view.load(&runner, {QString(), {}, GitDiffSide::Commit, "--output=/tmp/should-not-exist-panic"});
        QTRY_VERIFY(!view.messageText().isEmpty());
        QVERIFY(!QFileInfo::exists("/tmp/should-not-exist-panic"));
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
            view.load(&runner, {"a.txt", {}, GitDiffSide::Unstaged, {}});
        } // gone before the answer arrives
        QTest::qWait(300); // the callback must not touch the dead view
    }
};

QTEST_MAIN(tst_DiffView)
#include "tst_DiffView.moc"
