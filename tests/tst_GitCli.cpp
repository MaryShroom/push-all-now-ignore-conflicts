#include "GitCli.h"
#include "PushSummary.h"
#include "PushToRemotes.h"
#include "BranchName.h"
#include "TestRepo.h"

#include <QtTest>

#include <chrono>
#include <thread>


namespace {
// A bare repository standing in for the cloud, and clones of it that
// act as different people's computers.
struct Cloud {
    TestRepo bare{false};
    Cloud() { bare.git({"init", "--bare", "-q", "-b", "main"}); }

    // A repository with "origin" pointing here.
    void connect(TestRepo &repo) const { repo.git({"remote", "add", "origin", bare.path()}); }
};

// A shell script that stands in for git, to see how GitCli reads its failures.
class FakeGit
{
public:
    explicit FakeGit(const QString &body)
    {
        m_path = m_dir.filePath("fake-git");
        QFile f(m_path);
        if (f.open(QIODevice::WriteOnly)) {
            f.write("#!/bin/sh\n" + body.toUtf8() + "\n");
            f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
    }
    QString path() const { return m_path; }

private:
    QTemporaryDir m_dir;
    QString m_path;
};
} // namespace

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

    void fileAtHeadIsTheCommittedBytes()
    {
        TestRepo repo;
        GitCli git(repo.path());
        repo.write("a.txt", "one\r\ntwo\n");
        repo.write("dir/b.txt", "b");
        // No commit yet: nothing at HEAD, and that is not an error.
        auto none = git.fileAtHead("a.txt");
        QVERIFY(none);
        QVERIFY(!none.value().has_value());

        repo.git({"add", "-A"});
        repo.commitAll("first");
        repo.write("a.txt", "changed\n"); // the work tree does not matter
        auto committed = git.fileAtHead("a.txt");
        QVERIFY(committed);
        QVERIFY(committed.value().has_value());
        QCOMPARE(*committed.value(), QByteArray("one\r\ntwo\n"));
        QCOMPARE(*git.fileAtHead("dir/b.txt").value(), QByteArray("b"));

        repo.write("new.txt", "x");
        QVERIFY(!git.fileAtHead("new.txt").value().has_value());   // untracked
        QVERIFY(!git.fileAtHead("missing.txt").value().has_value());
        QVERIFY(!git.fileAtHead("dir").value().has_value());       // a directory
        QVERIFY(!git.fileAtHead("-x").value().has_value());        // odd names are just paths

        std::stop_source stop;
        stop.request_stop();
        auto cancelled = git.fileAtHead("a.txt", stop.get_token());
        QVERIFY(!cancelled);
        QCOMPARE(cancelled.error().kind, GitErrorKind::Cancelled);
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

    void applyPatchChecksAppliesAndReverses()
    {
        TestRepo repo;
        repo.write("a.txt", "one\ntwo\n");
        repo.write("b.txt", "x\n");
        repo.commitAll("c");
        repo.write("a.txt", "one\nTWO\n");
        repo.write("b.txt", "y\n");
        GitCli git(repo.path());
        const QByteArray patch = git.diff({}, GitDiffSide::Unstaged).value();
        repo.git({"checkout", "--", "."});

        // check: says yes and changes nothing
        QVERIFY(git.applyPatch(patch, GitPatchTarget::Worktree, GitPatchDirection::Apply, true));
        QCOMPARE(repo.read("a.txt"), QByteArray("one\ntwo\n"));
        QVERIFY(!git.applyPatch(patch, GitPatchTarget::Worktree, GitPatchDirection::Reverse, true)); // nothing to revert

        // worktree only: the files change, the index does not
        QVERIFY(git.applyPatch(patch, GitPatchTarget::Worktree, GitPatchDirection::Apply, false));
        QCOMPARE(repo.read("a.txt"), QByteArray("one\nTWO\n"));
        QCOMPARE(repo.read("b.txt"), QByteArray("y\n"));
        QVERIFY(git.diff({}, GitDiffSide::Staged).value().isEmpty());
        QVERIFY(!git.applyPatch(patch, GitPatchTarget::Worktree, GitPatchDirection::Apply, true)); // already there

        // and back
        QVERIFY(git.applyPatch(patch, GitPatchTarget::Worktree, GitPatchDirection::Reverse, false));
        QCOMPARE(repo.read("a.txt"), QByteArray("one\ntwo\n"));

        // index only: staged, the files untouched
        QVERIFY(git.applyPatch(patch, GitPatchTarget::Index, GitPatchDirection::Apply, false));
        QCOMPARE(repo.read("a.txt"), QByteArray("one\ntwo\n"));
        QVERIFY(!git.diff({}, GitDiffSide::Staged).value().isEmpty());
        QVERIFY(git.applyPatch(patch, GitPatchTarget::Index, GitPatchDirection::Reverse, false));
        QVERIFY(git.diff({}, GitDiffSide::Staged).value().isEmpty());

        // both at once
        const auto both = git.applyPatch(patch, GitPatchTarget::Both, GitPatchDirection::Apply, false);
        QVERIFY2(both, both ? "" : qPrintable(both.error().message));
        QCOMPARE(repo.read("a.txt"), QByteArray("one\nTWO\n"));
        QCOMPARE(git.diff({}, GitDiffSide::Staged).value(), patch);
        QVERIFY(git.diff({}, GitDiffSide::Unstaged).value().isEmpty());
    }
    void applyPatchSaysWhatDidNotFit()
    {
        TestRepo repo;
        repo.write("a.txt", "one\ntwo\n");
        repo.commitAll("c");
        repo.write("a.txt", "one\nTWO\n");
        GitCli git(repo.path());
        const QByteArray patch = git.diff({"a.txt"}, GitDiffSide::Unstaged).value();
        repo.write("a.txt", "something else entirely\n");
        const auto result = git.applyPatch(patch, GitPatchTarget::Worktree, GitPatchDirection::Apply, false);
        QVERIFY(!result);
        QVERIFY2(result.error().message.contains("a.txt"), qPrintable(result.error().message));
        QCOMPARE(repo.read("a.txt"), QByteArray("something else entirely\n")); // all or nothing
        QVERIFY(!git.applyPatch("this is not a patch\n", GitPatchTarget::Worktree, GitPatchDirection::Apply, true));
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

    // ---- settling a conflict by taking a side -----------------------------------

    static GitStatusEntry statusOf(GitCli &git, const QString &path)
    {
        const auto status = git.status();
        if (!status) {
            qWarning() << "status failed:" << status.error().message << status.error().stderrText;
            return {};
        }
        for (const GitStatusEntry &e : status.value().entries)
            if (e.path == path)
                return e;
        return {};
    }

    void statusSaysWhyAFileIsInConflict()
    {
        TestRepo repo;
        makeConflict(repo);
        repo.git({"merge", "topic"});
        GitCli git(repo.path());
        QCOMPARE(statusOf(git, "a.txt").conflict, GitConflictKind::BothModified);
    }

    void takingOursOrTheirsSettlesAContentConflict()
    {
        for (const bool ours : {true, false}) {
            TestRepo repo;
            makeConflict(repo);
            repo.git({"merge", "topic"});
            GitCli git(repo.path());
            QVERIFY(statusOf(git, "a.txt").unmerged);
            const auto result = git.resolveConflict("a.txt", ours ? GitConflictSide::Ours : GitConflictSide::Theirs);
            QVERIFY(result);
            QCOMPARE(repo.read("a.txt"), ours ? QByteArray("main\n") : QByteArray("topic\n"));
            const GitStatusEntry after = statusOf(git, "a.txt");
            QVERIFY(!after.unmerged);
            // Staged: theirs differs from HEAD, ours is the same as HEAD.
            QCOMPARE(after.index, ours ? GitFileState::Unmodified : GitFileState::Modified);
            QVERIFY(git.status().value().merging); // still mid-merge until committed
            QVERIFY(git.commit("merged", false));
            QVERIFY(!git.status().value().merging);
        }
    }

    void aSideThatDeletedTheFileDeletesIt()
    {
        // main deletes a.txt, topic changes it.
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
        for (const bool ours : {true, false}) {
            repo.git({"merge", "topic"});
            GitCli git(repo.path());
            QCOMPARE(statusOf(git, "a.txt").conflict, GitConflictKind::DeletedByUs);
            QVERIFY(git.resolveConflict("a.txt", ours ? GitConflictSide::Ours : GitConflictSide::Theirs));
            QVERIFY(!statusOf(git, "a.txt").unmerged);
            QCOMPARE(QFileInfo::exists(repo.file("a.txt")), !ours); // ours deleted it, theirs keeps it
            if (!ours)
                QCOMPARE(repo.read("a.txt"), QByteArray("topic\n"));
            repo.git({"merge", "--abort"});
        }
    }

    void theOtherDirectionOfDeleteVersusChange()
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
        QCOMPARE(statusOf(git, "a.txt").conflict, GitConflictKind::DeletedByThem);
        QVERIFY(git.resolveConflict("a.txt", GitConflictSide::Theirs)); // theirs deleted it
        QVERIFY(!QFileInfo::exists(repo.file("a.txt")));
        QVERIFY(!statusOf(git, "a.txt").unmerged);
    }

    void bothAddedCanTakeEitherSide()
    {
        TestRepo repo;
        repo.write("x.txt", "x\n");
        repo.commitAll("base");
        repo.git({"switch", "-q", "-c", "topic"});
        repo.write("new.txt", "topic\n");
        repo.commitAll("topic adds");
        repo.git({"switch", "-q", "main"});
        repo.write("new.txt", "main\n");
        repo.commitAll("main adds");
        repo.git({"merge", "topic"});
        GitCli git(repo.path());
        QCOMPARE(statusOf(git, "new.txt").conflict, GitConflictKind::BothAdded);
        QVERIFY(git.resolveConflict("new.txt", GitConflictSide::Theirs));
        QCOMPARE(repo.read("new.txt"), QByteArray("topic\n"));
    }

    void onlyConflictedPathsCanBeSettled()
    {
        TestRepo repo;
        makeConflict(repo);
        repo.git({"merge", "topic"});
        repo.write("other.txt", "o\n");
        GitCli git(repo.path());
        QVERIFY(!git.resolveConflict("other.txt", GitConflictSide::Ours));
        QVERIFY(!git.resolveConflict("", GitConflictSide::Ours));
        QVERIFY(!git.resolveConflict("--all", GitConflictSide::Ours));
        QVERIFY(QFileInfo::exists(repo.file("other.txt")));
        QVERIFY(statusOf(git, "a.txt").unmerged); // nothing was touched
    }

    // ---- rebase ---------------------------------------------------------------

    static QStringList subjects(TestRepo &repo, const QString &range = "HEAD")
    {
        const QByteArray out = repo.git({"log", "--reverse", "--format=%s", range.toUtf8().constData()});
        QStringList list = QString::fromUtf8(out).split('\n', Qt::SkipEmptyParts);
        return list;
    }

    // main: base, then "main work". topic (from base): "t1", "t2", "t3", each its own file.
    static void makeRebaseRepo(TestRepo &repo, bool conflictInSecond = false)
    {
        repo.write("f.txt", "base\n");
        repo.commitAll("base");
        repo.git({"switch", "-q", "-c", "topic"});
        repo.write("t1.txt", "1\n");
        repo.commitAll("t1");
        if (conflictInSecond)
            repo.write("f.txt", "topic\n");
        repo.write("t2.txt", "2\n");
        repo.commitAll("t2");
        repo.write("t3.txt", "3\n");
        repo.commitAll("t3");
        repo.git({"switch", "-q", "main"});
        repo.write(conflictInSecond ? "f.txt" : "m.txt", conflictInSecond ? "main\n" : "m\n");
        repo.commitAll("main work");
        repo.git({"switch", "-q", "topic"});
    }

    void rebaseCommitsListsTheOnesThatWouldMove()
    {
        TestRepo repo;
        makeRebaseRepo(repo);
        GitCli git(repo.path());
        const auto commits = git.rebaseCommits("main");
        QVERIFY(commits);
        QStringList names;
        for (const GitCommit &c : commits.value())
            names << c.subject;
        QCOMPARE(names, (QStringList{"t1", "t2", "t3"})); // oldest first, not "base" or "main work"
        QVERIFY(git.rebaseCommits("topic").value().isEmpty());

        // A merge commit in the range is not listed.
        repo.git({"switch", "-q", "-c", "side", "main"});
        repo.write("s.txt", "s\n");
        repo.commitAll("side");
        repo.git({"switch", "-q", "topic"});
        repo.git({"merge", "-q", "--no-ff", "-m", "merge side", "side"});
        names.clear();
        const auto withMerge = git.rebaseCommits("main");
        for (const GitCommit &c : withMerge.value())
            names << c.subject;
        QVERIFY(!names.contains("merge side"));
        QVERIFY(names.contains("side"));

        QVERIFY(!git.rebaseCommits("--all"));
        QVERIFY(!git.rebaseCommits(""));
    }

    void rebaseReplaysTheBranchOnTop()
    {
        TestRepo repo;
        makeRebaseRepo(repo);
        GitCli git(repo.path());
        const auto done = git.rebase("main");
        QVERIFY(done);
        QCOMPARE(subjects(repo), (QStringList{"base", "main work", "t1", "t2", "t3"}));
        QVERIFY(!git.status().value().rebase.active);
        QCOMPARE(git.status().value().branch.head, QString("topic"));
        QVERIFY(QFileInfo::exists(repo.file("m.txt")) && QFileInfo::exists(repo.file("t3.txt")));
    }

    void aRebaseThatStopsOnConflictsWaitsAndSaysWhere()
    {
        TestRepo repo;
        makeRebaseRepo(repo, true);
        GitCli git(repo.path());
        const auto result = git.rebase("main");
        QVERIFY(!result);
        QVERIFY(result.error().kind == GitErrorKind::RebaseConflict);
        const auto status = git.status();
        QVERIFY(status);
        const GitRebaseState state = status.value().rebase;
        QVERIFY(state.active);
        QCOMPARE(state.step, 2);
        QCOMPARE(state.total, 3);
        QCOMPARE(state.branch, QString("topic"));
        QVERIFY(!status.value().merging);
        QVERIFY(statusOf(git, "f.txt").unmerged);

        // While it waits, "ours" is the branch being rebased onto.
        QVERIFY(git.resolveConflict("f.txt", GitConflictSide::Theirs)); // the topic commit's version
        // An editor that fails would stop git from finishing the commit, if it were ever started.
        qputenv("GIT_EDITOR", "false");
        qputenv("GIT_SEQUENCE_EDITOR", "false");
        const auto continued = git.rebaseContinue();
        qunsetenv("GIT_EDITOR");
        qunsetenv("GIT_SEQUENCE_EDITOR");
        QVERIFY(continued);
        QCOMPARE(subjects(repo), (QStringList{"base", "main work", "t1", "t2", "t3"}));
        QCOMPARE(repo.read("f.txt"), QByteArray("topic\n"));
        QVERIFY(!git.status().value().rebase.active);
    }

    void continuingWithConflictsLeftStaysWaiting()
    {
        TestRepo repo;
        makeRebaseRepo(repo, true);
        GitCli git(repo.path());
        QVERIFY(!git.rebase("main"));
        const auto again = git.rebaseContinue();
        QVERIFY(!again);
        QVERIFY(git.status().value().rebase.active);
        QVERIFY(statusOf(git, "f.txt").unmerged);
    }

    void skippingDropsTheCommitThatConflicts()
    {
        TestRepo repo;
        makeRebaseRepo(repo, true);
        GitCli git(repo.path());
        QVERIFY(!git.rebase("main"));
        QVERIFY(git.rebaseSkip());
        QCOMPARE(subjects(repo), (QStringList{"base", "main work", "t1", "t3"}));
        QCOMPARE(repo.read("f.txt"), QByteArray("main\n"));
        QVERIFY(!git.status().value().rebase.active);
    }

    void abortingPutsTheBranchBack()
    {
        TestRepo repo;
        makeRebaseRepo(repo, true);
        GitCli git(repo.path());
        const QByteArray before = repo.git({"rev-parse", "topic"}).trimmed();
        QVERIFY(!git.rebase("main"));
        QVERIFY(git.rebaseAbort());
        QCOMPARE(repo.git({"rev-parse", "topic"}).trimmed(), before);
        QCOMPARE(git.status().value().branch.head, QString("topic"));
        QVERIFY(!git.status().value().rebase.active);
        QVERIFY(!git.rebaseAbort()); // nothing to abort
    }

    void aDirtyTreeIsRefusedNotTreatedAsAConflict()
    {
        TestRepo repo;
        makeRebaseRepo(repo);
        repo.write("t1.txt", "changed\n");
        GitCli git(repo.path());
        const auto result = git.rebase("main");
        QVERIFY(!result);
        QVERIFY(result.error().kind != GitErrorKind::RebaseConflict);
        QVERIFY(!git.status().value().rebase.active);
    }

    static QList<GitRebaseStep> planFor(GitCli &git, const QString &onto)
    {
        QList<GitRebaseStep> steps;
        const auto commits = git.rebaseCommits(onto);
        for (const GitCommit &c : commits.value())
            steps.append({c.hash, GitRebaseAction::Pick, c.subject});
        return steps;
    }

    void theOlderApplyBackendIsRecognisedToo()
    {
        TestRepo repo;
        makeRebaseRepo(repo, true);
        repo.git({"rebase", "--apply", "main"}); // stops on the conflict
        GitCli git(repo.path());
        const GitRebaseState state = git.status().value().rebase;
        QVERIFY(state.active);
        QCOMPARE(state.step, 2);
        QCOMPARE(state.total, 3);
        QCOMPARE(state.branch, QString("topic"));
        QVERIFY(git.rebaseAbort());
        QVERIFY(!git.status().value().rebase.active);
    }

    void aMailboxApplyInProgressIsNotARebase()
    {
        TestRepo repo;
        repo.write("a.txt", "x\n");
        repo.commitAll("base");
        // What `git am` leaves behind while it waits.
        QDir().mkpath(repo.file(".git/rebase-apply"));
        for (const char *name : {"applying", "next", "last"}) {
            QFile f(repo.file(QStringLiteral(".git/rebase-apply/") + QLatin1String(name)));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QLatin1String(name) == QLatin1String("applying") ? "" : "1\n");
        }
        GitCli git(repo.path());
        QVERIFY(!git.status().value().rebase.active);
    }

