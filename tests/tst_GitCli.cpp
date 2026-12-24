#include "GitCli.h"
#include "BranchName.h"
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

        QVERIFY(git.createBranch("topic", "", false));
        QVERIFY(git.createBranch("feature/x", "", true));
        auto list = git.branches();
        QVERIFY(list);
        QCOMPARE(list.value().size(), 3);
        for (const GitBranch &b : list.value())
            QCOMPARE(b.current, b.name == "feature/x");

        QVERIFY(git.checkout("topic"));
        QCOMPARE(git.status().value().branch.head, QString("topic"));
        QVERIFY(!git.checkout("nope"));
        QVERIFY(!git.checkout("--detach"));
        QVERIFY(!git.createBranch("-x", "", false));
    }

    // Two branches that both changed a.txt line 1, so merging "topic" into main conflicts.
    static void makeConflict(TestRepo &repo)
    {
        repo.write("a.txt", "base\n");
        repo.commitAll("base");
        repo.git({"switch", "-q", "-c", "topic"});
        repo.write("a.txt", "topic\n");
        repo.commitAll("topic change");
        repo.git({"switch", "-q", "main"});
        repo.write("a.txt", "main\n");
        repo.commitAll("main change");
    }

    void branchesKnowTheirRemoteAndHowFarApart()
    {
        TestRepo remote(false);
        remote.git({"init", "--bare", "-q", "-b", "main"});
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        repo.git({"remote", "add", "origin", remote.path()});
        repo.git({"push", "-q", "-u", "origin", "main"});
        repo.write("a.txt", "2\n");
        repo.commitAll("two");
        repo.git({"push", "-q", "origin", "main:other"});
        repo.git({"fetch", "-q", "origin"});
        repo.write("a.txt", "3\n");
        repo.commitAll("three");

        GitCli git(repo.path());
        const auto list = git.branches();
        QVERIFY(list);
        const GitBranch *local = nullptr;
        const GitBranch *other = nullptr;
        for (const GitBranch &b : list.value()) {
            QVERIFY2(b.name != "origin/HEAD" && b.name != "origin", qPrintable(b.name));
            if (b.name == "main")
                local = &b;
            if (b.name == "origin/other")
                other = &b;
        }
        QVERIFY(local);
        QVERIFY(local->current);
        QVERIFY(!local->remote);
        QCOMPARE(local->upstream, QString("origin/main"));
        QCOMPARE(local->ahead, 2);
        QCOMPARE(local->behind, 0);
        QCOMPARE(local->subject, QString("three"));
        QVERIFY(!local->oid.isEmpty());
        QVERIFY(other);
        QVERIFY(other->remote);
        QVERIFY(other->upstream.isEmpty());
        QVERIFY(!other->current);
    }

    void aBranchWhoseUpstreamWasDeletedIsMarked()
    {
        TestRepo remote(false);
        remote.git({"init", "--bare", "-q", "-b", "main"});
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        repo.git({"remote", "add", "origin", remote.path()});
        repo.git({"push", "-q", "-u", "origin", "main"});
        repo.git({"switch", "-q", "-c", "gone"});
        repo.git({"push", "-q", "-u", "origin", "gone"});
        remote.git({"branch", "-q", "-D", "gone"});
        repo.git({"fetch", "-q", "--prune", "origin"});

        GitCli git(repo.path());
        const auto all = git.branches();
        QVERIFY(all);
        for (const GitBranch &b : all.value()) {
            if (b.name == "gone") {
                QVERIFY(b.upstreamGone);
                QCOMPARE(b.ahead, 0);
            }
            if (b.name == "main")
                QVERIFY(!b.upstreamGone);
        }
    }

    void branchOnAnEmptyRepositoryListsNothing()
    {
        TestRepo repo;
        GitCli git(repo.path());
        const auto list = git.branches();
        QVERIFY(list);
        QVERIFY(list.value().isEmpty());
    }

    void createBranchFromAStartPoint()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        repo.write("a.txt", "2\n");
        repo.commitAll("two");
        GitCli git(repo.path());

        QVERIFY(git.createBranch("old", "HEAD~1", true));
        QCOMPARE(QString(repo.git({"show", "-s", "--format=%s", "HEAD"}).trimmed()), QString("one"));
        QCOMPARE(git.status().value().branch.head, QString("old"));
        QVERIFY(!git.createBranch("old", "", false)); // exists
        QVERIFY(!git.createBranch("x", "no-such-commit", false));
        QVERIFY(!git.createBranch("bad name", "", false));
        QVERIFY(!git.createBranch("a..b", "", false));
    }

    void createBranchTrackingARemoteOne()
    {
        TestRepo remote(false);
        remote.git({"init", "--bare", "-q", "-b", "main"});
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        repo.git({"remote", "add", "origin", remote.path()});
        repo.git({"push", "-q", "origin", "main:feature/y"});
        repo.git({"fetch", "-q", "origin"});

        GitCli git(repo.path());
        QVERIFY(git.createBranch("feature/y", "origin/feature/y", true));
        QCOMPARE(git.status().value().branch.head, QString("feature/y"));
        QCOMPARE(git.status().value().branch.upstream, QString("origin/feature/y"));
    }

    void deletingBranches()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitCli git(repo.path());
        QVERIFY(git.createBranch("merged", "", false));
        QVERIFY(git.createBranch("unmerged", "", true));
        repo.write("a.txt", "2\n");
        repo.commitAll("only here");
        QVERIFY(git.checkout("main"));

        QVERIFY(git.deleteBranch("merged", false));
        const auto refused = git.deleteBranch("unmerged", false);
        QVERIFY(!refused);
        QVERIFY2(refused.error().stderrText.contains("not fully merged"), qPrintable(refused.error().stderrText));
        QVERIFY(git.deleteBranch("unmerged", true));
        QVERIFY(!git.deleteBranch("main", true)); // checked out
        QVERIFY(!git.deleteBranch("-D", false));
        QCOMPARE(git.branches().value().size(), 1);
    }

    void checkoutRefusesWhenChangesWouldBeLost()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitCli git(repo.path());
        QVERIFY(git.createBranch("topic", "", true));
        repo.write("a.txt", "2\n");
        repo.commitAll("two");
        QVERIFY(git.checkout("main"));
        repo.write("a.txt", "dirty\n");
        const auto result = git.checkout("topic");
        QVERIFY(!result);
        QCOMPARE(git.status().value().branch.head, QString("main"));
        QCOMPARE(repo.git({"show", ":a.txt"}), QByteArray("1\n"));
    }

    void mergeFastForwards()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitCli git(repo.path());
        QVERIFY(git.createBranch("topic", "", true));
        repo.write("b.txt", "b\n");
        repo.commitAll("topic work");
        QVERIFY(git.checkout("main"));

        const auto result = git.merge("topic", GitMergeMode::FastForwardIfPossible, "");
        QVERIFY(result);
        QCOMPARE(repo.git({"rev-parse", "main"}), repo.git({"rev-parse", "topic"}));
        QVERIFY(!git.status().value().merging);
    }

    void noFastForwardMakesAMergeCommitWithTheMessage()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitCli git(repo.path());
        QVERIFY(git.createBranch("topic", "", true));
        repo.write("b.txt", "b\n");
        repo.commitAll("topic work");
        QVERIFY(git.checkout("main"));

        QVERIFY(git.merge("topic", GitMergeMode::NoFastForward, "Join the topic"));
        QCOMPARE(QString(repo.git({"show", "-s", "--format=%s", "HEAD"}).trimmed()), QString("Join the topic"));
        QCOMPARE(QString(repo.git({"rev-list", "--parents", "-n1", "HEAD"}).trimmed()).split(' ').size(), 3);

        // Without a message git writes its own, and never opens an editor.
        QVERIFY(git.createBranch("t2", "", true));
        repo.write("c.txt", "c\n");
        repo.commitAll("t2 work");
        QVERIFY(git.checkout("main"));
        QVERIFY(git.merge("t2", GitMergeMode::NoFastForward, ""));
        QVERIFY(QString(repo.git({"show", "-s", "--format=%s", "HEAD"})).contains("Merge branch 't2'"));
    }

    void fastForwardOnlyRefusesARealMerge()
    {
        TestRepo repo;
        makeConflict(repo);
        repo.git({"switch", "-q", "topic"});
        repo.write("t.txt", "t\n");
        repo.commitAll("more topic");
        repo.git({"switch", "-q", "main"});
        repo.write("m.txt", "m\n");
        repo.commitAll("more main");

        GitCli git(repo.path());
        const auto result = git.merge("topic", GitMergeMode::FastForwardOnly, "");
        QVERIFY(!result);
        QVERIFY(result.error().kind != GitErrorKind::MergeConflict);
        QVERIFY(!git.status().value().merging);
    }

    void mergingTheBranchYouAreOnIsAlreadyUpToDate()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitCli git(repo.path());
        QVERIFY(git.createBranch("topic", "", false));
        const auto result = git.merge("topic", GitMergeMode::FastForwardIfPossible, "");
        QVERIFY(result);
        QVERIFY(result.value().stdoutText.contains("Already up to date"));
    }

    void mergeConflictLeavesTheMergeWaitingAndCanBeAborted()
    {
        TestRepo repo;
        makeConflict(repo);
        GitCli git(repo.path());

        const auto result = git.merge("topic", GitMergeMode::FastForwardIfPossible, "");
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::MergeConflict);
        QVERIFY(result.error().stderrText.contains("CONFLICT"));

        auto status = git.status();
        QVERIFY(status);
        QVERIFY(status.value().merging);
        QCOMPARE(status.value().entries.size(), 1);
        QVERIFY(status.value().entries.first().unmerged);

        const auto message = git.mergeMessage();
        QVERIFY(message);
        QVERIFY(message.value().startsWith("Merge branch 'topic'"));
        QVERIFY(!message.value().contains('#')); // the comment lines are gone
        QVERIFY(!message.value().endsWith('\n'));

        QVERIFY(git.abortMerge());
        status = git.status();
        QVERIFY(!status.value().merging);
        QVERIFY(status.value().entries.isEmpty());
        QCOMPARE(repo.git({"show", "HEAD:a.txt"}), QByteArray("main\n"));
        QVERIFY(git.mergeMessage().value().isEmpty());
    }

    void aConflictedMergeCanBeFinishedWithACommit()
    {
        TestRepo repo;
        makeConflict(repo);
        GitCli git(repo.path());
        QVERIFY(!git.merge("topic", GitMergeMode::FastForwardIfPossible, ""));

        repo.write("a.txt", "both\n");
        QVERIFY(git.stage({"a.txt"}));
        const QString message = git.mergeMessage().value();
        QVERIFY(git.commit(message, false));
        QVERIFY(!git.status().value().merging);
        QCOMPARE(QString(repo.git({"rev-list", "--parents", "-n1", "HEAD"}).trimmed()).split(' ').size(), 3);
    }

    void mergeRefusesToStartOverLocalChangesItWouldTouch()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitCli git(repo.path());
        QVERIFY(git.createBranch("topic", "", true));
        repo.write("a.txt", "2\n");
        repo.commitAll("topic");
        QVERIFY(git.checkout("main"));
        repo.write("a.txt", "dirty\n");

        const auto result = git.merge("topic", GitMergeMode::FastForwardIfPossible, "");
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::CommandFailed);
        QVERIFY(!git.status().value().merging);
        QCOMPARE(repo.git({"show", ":a.txt"}), QByteArray("1\n"));
    }

    void mergeAndBranchNamesCannotBeOptions()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitCli git(repo.path());
        QVERIFY(!git.merge("--abort", GitMergeMode::FastForwardIfPossible, ""));
        QVERIFY(!git.merge("", GitMergeMode::FastForwardIfPossible, ""));
        QVERIFY(!git.checkout(""));
        QVERIFY(!git.deleteBranch("", true));
    }

    void abortWithoutAMergeFails()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitCli git(repo.path());
        QVERIFY(!git.abortMerge());
    }

    void branchNameCheckAgreesWithGit()
    {
        // Git allows a branch called "@", but it is another name for HEAD, so we do not.
        QVERIFY(!gitBranchNameProblem("@").isEmpty());
        const QStringList names = {
            "main", "feature/x", "a.b", "a-b", "a_b", "x1", "ünï", "日本", "a@b", "HEAD", "-x", "--detach", "",
            "a b", "a..b", "a~1", "a^", "a:b", "a?", "a*", "a[", "a\\b", "a//b", "/a", "a/", "a.", ".a", "a/.b",
            "a.lock", "a/b.lock", "a@{b", "a\tb", "a\x7f", "a/b/c", "a/-b", "ends.lock/x", "{x}", "a{b", "@{",
            "a...", "a/./b", "x@{u}"};
        for (const QString &name : names) {
            QProcess process;
            process.start("git", {"check-ref-format", "--branch", name});
            process.waitForFinished(10000);
            const bool gitSays = process.exitCode() == 0;
            const bool weSay = gitBranchNameProblem(name).isEmpty();
            QVERIFY2(gitSays == weSay, qPrintable(QStringLiteral("name '%1': git %2, we %3")
                                                      .arg(name, gitSays ? "accepts" : "rejects", weSay ? "accept" : "reject")));
        }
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
