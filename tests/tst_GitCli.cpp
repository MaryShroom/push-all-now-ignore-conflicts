#include "GitCli.h"
#include "TestRepo.h"

#include <QtTest>

#include <chrono>
#include <thread>

class tst_GitCli : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { TestRepo::setUpEnvironment(); }

    void repoRootFromSubfolder()
    {
        TestRepo repo;
        repo.write("a/b/file.txt", "x");
        GitCli git(repo.file("a/b"));
        const auto root = git.repoRoot();
        QVERIFY(root);
        QCOMPARE(root.value(), repo.path());
    }

    void notARepository()
    {
        TestRepo plain(false);
        GitCli git(plain.path());
        const auto root = git.repoRoot();
        QVERIFY(!root);
        QCOMPARE(root.error().kind, GitErrorKind::NotARepository);
        QVERIFY(!git.status());
        QCOMPARE(git.status().error().kind, GitErrorKind::NotARepository);
    }

    void gitNotFound()
    {
        TestRepo repo;
        GitCli git(repo.path(), "/nonexistent/git-binary");
        const auto root = git.repoRoot();
        QVERIFY(!root);
        QCOMPARE(root.error().kind, GitErrorKind::GitNotFound);
    }

    void statusFollowsTheWorkingTree()
    {
        TestRepo repo;
        repo.write("tracked.txt", "1\n");
        repo.commitAll("first");
        GitCli git(repo.path());

        auto status = git.status();
        QVERIFY(status);
        QCOMPARE(status.value().branch.head, QString("main"));
        QVERIFY(status.value().entries.isEmpty());

        repo.write("tracked.txt", "2\n");
        repo.write("new.txt", "n\n");
        status = git.status();
        QVERIFY(status);
        QCOMPARE(status.value().entries.size(), 2);
        QCOMPARE(status.value().entries[0].path, QString("tracked.txt"));
        QCOMPARE(status.value().entries[0].worktree, GitFileState::Modified);
        QVERIFY(status.value().entries[1].untracked);
    }

    void statusFromSubfolderHasRootRelativePaths()
    {
        TestRepo repo;
        repo.write("sub/x.txt", "1");
        repo.commitAll("c");
        repo.write("sub/x.txt", "2");
        GitCli git(repo.file("sub"));
        const auto status = git.status();
        QVERIFY(status);
        QCOMPARE(status.value().entries.size(), 1);
        QCOMPARE(status.value().entries[0].path, QString("sub/x.txt"));
    }

    void statusOfAnEmptyRepository()
    {
        TestRepo repo;
        GitCli git(repo.path());
        const auto status = git.status();
        QVERIFY(status);
        QVERIFY(status.value().branch.oid.isEmpty());
        QCOMPARE(status.value().branch.head, QString("main"));
    }

    void backgroundStatusDoesNotTouchTheIndex()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.commitAll("c");
        // Make the index stale: same content, new timestamp. A normal
        // `git status` would refresh the index; ours must not.
        QFile f(repo.file("a.txt"));
        QVERIFY(f.open(QIODevice::ReadWrite));
        f.setFileTime(QDateTime::currentDateTime().addSecs(-3600), QFileDevice::FileModificationTime);
        f.close();
        const QFileInfo index(repo.file(".git/index"));
        const QDateTime before = index.lastModified();
        const qint64 sizeBefore = index.size();
        QTest::qWait(20);

        GitCli git(repo.path());
        QVERIFY(git.status());
        QCOMPARE(QFileInfo(repo.file(".git/index")).lastModified(), before);
        QCOMPARE(QFileInfo(repo.file(".git/index")).size(), sizeBefore);
        QVERIFY(!QFileInfo::exists(repo.file(".git/index.lock")));
    }

    void stageUnstageCommit()
    {
        TestRepo repo;
        GitCli git(repo.path());
        repo.write("a.txt", "1");

        // Before the first commit, where `git restore --staged` would fail.
        QVERIFY(git.stage({"a.txt"}));
        QCOMPARE(git.status().value().entries[0].index, GitFileState::Added);
        QVERIFY(git.unstage({"a.txt"}));
        QVERIFY(git.status().value().entries[0].untracked);

        QVERIFY(git.stage({"a.txt"}));
        const auto commit = git.commit("first\n\nbody", false);
        QVERIFY2(commit, qPrintable(commit ? QString() : commit.error().message));
        QVERIFY(git.status().value().entries.isEmpty());
        QVERIFY(repo.git({"log", "-1", "--format=%B"}).startsWith("first\n\nbody"));

        repo.write("a.txt", "2");
        QVERIFY(git.stage({"a.txt"}));
        QVERIFY(git.unstage({"a.txt"}));
        const auto entry = git.status().value().entries[0];
        QCOMPARE(entry.index, GitFileState::Unmodified);
        QCOMPARE(entry.worktree, GitFileState::Modified);

        QVERIFY(git.stage({"a.txt"}));
        QVERIFY(git.commit("second", true)); // amend replaces the message
        QCOMPARE(repo.git({"rev-list", "--count", "HEAD"}).trimmed(), QByteArray("1"));
        QVERIFY(repo.git({"log", "-1", "--format=%s"}).startsWith("second"));
    }

    void commitWithNothingStagedFails()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.commitAll("c");
        GitCli git(repo.path());
        const auto result = git.commit("again", false);
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::CommandFailed);
        QVERIFY(result.error().exitCode > 0);
        QVERIFY(!result.error().message.isEmpty());
    }

    void lastCommitMessageIsTheWholeMessage()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        GitCli git(repo.path());
        QVERIFY(!git.lastCommitMessage()); // no commits yet
        QVERIFY(git.stage({"a.txt"}));
        QVERIFY(git.commit(QString::fromUtf8("subject \u00E9\n\nbody line 1\nbody line 2\n\n\n"), false));
        const auto message = git.lastCommitMessage();
        QVERIFY(message);
        QCOMPARE(message.value(), QString::fromUtf8("subject \u00E9\n\nbody line 1\nbody line 2"));
    }

    void amendWithNothingStagedOnlyChangesTheMessage()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.commitAll("old message");
        const QByteArray before = repo.git({"rev-parse", "HEAD^{tree}"});
        GitCli git(repo.path());
        QVERIFY(git.commit("new message", true));
        QCOMPARE(repo.git({"rev-parse", "HEAD^{tree}"}), before);
        QCOMPARE(repo.git({"rev-list", "--count", "HEAD"}).trimmed(), QByteArray("1"));
        QCOMPARE(git.lastCommitMessage().value(), QString("new message"));
    }

    void amendBeforeTheFirstCommitFails()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        GitCli git(repo.path());
        QVERIFY(git.stage({"a.txt"}));
        QVERIFY(!git.commit("x", true));
    }

    void emptyMessageIsRefused()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        GitCli git(repo.path());
        QVERIFY(git.stage({"a.txt"}));
        QVERIFY(!git.commit("", false));
        QVERIFY(!git.commit("  \n\n", false));
        QVERIFY(repo.git({"rev-list", "--all", "--count"}).trimmed() == "0");
    }

    void hookOutputComesBackOnSuccess()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.write(".git/hooks/pre-commit", "#!/bin/sh\necho 'lint: all good' >&2\necho 'lint says hello'\nexit 0\n");
        QFile::setPermissions(repo.file(".git/hooks/pre-commit"), QFile::permissions(repo.file(".git/hooks/pre-commit")) | QFile::ExeOwner);
        GitCli git(repo.path());
        QVERIFY(git.stage({"a.txt"}));
        const auto result = git.commit("with hook", false);
        QVERIFY(result);
        QVERIFY2((result.value().stderrText + result.value().stdoutText).contains("lint: all good"),
                 qPrintable(result.value().stderrText));
        QVERIFY((result.value().stderrText + result.value().stdoutText).contains("lint says hello"));
        QVERIFY(result.value().stdoutText.contains("with hook")); // git's own summary
    }

    void failingHookStopsTheCommitAndExplainsWhy()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.write(".git/hooks/pre-commit", "#!/bin/sh\necho 'error: trailing whitespace in a.txt' >&2\nexit 1\n");
        QFile::setPermissions(repo.file(".git/hooks/pre-commit"), QFile::permissions(repo.file(".git/hooks/pre-commit")) | QFile::ExeOwner);
        GitCli git(repo.path());
        QVERIFY(git.stage({"a.txt"}));
        const auto result = git.commit("blocked", false);
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::CommandFailed);
        QVERIFY(result.error().stderrText.contains("trailing whitespace in a.txt"));
        QCOMPARE(repo.git({"rev-list", "--all", "--count"}).trimmed(), QByteArray("0"));
    }

    void commitMsgHookCanRejectTheMessage()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.write(".git/hooks/commit-msg", "#!/bin/sh\ngrep -q '^feat:' \"$1\" || { echo 'message must start with feat:' >&2; exit 1; }\n");
        QFile::setPermissions(repo.file(".git/hooks/commit-msg"), QFile::permissions(repo.file(".git/hooks/commit-msg")) | QFile::ExeOwner);
        GitCli git(repo.path());
        QVERIFY(git.stage({"a.txt"}));
        const auto bad = git.commit("oops", false);
        QVERIFY(!bad);
        QVERIFY(bad.error().stderrText.contains("must start with feat:"));
        QVERIFY(git.commit("feat: ok", false));
    }

    void missingIdentityIsRecognisedAndFixable()
    {
        // The global config is a scratch file, so a bug that writes to it cannot
        // touch the real one (or /dev/null, which is what the other tests point at).
        QTemporaryDir globalDir;
        const QString globalFile = globalDir.filePath("gitconfig");
        struct EnvGuard {
            QList<QPair<QByteArray, QByteArray>> saved;
            ~EnvGuard()
            {
                for (const auto &[name, value] : saved) {
                    if (value.isNull())
                        qunsetenv(name.constData());
                    else
                        qputenv(name.constData(), value);
                }
            }
        } guard;
        for (const char *name : {"GIT_AUTHOR_NAME", "GIT_AUTHOR_EMAIL", "GIT_COMMITTER_NAME",
                                 "GIT_COMMITTER_EMAIL", "EMAIL"}) {
            guard.saved.append({name, qEnvironmentVariableIsSet(name) ? qgetenv(name) : QByteArray()});
            qunsetenv(name);
        }
        guard.saved.append({"GIT_CONFIG_GLOBAL", qgetenv("GIT_CONFIG_GLOBAL")});
        qputenv("GIT_CONFIG_GLOBAL", globalFile.toUtf8());

        TestRepo repo;
        repo.git({"config", "user.useConfigOnly", "true"}); // never guess from the hostname
        repo.write("a.txt", "1");
        GitCli git(repo.path());
        QVERIFY(git.stage({"a.txt"}));

        const auto refused = git.commit("no identity", false);
        QVERIFY(!refused);
        QCOMPARE(refused.error().kind, GitErrorKind::IdentityMissing);
        QCOMPARE(repo.git({"rev-list", "--all", "--count"}).trimmed(), QByteArray("0"));

        QVERIFY(!git.setIdentity("", "a@b.c", false));
        QVERIFY(!git.setIdentity("-x", "a@b.c", false));
        QVERIFY(!git.setIdentity("Ada", "-a@b.c", false));

        QVERIFY(git.setIdentity("Ada Lovelace", "ada@example.com", false));
        QVERIFY(git.commit("with identity", false));
        QCOMPARE(QString::fromUtf8(repo.git({"log", "-1", "--format=%an <%ae>"}).trimmed()),
                 QString("Ada Lovelace <ada@example.com>"));
        QVERIFY(!QFileInfo::exists(globalFile)); // a repository-only identity stays out of the global file
    }

    void missingCommitterIdentityIsRecognisedToo()
    {
        const QByteArray name = qgetenv("GIT_COMMITTER_NAME"), email = qgetenv("GIT_COMMITTER_EMAIL");
        const QByteArray mail = qgetenv("EMAIL");
        qunsetenv("GIT_COMMITTER_NAME");
        qunsetenv("GIT_COMMITTER_EMAIL");
        qunsetenv("EMAIL");

        TestRepo repo; // the author comes from GIT_AUTHOR_*, the committer from nowhere
        repo.git({"config", "user.useConfigOnly", "true"});
        repo.write("a.txt", "1");
        GitCli git(repo.path());
        QVERIFY(git.stage({"a.txt"}));
        const auto result = git.commit("x", false);
        qputenv("GIT_COMMITTER_NAME", name);
        qputenv("GIT_COMMITTER_EMAIL", email);
        if (!mail.isNull())
            qputenv("EMAIL", mail);
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::IdentityMissing);
        QVERIFY(result.error().stderrText.contains("Committer identity unknown"));
    }

    void globalIdentityGoesToTheGlobalFile()
    {
        QTemporaryDir dir;
        const QString configFile = dir.filePath("gitconfig");
        const QByteArray old = qgetenv("GIT_CONFIG_GLOBAL");
        qputenv("GIT_CONFIG_GLOBAL", configFile.toUtf8());

        TestRepo repo;
        GitCli git(repo.path());
        const auto result = git.setIdentity("Grace Hopper", "grace@example.com", true);
        qputenv("GIT_CONFIG_GLOBAL", old);
        QVERIFY(result);

        QFile f(configFile);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        QVERIFY(text.contains("Grace Hopper"));
        QVERIFY(text.contains("grace@example.com"));
        // Nothing was written into the repository itself.
        QVERIFY(!repo.git({"config", "--local", "--get", "user.name"}).contains("Grace"));
    }

    void commitMessageKeepsUnicode()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        GitCli git(repo.path());
        QVERIFY(git.stage({"a.txt"}));
        QVERIFY(git.commit(QString::fromUtf8("日本語 ✓"), false));
        QCOMPARE(QString::fromUtf8(repo.git({"log", "-1", "--format=%s"}).trimmed()),
                 QString::fromUtf8("日本語 ✓"));
    }

    void pathsAreLiteral()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.write("b.txt", "1");
        repo.write("*.txt", "1"); // a file whose name is a glob
        GitCli git(repo.path());
        QVERIFY(git.stage({"*.txt"}));
        const auto entries = git.status().value().entries;
        int staged = 0;
        for (const GitStatusEntry &e : entries)
            staged += e.index == GitFileState::Added;
        QCOMPARE(staged, 1);
    }

    void awkwardFileNames()
    {
        TestRepo repo;
        const QString name = QString::fromUtf8("sp ace é日本\"q.txt");
        repo.write(name, "1");
        GitCli git(repo.path());
        QVERIFY(git.stage({name}));
        const auto status = git.status();
        QVERIFY(status);
        QCOMPARE(status.value().entries.size(), 1);
        QCOMPARE(status.value().entries[0].path, name);
    }

    void discardRestoresTrackedFile()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.commitAll("c");
        repo.write("a.txt", "changed");
        GitCli git(repo.path());
        QVERIFY(git.discard({"a.txt"}));
        QFile f(repo.file("a.txt"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("1"));
    }

    void diffBothSides()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("c");
        repo.write("a.txt", "two\n");
        GitCli git(repo.path());

        auto unstaged = git.diff({"a.txt"}, GitDiffSide::Unstaged);
        QVERIFY(unstaged);
        QVERIFY(unstaged.value().contains("-one"));
        QVERIFY(unstaged.value().contains("+two"));
        QVERIFY(git.diff({"a.txt"}, GitDiffSide::Staged).value().isEmpty());

        QVERIFY(git.stage({"a.txt"}));
        QVERIFY(git.diff({}, GitDiffSide::Unstaged).value().isEmpty());
        QVERIFY(git.diff({}, GitDiffSide::Staged).value().contains("+two"));
    }

    void diffOfAnUntrackedFile()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("c");
        repo.write("new.txt", "x\ny\n");
        GitCli git(repo.path());

        auto result = git.diff({"new.txt"}, GitDiffSide::Untracked);
        QVERIFY(result);
        const QByteArray text = result.value();
        QVERIFY(text.contains("diff --git a/new.txt b/new.txt"));
        QVERIFY(text.contains("new file mode"));
        QVERIFY(text.contains("+x\n+y\n"));
        QVERIFY(!git.diff({"new.txt"}, GitDiffSide::Unstaged).value().contains("+x"));

        QVERIFY(!git.diff({}, GitDiffSide::Untracked)); // needs one path
        QVERIFY(!git.diff({"a", "b"}, GitDiffSide::Untracked));
    }

    void untrackedDiffIgnoresPathspecMagic()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("c");
        repo.write("-weird name.txt", "x\n");
        GitCli git(repo.path());
        auto result = git.diff({"-weird name.txt"}, GitDiffSide::Untracked);
        QVERIFY(result);
        QVERIFY(result.value().contains("+x"));
    }

    void untrackedBinaryFileIsReportedAsBinary()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("c");
        repo.write("blob.bin", QByteArray("\0\1\2\0", 4));
        GitCli git(repo.path());
        auto result = git.diff({"blob.bin"}, GitDiffSide::Untracked);
        QVERIFY(result);
        QVERIFY(result.value().contains("Binary files"));
    }

    void stagedRenameShowsAsARenameWhenBothPathsAreGiven()
    {
        TestRepo repo;
        repo.write("old.txt", "a\nb\nc\nd\n");
        repo.commitAll("c");
        repo.git({"mv", "old.txt", "new.txt"});
        repo.git({"config", "diff.renames", "false"}); // the user's setting must not hide renames
        GitCli git(repo.path());

        const QByteArray both = git.diff({"old.txt", "new.txt"}, GitDiffSide::Staged).value();
        QVERIFY(both.contains("rename from old.txt"));
        QVERIFY(both.contains("rename to new.txt"));
        const QByteArray one = git.diff({"new.txt"}, GitDiffSide::Staged).value();
        QVERIFY(one.contains("new file mode")); // without the old path git cannot see a rename
    }

    void diffOutputDoesNotDependOnUserConfiguration()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("c");
        repo.write("a.txt", "two\n");
        repo.git({"config", "diff.noprefix", "true"});
        repo.git({"config", "diff.mnemonicPrefix", "true"});
        GitCli git(repo.path());
        const QByteArray text = git.diff({"a.txt"}, GitDiffSide::Unstaged).value();
        QVERIFY(text.contains("--- a/a.txt"));
        QVERIFY(text.contains("+++ b/a.txt"));
    }

    void removeUntrackedDeletesOnlyWhatWasNamed()
    {
        TestRepo repo;
        repo.write(".gitignore", "ignored.txt\n");
        repo.write("tracked.txt", "t\n");
        repo.commitAll("c");
        repo.write("junk.txt", "x\n");
        repo.write("other.txt", "y\n");
        repo.write("dir/inner.txt", "z\n");
        repo.write("ignored.txt", "i\n");
        GitCli git(repo.path());

        QVERIFY(git.removeUntracked({"junk.txt", "dir/"}));
        QVERIFY(!QFileInfo::exists(repo.file("junk.txt")));
        QVERIFY(!QFileInfo::exists(repo.file("dir")));
        QVERIFY(QFileInfo::exists(repo.file("other.txt")));

        // Naming a tracked or ignored file deletes nothing.
        QVERIFY(git.removeUntracked({"tracked.txt", "ignored.txt"}));
        QVERIFY(QFileInfo::exists(repo.file("tracked.txt")));
        QVERIFY(QFileInfo::exists(repo.file("ignored.txt")));
        QVERIFY(git.removeUntracked({})); // nothing to do
    }

    void applyToWorktreeReverseUndoesAChange()
    {
        TestRepo repo;
        repo.write("a.txt", "one\ntwo\n");
        repo.commitAll("c");
        repo.write("a.txt", "one\nTWO\n");
        GitCli git(repo.path());
        const QByteArray patch = git.diff({"a.txt"}, GitDiffSide::Unstaged).value();

        QVERIFY(git.applyToWorktree(patch, GitPatchDirection::Reverse));
        QFile f(repo.file("a.txt"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("one\ntwo\n"));
        QVERIFY(!git.applyToWorktree(patch, GitPatchDirection::Reverse)); // nothing left to undo
        QVERIFY(git.diff({"a.txt"}, GitDiffSide::Staged).value().isEmpty()); // index untouched
    }

    void applyPatchToIndexOnly()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("c");
        repo.write("a.txt", "two\n");
        GitCli git(repo.path());
        const QByteArray patch = git.diff({"a.txt"}, GitDiffSide::Unstaged).value();

        QVERIFY(git.applyToIndex(patch, GitPatchDirection::Apply));
        QVERIFY(git.diff({"a.txt"}, GitDiffSide::Unstaged).value().isEmpty());
        QVERIFY(!git.diff({"a.txt"}, GitDiffSide::Staged).value().isEmpty());

        QVERIFY(git.applyToIndex(git.diff({"a.txt"}, GitDiffSide::Staged).value(),
                                 GitPatchDirection::Reverse));
        QVERIFY(git.diff({"a.txt"}, GitDiffSide::Staged).value().isEmpty());

        const auto bad = git.applyToIndex("not a patch", GitPatchDirection::Apply);
        QVERIFY(!bad);
    }

    void largeInputDoesNotDeadlock()
    {
        // More than a pipe buffer on the way in and on the way out at once.
        TestRepo repo;
        repo.write("big.txt", QByteArray("line\n").repeated(200000));
        repo.commitAll("c");
        repo.write("big.txt", QByteArray("LINE\n").repeated(200000));
        GitCli git(repo.path());
        const QByteArray patch = git.diff({"big.txt"}, GitDiffSide::Unstaged).value();
        QVERIFY(patch.size() > 1000000);
        QVERIFY(git.applyToIndex(patch, GitPatchDirection::Apply));
        QVERIFY(git.diff({"big.txt"}, GitDiffSide::Unstaged).value().isEmpty());
    }

    void branches()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.commitAll("c");
        GitCli git(repo.path());

        QVERIFY(git.createBranch("topic", false));
        QVERIFY(git.createBranch("feature/x", true));
        auto list = git.branches();
        QVERIFY(list);
        QCOMPARE(list.value().size(), 3);
        for (const GitBranch &b : list.value())
            QCOMPARE(b.current, b.name == "feature/x");

        QVERIFY(git.checkout("topic"));
        QCOMPARE(git.status().value().branch.head, QString("topic"));
        QVERIFY(!git.checkout("nope"));
        QVERIFY(!git.checkout("--detach"));
        QVERIFY(!git.createBranch("-x", false));
    }

    void workTreeDirectoriesSkipIgnored()
    {
        TestRepo repo;
        repo.write(".gitignore", "build/\n");
        repo.write("src/deep/a.cpp", "1");
        repo.write("build/out/o.bin", "1");
        repo.write("untracked/new.txt", "1");
        repo.write("emptyish/.keep", "");
        repo.commitAll("c");
        repo.write("untracked/more/x.txt", "1");

        GitCli git(repo.path());
        const auto dirs = git.workTreeDirectories();
        QVERIFY(dirs);
        const QStringList list = dirs.value();
        QVERIFY(list.contains(""));
        QVERIFY(list.contains("src"));
        QVERIFY(list.contains("src/deep"));
        QVERIFY(list.contains("untracked/more"));
        QVERIFY(!list.contains("build"));
        QVERIFY(!list.contains("build/out"));
        QVERIFY(!list.contains(".git"));
    }

    void cancelBeforeStartDoesNotRunGit()
    {
        TestRepo repo;
        GitCli git(repo.path());
        std::stop_source source;
        source.request_stop();
        const auto result = git.status(source.get_token());
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::Cancelled);
    }

    void cancelStopsARunningCommand()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        // A hook that takes a long time, so the commit is still running when we cancel.
        const QString hook = repo.file(".git/hooks/pre-commit");
        QFile f(hook);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#!/bin/sh\nsleep 20\n");
        f.close();
        QFile::setPermissions(hook, QFile::permissions(hook) | QFileDevice::ExeOwner);

        GitCli git(repo.path());
        QVERIFY(git.stage({"a.txt"}));

        std::stop_source source;
        std::thread canceller([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            source.request_stop();
        });
        QElapsedTimer timer;
        timer.start();
        const auto result = git.commit("never", false, source.get_token());
        const qint64 elapsed = timer.elapsed();
        canceller.join();

        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::Cancelled);
        QVERIFY2(elapsed < 5000, qPrintable(QString::number(elapsed)));
        QVERIFY(elapsed >= 300);
        QVERIFY(!QFileInfo::exists(repo.file(".git/index.lock")));
        QCOMPARE(repo.git({"rev-list", "--count", "--all"}).trimmed(), QByteArray("0"));
    }
};

QTEST_GUILESS_MAIN(tst_GitCli)
#include "tst_GitCli.moc"