    void aDetachedRebaseHasNoBranchName()
    {
        TestRepo repo;
        makeRebaseRepo(repo, true);
        repo.git({"switch", "-q", "--detach", "topic"});
        GitCli git(repo.path());
        QVERIFY(!git.rebase("main"));
        const GitRebaseState state = git.status().value().rebase;
        QVERIFY(state.active);
        QVERIFY(state.branch.isEmpty());
        QVERIFY(git.rebaseAbort());
    }

    void interactiveRebaseReordersAndDrops()
    {
        TestRepo repo;
        makeRebaseRepo(repo);
        // The user's own editor settings must not matter.
        qputenv("GIT_EDITOR", "false");
        qputenv("GIT_SEQUENCE_EDITOR", "false");
        GitCli git(repo.path());
        QList<GitRebaseStep> steps = planFor(git, "main"); // t1 t2 t3
        steps.move(2, 0);                                   // t3 t1 t2
        steps[2].action = GitRebaseAction::Drop;            // t3 t1, t2 dropped
        const auto done = git.rebaseInteractive("main", steps);
        qunsetenv("GIT_EDITOR");
        qunsetenv("GIT_SEQUENCE_EDITOR");
        QVERIFY(done);
        QCOMPARE(subjects(repo), (QStringList{"base", "main work", "t3", "t1"}));
        QVERIFY(!QFileInfo::exists(repo.file("t2.txt")));
    }

    void interactiveRebaseSquashesAndFixesUp()
    {
        TestRepo repo;
        makeRebaseRepo(repo);
        GitCli git(repo.path());
        QList<GitRebaseStep> steps = planFor(git, "main");
        steps[1].action = GitRebaseAction::Squash; // t2 into t1, message kept
        steps[2].action = GitRebaseAction::Fixup;  // t3 into that, message dropped
        const auto done = git.rebaseInteractive("main", steps);
        QVERIFY(done);
        QCOMPARE(subjects(repo, "main..HEAD").size(), 1);
        const QString message = QString::fromUtf8(repo.git({"log", "-1", "--format=%B"}));
        QVERIFY(message.contains("t1") && message.contains("t2"));
        QVERIFY(!message.contains("t3"));
        QVERIFY(QFileInfo::exists(repo.file("t1.txt")) && QFileInfo::exists(repo.file("t2.txt"))
                && QFileInfo::exists(repo.file("t3.txt"))); // the changes are all still there
    }

    void interactiveRebaseStopsOnConflictsToo()
    {
        TestRepo repo;
        makeRebaseRepo(repo, true);
        GitCli git(repo.path());
        const auto result = git.rebaseInteractive("main", planFor(git, "main"));
        QVERIFY(!result);
        QVERIFY(result.error().kind == GitErrorKind::RebaseConflict);
        QCOMPARE(git.status().value().rebase.step, 2);
        QVERIFY(git.rebaseAbort());
    }

    void badInteractivePlansAreRefusedBeforeAnythingHappens()
    {
        TestRepo repo;
        makeRebaseRepo(repo);
        GitCli git(repo.path());
        const QByteArray head = repo.git({"rev-parse", "HEAD"}).trimmed();
        QList<GitRebaseStep> steps = planFor(git, "main");

        QList<GitRebaseStep> squashFirst = steps;
        squashFirst[0].action = GitRebaseAction::Squash;
        QVERIFY(!git.rebaseInteractive("main", squashFirst));

        QList<GitRebaseStep> allDropped = steps;
        for (GitRebaseStep &s : allDropped)
            s.action = GitRebaseAction::Drop;
        QVERIFY(!git.rebaseInteractive("main", allDropped));
        QVERIFY(!git.rebaseInteractive("main", {}));

        QList<GitRebaseStep> badHash = steps;
        badHash[1].hash = "--exec=touch /tmp/panic-should-not-exist";
        QVERIFY(!git.rebaseInteractive("main", badHash));
        QVERIFY(!git.rebaseInteractive("--exec=touch /tmp/panic-should-not-exist", steps));
        QVERIFY(!git.rebase("-i"));
        QVERIFY(!QFileInfo::exists("/tmp/panic-should-not-exist"));

        QCOMPARE(repo.git({"rev-parse", "HEAD"}).trimmed(), head);
        QVERIFY(!git.status().value().rebase.active);
    }

    void aSubjectWithAQuoteOrNewlineDoesNotBreakThePlan()
    {
        TestRepo repo;
        makeRebaseRepo(repo);
        GitCli git(repo.path());
        QList<GitRebaseStep> steps = planFor(git, "main");
        steps[0].subject = "it's \"quoted\"\nsecond line; touch /tmp/panic-should-not-exist";
        QVERIFY(git.rebaseInteractive("main", steps));
        QVERIFY(!QFileInfo::exists("/tmp/panic-should-not-exist"));
        QCOMPARE(subjects(repo), (QStringList{"base", "main work", "t1", "t2", "t3"}));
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

    // ---- remotes ----

    void remotesAreListedWithoutPasswords()
    {
        TestRepo repo;
        repo.git({"remote", "add", "origin", "https://alice:secret@example.com/x.git"});
        repo.git({"remote", "add", "other", "git@example.com:x.git"});
        repo.git({"remote", "set-url", "--push", "other", "git@example.com:y.git"});
        GitCli git(repo.path());
        const auto list = git.remotes();
        QVERIFY(list);
        QCOMPARE(list.value().size(), 2);
        QCOMPARE(list.value()[0].name, QString("origin"));
        QCOMPARE(list.value()[0].fetchUrl, QString("https://alice@example.com/x.git"));
        QCOMPARE(list.value()[0].pushUrls, QStringList({"https://alice@example.com/x.git"}));
        QCOMPARE(list.value()[1].fetchUrl, QString("git@example.com:x.git"));
        QCOMPARE(list.value()[1].pushUrls, QStringList({"git@example.com:y.git"}));
        for (const GitRemote &r : list.value())
            QVERIFY(!r.fetchUrl.contains("secret") && !r.pushUrls.join(" ").contains("secret"));

        TestRepo none;
        QVERIFY(GitCli(none.path()).remotes().value().isEmpty());
    }

    void addRemoteChecksItsInput()
    {
        TestRepo repo;
        GitCli git(repo.path());
        QVERIFY(git.addRemote("origin", "https://example.com/x.git"));
        QCOMPARE(git.remotes().value().size(), 1);
        QVERIFY(!git.addRemote("origin", "https://example.com/other.git")); // exists
        for (const char *bad : {"", "-x", "--mirror", "a b", "a:b", ".x", "a..b", "x.lock", "a;b", "$(x)"})
            QVERIFY2(!git.addRemote(bad, "https://example.com/x.git"), bad);
        QVERIFY(!git.addRemote("fine", ""));
        QVERIFY(!git.addRemote("fine", "-oProxyCommand=evil"));
        QCOMPARE(git.remotes().value().size(), 1);
    }

    void fetchBringsNewWorkAndForgetsDeletedBranches()
    {
        Cloud cloud;
        TestRepo mine, theirs;
        cloud.connect(mine);
        cloud.connect(theirs);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"push", "-q", "-u", "origin", "main"});
        mine.git({"push", "-q", "origin", "main:gone"});
        mine.git({"fetch", "-q"});
        theirs.git({"pull", "-q", "origin", "main"});
        theirs.write("a.txt", "2\n");
        theirs.commitAll("two");
        theirs.git({"push", "-q", "origin", "main"});
        theirs.git({"push", "-q", "origin", ":gone"});

        GitCli git(mine.path());
        QVERIFY(git.fetch(""));
        QCOMPARE(QString(mine.git({"rev-parse", "origin/main"})), QString(theirs.git({"rev-parse", "HEAD"})));
        QCOMPARE(QString(mine.git({"show", "HEAD:a.txt"})), QString("1\n")); // my branch did not move
        QVERIFY(mine.git({"rev-parse", "--verify", "-q", "origin/gone"}).isEmpty()); // pruned
        QCOMPARE(git.status().value().branch.behind, 1);

        QVERIFY(git.fetch("origin"));
        QVERIFY(!git.fetch("nowhere"));
        QVERIFY(!git.fetch("--all"));
        QVERIFY(!git.fetch("-x"));
    }

    void pullFastForwards()
    {
        Cloud cloud;
        TestRepo mine, theirs;
        cloud.connect(mine);
        cloud.connect(theirs);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"push", "-q", "-u", "origin", "main"});
        theirs.git({"pull", "-q", "origin", "main"});
        theirs.write("a.txt", "2\n");
        theirs.commitAll("two");
        theirs.git({"push", "-q", "origin", "main"});

        GitCli git(mine.path());
        const auto result = git.pull(GitPullMode::FastForwardOnly);
        QVERIFY2(result, qPrintable(result ? "" : result.error().stderrText));
        QCOMPARE(QString(mine.git({"show", "HEAD:a.txt"})), QString("2\n"));
        QCOMPARE(git.status().value().branch.behind, 0);
        // Nothing new: still fine.
        const auto again = git.pull(GitPullMode::FastForwardOnly);
        QVERIFY(again);
        QVERIFY(again.value().stdoutText.contains("Already up to date"));
    }

    void divergedBranchesNeedAMergeOrAnExplicitChoice()
    {
        Cloud cloud;
        TestRepo mine, theirs;
        cloud.connect(mine);
        cloud.connect(theirs);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"push", "-q", "-u", "origin", "main"});
        theirs.git({"pull", "-q", "origin", "main"});
        theirs.write("theirs.txt", "t\n");
        theirs.commitAll("theirs");
        theirs.git({"push", "-q", "origin", "main"});
        mine.write("mine.txt", "m\n");
        mine.commitAll("mine");
        const QByteArray before = mine.git({"rev-parse", "HEAD"});

        GitCli git(mine.path());
        const auto refused = git.pull(GitPullMode::FastForwardOnly);
        QVERIFY(!refused);
        QCOMPARE(refused.error().kind, GitErrorKind::NotFastForward);
        QCOMPARE(mine.git({"rev-parse", "HEAD"}), before); // nothing changed
        QVERIFY(!git.status().value().merging);

        const auto merged = git.pull(GitPullMode::Merge);
        QVERIFY2(merged, qPrintable(merged ? "" : merged.error().stderrText));
        QCOMPARE(QString(mine.git({"rev-list", "--parents", "-n1", "HEAD"}).trimmed()).split(' ').size(), 3);
        QVERIFY(QFileInfo::exists(mine.file("theirs.txt")) && QFileInfo::exists(mine.file("mine.txt")));
    }

    void pullThatConflictsLeavesTheMergeWaiting()
    {
        Cloud cloud;
        TestRepo mine, theirs;
        cloud.connect(mine);
        cloud.connect(theirs);
        mine.write("a.txt", "base\n");
        mine.commitAll("base");
        mine.git({"push", "-q", "-u", "origin", "main"});
        theirs.git({"pull", "-q", "origin", "main"});
        theirs.write("a.txt", "theirs\n");
        theirs.commitAll("theirs");
        theirs.git({"push", "-q", "origin", "main"});
        mine.write("a.txt", "mine\n");
        mine.commitAll("mine");

        GitCli git(mine.path());
        const auto result = git.pull(GitPullMode::Merge);
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::MergeConflict);
        QVERIFY(git.status().value().merging);
        QVERIFY(git.abortMerge());
    }

    void pullWithoutAnUpstreamExplainsItself()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitCli git(repo.path());
        const auto result = git.pull(GitPullMode::FastForwardOnly);
        QVERIFY(!result);
        QVERIFY2(result.error().message.contains("does not track"), qPrintable(result.error().message));
    }

    void pushPublishesABranchAndRemembersIt()
    {
        Cloud cloud;
        TestRepo mine;
        cloud.connect(mine);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        GitCli git(mine.path());

        const auto result = git.push("origin", "main", "main", true, false);
        QVERIFY2(result, qPrintable(result ? "" : result.error().stderrText));
        QCOMPARE(QString(cloud.bare.git({"rev-parse", "main"})), QString(mine.git({"rev-parse", "HEAD"})));
        const auto list = git.branches();
        for (const GitBranch &b : list.value()) {
            if (b.name == "main") {
                QCOMPARE(b.upstream, QString("origin/main"));
                QCOMPARE(b.upstreamRemote, QString("origin"));
                QCOMPARE(b.upstreamBranch, QString("main"));
            }
        }

        // A different name on the remote, and the tracking follows it.
        QVERIFY(git.createBranch("work", "", true));
        mine.write("b.txt", "b\n");
        mine.commitAll("work");
        QVERIFY(git.push("origin", "work", "feature/x", true, false));
        QVERIFY(!cloud.bare.git({"rev-parse", "--verify", "-q", "feature/x"}).isEmpty());
        const auto afterWork = git.branches();
        QVERIFY(afterWork);
        for (const GitBranch &b : afterWork.value()) {
            if (b.name == "work") {
                QCOMPARE(b.upstreamRemote, QString("origin"));
                QCOMPARE(b.upstreamBranch, QString("feature/x"));
            }
        }
    }

    void pushIsRejectedWhenTheRemoteMovedOn()
    {
        Cloud cloud;
        TestRepo mine, theirs;
        cloud.connect(mine);
        cloud.connect(theirs);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"push", "-q", "-u", "origin", "main"});
        theirs.git({"pull", "-q", "origin", "main"});
        theirs.write("t.txt", "t\n");
        theirs.commitAll("theirs");
        theirs.git({"push", "-q", "origin", "main"});
        mine.write("m.txt", "m\n");
        mine.commitAll("mine");

        GitCli git(mine.path());
        const auto rejected = git.push("origin", "main", "main", false, false);
        QVERIFY(!rejected);
        QCOMPARE(rejected.error().kind, GitErrorKind::PushRejected);

        // The lease stops a forced push too, because we never fetched what they pushed.
        const auto stale = git.push("origin", "main", "main", false, true);
        QVERIFY(!stale);
        QCOMPARE(stale.error().kind, GitErrorKind::PushRejected);
        QCOMPARE(QString(cloud.bare.git({"log", "-1", "--format=%s", "main"}).trimmed()), QString("theirs"));
    }

    void forceWithLeaseOverwritesWhatWeHaveSeen()
    {
        Cloud cloud;
        TestRepo mine;
        cloud.connect(mine);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"push", "-q", "-u", "origin", "main"});
        mine.git({"commit", "-q", "--amend", "-m", "one, reworded"});

        GitCli git(mine.path());
        QVERIFY(!git.push("origin", "main", "main", false, false)); // plain push cannot
        const auto result = git.push("origin", "main", "main", false, true);
        QVERIFY2(result, qPrintable(result ? "" : result.error().stderrText));
        QCOMPARE(QString(cloud.bare.git({"log", "-1", "--format=%s", "main"}).trimmed()), QString("one, reworded"));
    }

    void pushChecksNamesAndRemotes()
    {
        Cloud cloud;
        TestRepo mine;
        cloud.connect(mine);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        GitCli git(mine.path());
        QVERIFY(!git.push("--all", "main", "main", false, false));
        QVERIFY(!git.push("", "main", "main", false, false));
        QVERIFY(!git.push("origin", "--delete", "main", false, false));
        QVERIFY(!git.push("origin", "main", "a..b", false, false));
        QVERIFY(!git.push("nowhere", "main", "main", false, false));
        QVERIFY(!git.push("origin", "no-such-branch", "main", false, false));
        QVERIFY(cloud.bare.git({"rev-parse", "--verify", "-q", "main"}).isEmpty());
    }

    void oneBranchGoesToEveryRemote()
    {
        Cloud github, gitlab;
        TestRepo mine;
        mine.git({"remote", "add", "github", github.bare.path()});
        mine.git({"remote", "add", "gitlab", gitlab.bare.path()});
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        GitCli git(mine.path());

        const auto result = pushToRemotes(git, "main", {{"github", "main", true}, {"gitlab", "main", false}}, false);
        QVERIFY2(result, qPrintable(result ? "" : result.error().stderrText));
        QVERIFY(result.value().stderrText.contains("== github: pushed =="));
        QVERIFY(result.value().stderrText.contains("== gitlab: pushed =="));
        const QByteArray head = mine.git({"rev-parse", "HEAD"});
        QCOMPARE(github.bare.git({"rev-parse", "main"}), head);
        QCOMPARE(gitlab.bare.git({"rev-parse", "main"}), head);
        // Only the first remote became what the branch follows.
        const auto listed = git.branches();
        QVERIFY(listed);
        for (const GitBranch &b : listed.value()) {
            if (b.name == "main")
                QCOMPARE(b.upstream, QString("github/main"));
        }

        // The next change goes to both again.
        mine.write("a.txt", "2\n");
        mine.commitAll("two");
        QVERIFY(pushToRemotes(git, "main", {{"github", "main", false}, {"gitlab", "main", false}}, false));
        QCOMPARE(gitlab.bare.git({"rev-parse", "main"}), mine.git({"rev-parse", "HEAD"}));
    }

    void aRemoteThatRefusesDoesNotStopTheOthers()
    {
        Cloud github, gitlab, third;
        TestRepo mine, theirs;
        mine.git({"remote", "add", "github", github.bare.path()});
        mine.git({"remote", "add", "gitlab", gitlab.bare.path()});
        mine.git({"remote", "add", "third", third.bare.path()});
        theirs.git({"remote", "add", "origin", gitlab.bare.path()});
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        GitCli git(mine.path());
        QVERIFY(pushToRemotes(git, "main", {{"github", "main", false}, {"gitlab", "main", false}, {"third", "main", false}}, false));

        // gitlab moves on without us; github and third do not.
        theirs.git({"pull", "-q", "origin", "main"});
        theirs.write("t.txt", "t\n");
        theirs.commitAll("theirs");
        theirs.git({"push", "-q", "origin", "main"});
        mine.write("a.txt", "2\n");
        mine.commitAll("two");

        const auto result = pushToRemotes(git, "main", {{"github", "main", false}, {"gitlab", "main", false}, {"third", "main", false}}, false);
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::PushRejected);
        const QString report = result.error().stderrText;
        QVERIFY2(report.contains("== github: pushed ==") && report.contains("== gitlab: FAILED ==")
                     && report.contains("== third: pushed =="), qPrintable(report));
        const QByteArray head = mine.git({"rev-parse", "HEAD"});
        QCOMPARE(github.bare.git({"rev-parse", "main"}), head);
        QCOMPARE(third.bare.git({"rev-parse", "main"}), head);
        QCOMPARE(QString(gitlab.bare.git({"log", "-1", "--format=%s", "main"}).trimmed()), QString("theirs"));
    }

    void pushingToRemotesUnderADifferentNameAndWithLease()
    {
        Cloud one, two;
        TestRepo mine;
        mine.git({"remote", "add", "one", one.bare.path()});
        mine.git({"remote", "add", "two", two.bare.path()});
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        GitCli git(mine.path());
        QVERIFY(pushToRemotes(git, "main", {{"one", "dev", false}, {"two", "main", false}}, false));
        QVERIFY(!one.bare.git({"rev-parse", "--verify", "-q", "dev"}).isEmpty());
        mine.git({"commit", "-q", "--amend", "-m", "reworded"});
        QVERIFY(!pushToRemotes(git, "main", {{"one", "dev", false}, {"two", "main", false}}, false));
        const auto forced = pushToRemotes(git, "main", {{"one", "dev", false}, {"two", "main", false}}, true);
        QVERIFY(forced);
        QCOMPARE(QString(two.bare.git({"log", "-1", "--format=%s", "main"}).trimmed()), QString("reworded"));
    }

    void pushingToNothingOrAMissingRemoteSaysSo()
    {
        TestRepo mine;
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        GitCli git(mine.path());
        QVERIFY(pushToRemotes(git, "main", {}, false)); // nothing to do is not an error
        const auto result = pushToRemotes(git, "main", {{"nowhere", "main", false}}, false);
        QVERIFY(!result);
        QVERIFY(result.error().stderrText.contains("== nowhere: FAILED =="));

        std::stop_source source;
        source.request_stop();
        Cloud c;
        mine.git({"remote", "add", "c", c.bare.path()});
        const auto cancelled = pushToRemotes(git, "main", {{"c", "main", false}}, false, source.get_token());
        QVERIFY(!cancelled);
        QCOMPARE(cancelled.error().kind, GitErrorKind::Cancelled);
        QVERIFY(c.bare.git({"rev-parse", "--verify", "-q", "main"}).isEmpty());
    }

    void theChosenRemotesAreRememberedPerRepository()
    {
        TestRepo repo, other;
        GitCli git(repo.path());
        QVERIFY(git.rememberedPushRemotes().value().isEmpty()); // never chosen
        QVERIFY(git.setRememberedPushRemotes({"github", "gitlab"}));
        QCOMPARE(git.rememberedPushRemotes().value(), QStringList({"github", "gitlab"}));
        QVERIFY(GitCli(other.path()).rememberedPushRemotes().value().isEmpty());
        QCOMPARE(QString(repo.git({"config", "--local", "panic.pushRemotes"}).trimmed()), QString("github gitlab"));

        QVERIFY(git.setRememberedPushRemotes({"origin"}));
        QCOMPARE(git.rememberedPushRemotes().value(), QStringList({"origin"}));
        QVERIFY(git.setRememberedPushRemotes({})); // forgetting twice is fine
        QVERIFY(git.setRememberedPushRemotes({}));
        QVERIFY(git.rememberedPushRemotes().value().isEmpty());

        QVERIFY(!git.setRememberedPushRemotes({"ok", "-bad"}));
        QVERIFY(!git.setRememberedPushRemotes({"a b"}));
        QVERIFY(git.rememberedPushRemotes().value().isEmpty()); // a refused list saves nothing

        // A hand-edited config with a bad name is read without it.
        repo.git({"config", "--local", "panic.pushRemotes", "good -x bad;name fine"});
        QCOMPARE(git.rememberedPushRemotes().value(), QStringList({"good", "fine"}));
    }

    void branchesSayHowTheyCompareWithTheCurrentOne()
    {
        Cloud cloud;
        TestRepo mine, theirs;
        cloud.connect(mine);
        cloud.connect(theirs);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"push", "-q", "-u", "origin", "main"});
        theirs.git({"pull", "-q", "origin", "main"});
        theirs.git({"switch", "-q", "-c", "feature"});
        theirs.write("f1.txt", "1\n");
        theirs.commitAll("f1");
        theirs.write("f2.txt", "2\n");
        theirs.commitAll("f2");
        theirs.git({"push", "-q", "origin", "feature"});
        mine.write("m.txt", "m\n");
        mine.commitAll("mine"); // main is now one ahead of where feature started
        mine.git({"fetch", "-q"});

        GitCli git(mine.path());
        const auto list = git.branches();
        QVERIFY(list);
        bool sawFeature = false, sawMain = false;
        for (const GitBranch &b : list.value()) {
            if (b.name == "origin/feature") {
                sawFeature = true;
                QVERIFY(b.hasHeadCompare);
                QCOMPARE(b.headAhead, 2);  // two commits we do not have
                QCOMPARE(b.headBehind, 1); // one of ours it lacks
            }
            if (b.name == "main") {
                sawMain = true;
                QVERIFY(b.hasHeadCompare);
                QCOMPARE(b.headAhead, 0);
                QCOMPARE(b.headBehind, 0);
            }
        }
        QVERIFY(sawFeature && sawMain);
    }

    void branchesStillListWhenGitCannotCompare()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        // An older git: it refuses the field, and everything else still works.
        FakeGit fake("case \"$*\" in *ahead-behind*) echo 'fatal: unknown field name: ahead-behind' >&2; exit 128;; esac\nexec git \"$@\"");
        GitCli git(repo.path(), fake.path());
        const auto list = git.branches();
        QVERIFY(list);
        QCOMPARE(list.value().size(), 1);
        QVERIFY(!list.value()[0].hasHeadCompare);
        QCOMPARE(list.value()[0].name, QString("main"));
    }

    void remotesCanBeRenamedReaddressedAndRemoved()
    {
        Cloud cloud;
        TestRepo mine;
        cloud.connect(mine);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"push", "-q", "-u", "origin", "main"});
        GitCli git(mine.path());
        QVERIFY(git.addRemote("second", "https://example.com/two.git"));
        QVERIFY(git.setRememberedPushRemotes({"origin", "second"}));

        QVERIFY(git.setRemoteUrl("second", "https://example.com/other.git"));
        QCOMPARE(git.remotes().value()[1].fetchUrl, QString("https://example.com/other.git"));
        QVERIFY(!git.setRemoteUrl("second", ""));
        QVERIFY(!git.setRemoteUrl("second", "-oProxyCommand=x"));
        QVERIFY(!git.setRemoteUrl("nowhere", "https://example.com/x.git"));
        QVERIFY(!git.setRemoteUrl("-x", "https://example.com/x.git"));

        // Renaming moves the remote branches and the branch's upstream with it.
        QVERIFY(git.renameRemote("origin", "cloud"));
        QCOMPARE(git.rememberedPushRemotes().value(), QStringList({"cloud", "second"}));
        QCOMPARE(git.status().value().branch.upstream, QString("cloud/main"));
        QVERIFY(!git.renameRemote("cloud", "second")); // taken
        QVERIFY(!git.renameRemote("cloud", "-x"));
        QVERIFY(!git.renameRemote("", "x"));

        QVERIFY(git.removeRemote("second"));
        QCOMPARE(git.rememberedPushRemotes().value(), QStringList({"cloud"}));
        QCOMPARE(git.remotes().value().size(), 1);
        QVERIFY(!git.removeRemote("second"));
        QVERIFY(!git.removeRemote("--all"));
        QVERIFY(git.removeRemote("cloud"));
        QVERIFY(git.rememberedPushRemotes().value().isEmpty());
        QVERIFY(git.remotes().value().isEmpty());
    }

    void logListsTheHistoryWithBranchesTagsAndPages()
    {
        TestRepo repo;
        GitCli git(repo.path());
        QVERIFY(git.log(0, 10)); // no commits yet
        QVERIFY(git.log(0, 10).value().isEmpty());

        repo.write("a.txt", "1\n");
        repo.commitAll("first");
        repo.git({"tag", "v1"});
        repo.git({"checkout", "-q", "-b", "feature"});
        repo.write("b.txt", "2\n");
        repo.commitAll("on feature");
        repo.git({"checkout", "-q", "main"});
        repo.write("c.txt", "3\n");
        repo.commitAll("on main");
        repo.git({"merge", "-q", "--no-ff", "-m", "merge feature", "feature"});

        const auto all = git.log(0, 50);
        QVERIFY(all);
        const QList<GitCommit> commits = all.value();
        QCOMPARE(commits.size(), 4);
        QCOMPARE(commits[0].subject, QString("merge feature"));
        QCOMPARE(commits[0].parents.size(), 2);
        QCOMPARE(commits[0].authorName, QString("Test"));
        QCOMPARE(commits[0].authorEmail, QString("test@example.com"));
        QVERIFY(commits[0].time > 1600000000);
        QCOMPARE(commits[0].hash.size(), 40);
        // main is checked out, feature is another branch, v1 is a tag on the first commit.
        auto has = [](const GitCommit &c, const QString &name, GitRef::Kind kind) {
            for (const GitRef &r : c.refs)
                if (r.name == name && r.kind == kind)
                    return true;
            return false;
        };
        QVERIFY(has(commits[0], "main", GitRef::Kind::Branch));
        QVERIFY(commits[0].refs.first().current);
        QVERIFY(has(commits[0], "main", GitRef::Kind::Branch));
        QCOMPARE(commits.last().subject, QString("first"));
        QVERIFY(has(commits.last(), "v1", GitRef::Kind::Tag));
        // A parent never comes before its child.
        QHash<QString, int> position;
        for (int i = 0; i < commits.size(); ++i)
            position[commits[i].hash] = i;
        for (int i = 0; i < commits.size(); ++i)
            for (const QString &parent : commits[i].parents)
                QVERIFY(position.value(parent, 1000) > i);

        // Pages put together are the whole history.
        QList<GitCommit> pages;
        for (size_t skip = 0; skip < 4; skip += 3)
            pages += git.log(skip, 3).value();
        QCOMPARE(pages, commits);
        QVERIFY(git.log(4, 3).value().isEmpty());
        QVERIFY(git.log(0, 0).value().isEmpty());
    }

    void logShowsADetachedHeadAndRemoteBranches()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("first");
        repo.write("a.txt", "2\n");
        repo.commitAll("second");
        repo.git({"update-ref", "refs/remotes/origin/main", "HEAD"});
        repo.git({"checkout", "-q", "--detach", "HEAD~1"});
        repo.git({"branch", "-q", "-D", "main"});
        GitCli git(repo.path());
        const auto commits = git.log(0, 10);
        QVERIFY(commits);
        QCOMPARE(commits.value().size(), 2);
        // The detached HEAD is on "first"; the remote branch on "second".
        const GitCommit &second = commits.value()[0];
        QCOMPARE(second.subject, QString("second"));
        QCOMPARE(second.refs.size(), 1);
        QCOMPARE(second.refs[0].kind, GitRef::Kind::Remote);
        QCOMPARE(second.refs[0].name, QString("origin/main"));
        const GitCommit &first = commits.value()[1];
        QCOMPARE(first.refs.size(), 1);
        QCOMPARE(first.refs[0].kind, GitRef::Kind::Head);
    }

    void commitMessageAndDiff()
    {
        TestRepo repo;
        GitCli git(repo.path());
        repo.write("a.txt", "one\n");
        repo.commitAll("first\n\nwith a body");
        repo.write("a.txt", "one\ntwo\n");
        repo.write("b.txt", "new\n");
        repo.commitAll("second");
        const auto commits = git.log(0, 10).value();
        const QString second = commits[0].hash;
        const QString first = commits[1].hash;

        const auto message = git.commitMessage(first);
        QVERIFY(message);
        QCOMPARE(message.value(), QString("first\n\nwith a body"));

        const auto diff = git.commitDiff(second, {});
        QVERIFY(diff);
        QVERIFY(diff.value().contains("diff --git a/a.txt b/a.txt"));
        QVERIFY(diff.value().contains("+two"));
        QVERIFY(diff.value().contains("diff --git a/b.txt b/b.txt"));
        QVERIFY(!diff.value().contains("commit "));
        const auto one = git.commitDiff(second, {"b.txt"});
        QVERIFY(one);
        QVERIFY(!one.value().contains("a.txt"));
        QVERIFY(one.value().contains("b.txt"));
        // The first commit shows everything as added.
        const auto root = git.commitDiff(first, {});
        QVERIFY(root);
        QVERIFY(root.value().contains("new file mode"));
        // Only commit ids are taken, so nothing is read as an option.
        QVERIFY(!git.commitDiff("--output=/tmp/x", {}));
        QVERIFY(!git.commitMessage("HEAD"));
        QVERIFY(!git.commitMessage("-p"));
    }

    void aMergeCommitIsShownAgainstItsFirstParent()
    {
        TestRepo repo;
        GitCli git(repo.path());
        repo.write("a.txt", "1\n");
        repo.commitAll("base");
        repo.git({"checkout", "-q", "-b", "f"});
        repo.write("f.txt", "f\n");
        repo.commitAll("f");
        repo.git({"checkout", "-q", "main"});
        repo.write("m.txt", "m\n");
        repo.commitAll("m");
        repo.git({"merge", "-q", "--no-ff", "-m", "merge", "f"});
        const QString merge = git.log(0, 1).value()[0].hash;
        const auto diff = git.commitDiff(merge, {});
        QVERIFY(diff);
        QVERIFY(diff.value().contains("diff --git a/f.txt b/f.txt")); // what the merge brought in
        QVERIFY(!diff.value().contains("m.txt"));
        QVERIFY(!diff.value().contains("diff --cc"));
    }

    void tagsCanBeMadeListedAndDeleted()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("first");
        GitCli git(repo.path());
        QVERIFY(git.createTag("v1", "", ""));
        repo.write("a.txt", "2\n");
        repo.commitAll("second");
        QVERIFY(git.createTag("v2", "Release two\n\nwith notes", ""));
        QVERIFY(git.createTag("old", "", "HEAD~1"));

        const auto list = git.tags();
        QVERIFY(list);
        QCOMPARE(list.value().size(), 3);
        const QByteArray first = repo.git({"rev-parse", "--short", "HEAD~1"}).trimmed();
        const QByteArray second = repo.git({"rev-parse", "--short", "HEAD"}).trimmed();
        for (const GitTag &t : list.value()) {
            if (t.name == "v1") {
                QVERIFY(!t.annotated);
                QCOMPARE(t.oid, QString(first));
                QCOMPARE(t.subject, QString("first")); // a plain tag shows its commit's subject
            } else if (t.name == "v2") {
                QVERIFY(t.annotated);
                QCOMPARE(t.oid, QString(second)); // the commit, not the tag object
                QCOMPARE(t.subject, QString("Release two"));
            } else {
                QCOMPARE(t.name, QString("old"));
                QCOMPARE(t.oid, QString(first));
            }
        }

        QVERIFY(!git.createTag("v1", "", "")); // exists
        for (const char *bad : {"", "-x", "a b", "a..b", "HEAD", "@", "x.lock", "a~1"})
            QVERIFY2(!git.createTag(bad, "", ""), bad);
        QVERIFY(!git.createTag("fine", "", "--all"));
        QVERIFY(!git.createTag("fine", "", "no-such-commit"));

        QVERIFY(git.deleteTag("old"));
        QVERIFY(!git.deleteTag("old"));
        QVERIFY(!git.deleteTag("-d"));
        QCOMPARE(git.tags().value().size(), 2);
    }

    void tagsTravelToRemotesAndBack()
    {
        Cloud cloud;
        TestRepo mine, theirs;
        cloud.connect(mine);
        cloud.connect(theirs);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"push", "-q", "-u", "origin", "main"});
        GitCli git(mine.path());
        QVERIFY(git.createTag("v1", "", ""));
        QVERIFY(git.createTag("v2", "two", ""));

        // One tag, then the rest.
        QVERIFY(git.pushTags("origin", "v1"));
        QVERIFY(!cloud.bare.git({"rev-parse", "-q", "--verify", "refs/tags/v1"}).isEmpty());
        QVERIFY(cloud.bare.git({"rev-parse", "-q", "--verify", "refs/tags/v2"}).isEmpty());
        QVERIFY(git.pushTags("origin", ""));
        QVERIFY(!cloud.bare.git({"rev-parse", "-q", "--verify", "refs/tags/v2"}).isEmpty());
        QVERIFY(!git.pushTags("origin", "no-such-tag"));
        QVERIFY(!git.pushTags("-x", ""));
        QVERIFY(!git.pushTags("origin", "a b"));

        // The other side gets them, and a plain fetch is not needed.
        theirs.git({"fetch", "-q", "origin"});
        GitCli other(theirs.path());
        QVERIFY(other.fetchTags("origin"));
        QCOMPARE(other.tags().value().size(), 2);
        QVERIFY(!other.fetchTags("nowhere"));

        // A tag that moved on the remote is never silently replaced, in either direction.
        mine.write("a.txt", "2\n");
        mine.commitAll("two");
        mine.git({"tag", "-f", "v1"});
        const auto refused = git.pushTags("origin", "v1");
        QVERIFY(!refused);
        QCOMPARE(refused.error().kind, GitErrorKind::PushRejected);
        const auto pushedAll = git.pushTags("origin", "");
        QVERIFY(!pushedAll);
        mine.git({"push", "-q", "origin", "main"});
        const QByteArray before = theirs.git({"rev-parse", "v1"});
        cloud.bare.git({"tag", "-f", "v1", "main"}); // someone moves it on the server
        QVERIFY(!other.fetchTags("origin"));
        QCOMPARE(theirs.git({"rev-parse", "v1"}), before);

        // And fetching from every remote at once works.
        QVERIFY(git.fetchTags(""));
    }

    void severalPushAddressesAreListedAndEdited()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitCli git(repo.path());
        QVERIFY(git.addRemote("origin", "git@one.example:me/x.git"));
        {
            const auto list = git.remotes();
            QCOMPARE(list.value()[0].pushUrls, QStringList({"git@one.example:me/x.git"}));
            QVERIFY(!list.value()[0].pushesElsewhere()); // the default
        }

        // The first one added keeps the fetch address in the list: a push still goes there.
        QVERIFY(git.addPushUrl("origin", "git@two.example:me/x.git"));
        {
            const auto list = git.remotes();
            QCOMPARE(list.value()[0].fetchUrl, QString("git@one.example:me/x.git"));
            QCOMPARE(list.value()[0].pushUrls, QStringList({"git@one.example:me/x.git", "git@two.example:me/x.git"}));
            QVERIFY(list.value()[0].pushesElsewhere());
        }
        QVERIFY(!git.addPushUrl("origin", "git@two.example:me/x.git")); // already there
        QVERIFY(!git.addPushUrl("origin", ""));
        QVERIFY(!git.addPushUrl("origin", "-oProxyCommand=x"));
        QVERIFY(!git.addPushUrl("nowhere", "git@a:b.git"));
        QVERIFY(!git.addPushUrl("-x", "git@a:b.git"));

        QVERIFY(git.setPushUrl("origin", "git@two.example:me/x.git", "git@two.example:me/y.git"));
        QCOMPARE(git.remotes().value()[0].pushUrls, QStringList({"git@one.example:me/x.git", "git@two.example:me/y.git"}));
        QVERIFY(!git.setPushUrl("origin", "git@nope:z.git", "git@a:b.git"));
        QVERIFY(!git.setPushUrl("origin", "git@two.example:me/y.git", "git@one.example:me/x.git")); // clashes
        QVERIFY(!git.setPushUrl("origin", "git@two.example:me/y.git", ""));
        QVERIFY(git.setPushUrl("origin", "git@two.example:me/y.git", "git@two.example:me/y.git")); // no change is fine

        // Changing the first one keeps the order.
        QVERIFY(git.setPushUrl("origin", "git@one.example:me/x.git", "git@one.example:me/z.git"));
        QCOMPARE(git.remotes().value()[0].pushUrls, QStringList({"git@one.example:me/z.git", "git@two.example:me/y.git"}));

        QVERIFY(git.removePushUrl("origin", "git@one.example:me/z.git"));
        QCOMPARE(git.remotes().value()[0].pushUrls, QStringList({"git@two.example:me/y.git"}));
        QVERIFY(!git.removePushUrl("origin", "git@one.example:me/z.git"));
        QVERIFY(git.removePushUrl("origin", "git@two.example:me/y.git"));
        // None left: a push goes to the fetch address again.
        QCOMPARE(git.remotes().value()[0].pushUrls, QStringList({"git@one.example:me/x.git"}));
        QVERIFY(!git.remotes().value()[0].pushesElsewhere());
        QVERIFY(repo.git({"config", "--get-all", "remote.origin.pushurl"}).isEmpty());

        // Replacing the default sets a push address of its own.
        QVERIFY(git.setPushUrl("origin", "git@one.example:me/x.git", "git@two.example:me/only.git"));
        QCOMPARE(git.remotes().value()[0].pushUrls, QStringList({"git@two.example:me/only.git"}));
        QCOMPARE(git.remotes().value()[0].fetchUrl, QString("git@one.example:me/x.git"));
    }

    void pushAddressesCanBePickedByTheirRewrittenForm()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        repo.git({"config", "url.https://mirror.example/.insteadOf", "git@one.example:"});
        repo.git({"remote", "add", "origin", "git@one.example:me/x.git"});
        GitCli git(repo.path());
        // The list shows what git will use, so that is what the person can pick.
        QCOMPARE(git.remotes().value()[0].fetchUrl, QString("https://mirror.example/me/x.git"));
        QVERIFY(git.addPushUrl("origin", "git@two.example:me/x.git"));
        QVERIFY(!git.addPushUrl("origin", "https://mirror.example/me/x.git")); // already there, under its shown name
        QVERIFY(git.setPushUrl("origin", "https://mirror.example/me/x.git", "git@three.example:me/x.git"));
        QCOMPARE(repo.git({"config", "--get-all", "remote.origin.pushurl"}).trimmed(),
                 QByteArray("git@three.example:me/x.git\ngit@two.example:me/x.git"));
        QVERIFY(git.removePushUrl("origin", "git@three.example:me/x.git"));
    }

    void pushAddressEditsKeepPasswordsOutOfSightButInTheConfig()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        repo.git({"remote", "add", "origin", "https://alice:secret@example.com/x.git"});
        GitCli git(repo.path());
        QVERIFY(git.addPushUrl("origin", "https://bob@example.org/y.git"));
        const auto list = git.remotes();
        for (const QString &u : list.value()[0].pushUrls)
            QVERIFY2(!u.contains("secret"), qPrintable(u));
        QCOMPARE(list.value()[0].pushUrls.size(), 2);
        // An address is picked by what the list shows, and the password stored with the
        // other one is not lost when the list is written back.
        QVERIFY(git.setPushUrl("origin", "https://bob@example.org/y.git", "https://bob@example.org/z.git"));
        const QByteArray stored = repo.git({"config", "--get-all", "remote.origin.pushurl"});
        QVERIFY(stored.contains("https://alice:secret@example.com/x.git"));
        QVERIFY(stored.contains("example.org/z.git"));
        QVERIFY(git.removePushUrl("origin", "https://alice@example.com/x.git"));
        QVERIFY(!repo.git({"config", "--get-all", "remote.origin.pushurl"}).contains("alice"));
    }

    void aPushToSeveralAddressesSaysHowEachWent()
    {
        Cloud one, two;
        TestRepo mine;
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"remote", "add", "origin", one.bare.path()});
        mine.git({"config", "--add", "remote.origin.pushurl", one.bare.path()});
        mine.git({"config", "--add", "remote.origin.pushurl", two.bare.path()});
        GitCli git(mine.path());

        // Both fine: everything arrives.
        QVERIFY(git.push("origin", "main", "", true, false));
        QVERIFY(!one.bare.git({"rev-parse", "-q", "--verify", "refs/heads/main"}).isEmpty());
        QVERIFY(!two.bare.git({"rev-parse", "-q", "--verify", "refs/heads/main"}).isEmpty());

        // The second refuses (it has a commit we lack): the first got it, and the report says so.
        TestRepo other;
        other.git({"remote", "add", "origin", two.bare.path()});
        other.git({"pull", "-q", "origin", "main"});
        other.write("o.txt", "o\n");
        other.commitAll("elsewhere");
        other.git({"push", "-q", "origin", "main"});
        mine.write("a.txt", "2\n");
        mine.commitAll("two");
        const auto refused = git.push("origin", "main", "", false, false);
        QVERIFY(!refused);
        QCOMPARE(refused.error().kind, GitErrorKind::PushRejected);
        const QString text = refused.error().stderrText;
        QVERIFY2(text.contains("pushed   " + one.bare.path()), qPrintable(text));
        QVERIFY2(text.contains("FAILED   " + two.bare.path() + " (refused)"), qPrintable(text));
        QCOMPARE(one.bare.git({"rev-parse", "main"}).trimmed(), mine.git({"rev-parse", "HEAD"}).trimmed());
    }

    void anUnreachableAddressStopsTheOnesAfterIt()
    {
        Cloud one, three;
        TestRepo mine;
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"remote", "add", "origin", one.bare.path()});
        mine.git({"config", "--add", "remote.origin.pushurl", one.bare.path()});
        mine.git({"config", "--add", "remote.origin.pushurl", mine.path() + "/does-not-exist.git"});
        mine.git({"config", "--add", "remote.origin.pushurl", three.bare.path()});
        GitCli git(mine.path());
        const auto result = git.push("origin", "main", "", false, false);
        QVERIFY(!result);
        const QString text = result.error().stderrText;
        QVERIFY2(text.contains("pushed   " + one.bare.path()), qPrintable(text));
        QVERIFY2(text.contains("FAILED   " + mine.path() + "/does-not-exist.git"), qPrintable(text));
        QVERIFY2(text.contains("not tried " + three.bare.path()), qPrintable(text));
        QVERIFY(three.bare.git({"rev-parse", "-q", "--verify", "refs/heads/main"}).isEmpty());
    }

    void forceWithLeaseReachesEveryAddress()
    {
        Cloud one, two;
        TestRepo mine;
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        mine.git({"remote", "add", "origin", one.bare.path()});
        mine.git({"config", "--add", "remote.origin.pushurl", one.bare.path()});
        mine.git({"config", "--add", "remote.origin.pushurl", two.bare.path()});
        GitCli git(mine.path());
        QVERIFY(git.push("origin", "main", "", true, false));
        mine.git({"commit", "-q", "--amend", "-m", "one, amended"});
        const QByteArray amended = mine.git({"rev-parse", "HEAD"}).trimmed();
        // A bare lease would be refused at the second address, because the first one moved the tracking branch.
        QVERIFY(git.push("origin", "main", "", false, true));
        QCOMPARE(one.bare.git({"rev-parse", "main"}).trimmed(), amended);
        QCOMPARE(two.bare.git({"rev-parse", "main"}).trimmed(), amended);

        // The lease still protects: an address that moved on without us is not overwritten.
        TestRepo other;
        other.git({"remote", "add", "origin", two.bare.path()});
        other.git({"pull", "-q", "origin", "main"});
        other.write("o.txt", "o\n");
        other.commitAll("elsewhere");
        other.git({"push", "-q", "origin", "main"});
        const QByteArray theirs = two.bare.git({"rev-parse", "main"}).trimmed();
        mine.git({"commit", "-q", "--amend", "-m", "amended again"});
        const auto result = git.push("origin", "main", "", false, true);
        QVERIFY(!result);
        QCOMPARE(two.bare.git({"rev-parse", "main"}).trimmed(), theirs);
        QVERIFY2(result.error().stderrText.contains("FAILED   " + two.bare.path()), qPrintable(result.error().stderrText));
    }

    void aSingleAddressPushReportsAsBefore()
    {
        Cloud cloud;
        TestRepo mine;
        cloud.connect(mine);
        mine.write("a.txt", "1\n");
        mine.commitAll("one");
        GitCli git(mine.path());
        QVERIFY(git.push("origin", "main", "", true, false));
        TestRepo other;
        other.git({"remote", "add", "origin", cloud.bare.path()});
        other.git({"pull", "-q", "origin", "main"});
        other.write("o.txt", "o\n");
        other.commitAll("elsewhere");
        other.git({"push", "-q", "origin", "main"});
        mine.write("a.txt", "2\n");
        mine.commitAll("two");
        const auto refused = git.push("origin", "main", "", false, false);
        QVERIFY(!refused);
        QVERIFY(!refused.error().stderrText.contains("Push addresses")); // no summary for one address
    }

    void thePushSummaryReadsGitsOutput()
    {
        const QStringList two = {"git@a.example:x.git", "https://b.example/x.git"};
        // Both fine.
        QString ok = "To git@a.example:x.git\n   111..222  main -> main\n"
                     "fatal: expected 'acknowledgments', received 'packfile'\nwarning: push negotiation failed; proceeding anyway with push\n"
                     "To https://b.example/x.git\n   111..222  main -> main\n";
        QCOMPARE(summarizePushByAddress(two, ok),
                 QString("Push addresses:\n  pushed   git@a.example:x.git\n  pushed   https://b.example/x.git"));
        // The second one refuses.
        QString refused = "To git@a.example:x.git\n   111..222  main -> main\nTo https://b.example/x.git\n"
                          " ! [rejected]        main -> main (non-fast-forward)\nerror: failed to push some refs to 'https://b.example/x.git'\n";
        QCOMPARE(summarizePushByAddress(two, refused),
                 QString("Push addresses:\n  pushed   git@a.example:x.git\n  FAILED   https://b.example/x.git (refused)"));
        // The first cannot be reached: it is the one that failed, the rest were never tried.
        QString dead = "fatal: unable to access 'git@a.example:x.git': Could not resolve host\n";
        QCOMPARE(summarizePushByAddress(two + QStringList{"https://c.example/x.git"}, "To https://b.example/x.git\n   1..2 main -> main\n" + dead),
                 QString("Push addresses:\n  FAILED   git@a.example:x.git (unable to access 'git@a.example:x.git': Could not resolve host)\n"
                         "  pushed   https://b.example/x.git\n"
                         "  not tried https://c.example/x.git (git stopped at the address before)"));
        // A trailing slash does not matter; output that matches nothing gives no summary.
        QVERIFY(!summarizePushByAddress({"https://b.example/x.git/"}, "To https://b.example/x.git\n ! [rejected] m\n").isEmpty());
        QVERIFY(summarizePushByAddress(two, "To somewhere/else.git\n ! [rejected] m\n").isEmpty());
        QVERIFY(summarizePushByAddress(two, "").isEmpty());
        QVERIFY(summarizePushByAddress({}, ok).isEmpty());
    }

    void failuresAreToldApart()
    {
        struct Case {
            const char *stderrText;
            GitErrorKind kind;
        };
        const Case cases[] = {
            {"fatal: Authentication failed for 'https://example.com/x.git/'", GitErrorKind::AuthFailed},
            {"fatal: could not read Username for 'https://example.com': terminal prompts disabled", GitErrorKind::AuthFailed},
            {"git@example.com: Permission denied (publickey).\nfatal: Could not read from remote repository.", GitErrorKind::AuthFailed},
            {"Host key verification failed.", GitErrorKind::AuthFailed},
            {" ! [rejected]        main -> main (fetch first)\nerror: failed to push some refs to 'x'", GitErrorKind::PushRejected},
            {" ! [rejected]        main -> main (stale info)", GitErrorKind::PushRejected},
            {"fatal: Not possible to fast-forward, aborting.", GitErrorKind::NotFastForward},
            {"fatal: repository 'x' does not exist", GitErrorKind::CommandFailed},
        };
        TestRepo repo; // the fake answers every call, including the one that finds the root
        for (const Case &c : cases) {
            FakeGit fake(QString("echo '%1' >&2\nexit 128").arg(QString(c.stderrText).replace("'", "'\\''")));
            GitCli git(repo.path(), fake.path());
            const auto result = git.fetch("");
            QVERIFY(!result);
            QCOMPARE(result.error().kind, c.kind);
        }
    }

    void askpassIsOfferedToGitAndNeverLeaksFromTheEnvironment()
    {
        TestRepo repo;
        qputenv("GIT_ASKPASS", "/evil/askpass");
        FakeGit fake("echo \"A=$GIT_ASKPASS S=$SSH_ASKPASS R=$SSH_ASKPASS_REQUIRE P=$PANIC_ASKPASS_SOCKET T=$GIT_TERMINAL_PROMPT\" >&2\nexit 1");
        GitCli git(repo.path(), fake.path());
        git.setAskpass("/opt/panic-askpass", "/run/user/1/sock");
        const QString text = git.fetch("").error().stderrText;
        QVERIFY2(text.contains("A=/opt/panic-askpass S=/opt/panic-askpass R=force P=/run/user/1/sock T=0"), qPrintable(text));
        qunsetenv("GIT_ASKPASS");

        GitCli plain(repo.path(), fake.path()); // without it, no askpass is set at all
        const QString none = plain.fetch("").error().stderrText;
        QVERIFY2(!none.contains("panic-askpass"), qPrintable(none));
    }

    void fetchCancelledBeforeItStartsDoesNothing()
    {
        TestRepo repo;
        std::stop_source source;
        source.request_stop();
        GitCli git(repo.path());
        const auto result = git.fetch("", source.get_token());
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::Cancelled);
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
