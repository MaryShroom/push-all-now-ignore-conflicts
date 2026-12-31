#pragma once

#include "GitBackend.h"

// GitBackend that runs the `git` command line.
//
// - Each call starts one git process and waits for it with poll(), so there
//   is no polling loop and cancelling is immediate: a stop request wakes the
//   poll, git gets SIGTERM (and SIGKILL if it ignores that for two seconds).
// - Output is C locale, never prompts, and read-only calls set
//   GIT_OPTIONAL_LOCKS=0 so a background refresh does not touch the index.
// - Everything runs from the repository root, so paths are root-relative
//   whichever folder the IDE opened. Pathspecs are literal, not globs.
// - Linux only (posix_spawn, pidfd, eventfd).
class GitCli final : public GitBackend
{
public:
    // workDir: any folder inside the repository. program: the git executable.
    explicit GitCli(QString workDir, QString program = QStringLiteral("git"));

    GitResult<QString> repoRoot(std::stop_token stop = {}) override;
    GitResult<GitStatus> status(std::stop_token stop = {}) override;
    GitResult<QStringList> workTreeDirectories(std::stop_token stop = {}) override;
    GitResult<QByteArray> diff(const QStringList &paths, GitDiffSide side,
                               std::stop_token stop = {}) override;
    GitResult<std::optional<QByteArray>> fileAtHead(const QString &relativePath,
                                                    std::stop_token stop = {}) override;
    GitResult<GitOutput> stage(const QStringList &paths, std::stop_token stop = {}) override;
    GitResult<GitOutput> resolveConflict(const QString &path, GitConflictSide side,
                                         std::stop_token stop = {}) override;
    GitResult<GitOutput> unstage(const QStringList &paths, std::stop_token stop = {}) override;
    GitResult<GitOutput> discard(const QStringList &paths, std::stop_token stop = {}) override;
    GitResult<GitOutput> applyToIndex(const QByteArray &patch, GitPatchDirection direction,
                                      std::stop_token stop = {}) override;
    GitResult<GitOutput> applyPatch(const QByteArray &patch, GitPatchTarget target, GitPatchDirection direction,
                                    bool checkOnly, std::stop_token stop = {}) override;
    GitResult<GitOutput> removeUntracked(const QStringList &paths,
                                         std::stop_token stop = {}) override;
    GitResult<GitOutput> applyToWorktree(const QByteArray &patch, GitPatchDirection direction,
                                         std::stop_token stop = {}) override;
    GitResult<QString> lastCommitMessage(std::stop_token stop = {}) override;
    GitResult<GitOutput> setIdentity(const QString &name, const QString &email, bool global,
                                     std::stop_token stop = {}) override;
    GitResult<GitOutput> commit(const QString &message, bool amend,
                                std::stop_token stop = {}) override;
    GitResult<QList<GitBranch>> branches(std::stop_token stop = {}) override;
    GitResult<GitOutput> checkout(const QString &branch, std::stop_token stop = {}) override;
    GitResult<GitOutput> createBranch(const QString &name, const QString &startPoint,
                                      bool checkoutAfter, std::stop_token stop = {}) override;
    GitResult<GitOutput> deleteBranch(const QString &name, bool force,
                                      std::stop_token stop = {}) override;
    GitResult<GitOutput> merge(const QString &branch, GitMergeMode mode, const QString &message,
                               std::stop_token stop = {}) override;
    GitResult<GitOutput> abortMerge(std::stop_token stop = {}) override;
    GitResult<QList<GitCommit>> rebaseCommits(const QString &onto, std::stop_token stop = {}) override;
    GitResult<GitOutput> rebase(const QString &onto, std::stop_token stop = {}) override;
    GitResult<GitOutput> rebaseInteractive(const QString &onto, const QList<GitRebaseStep> &steps,
                                           std::stop_token stop = {}) override;
    GitResult<GitOutput> rebaseContinue(std::stop_token stop = {}) override;
    GitResult<GitOutput> rebaseSkip(std::stop_token stop = {}) override;
    GitResult<GitOutput> rebaseAbort(std::stop_token stop = {}) override;
    GitResult<QString> mergeMessage(std::stop_token stop = {}) override;
    GitResult<QList<GitRemote>> remotes(std::stop_token stop = {}) override;
    GitResult<GitOutput> addRemote(const QString &name, const QString &url,
                                   std::stop_token stop = {}) override;
    GitResult<GitOutput> fetch(const QString &remote, std::stop_token stop = {}) override;
    GitResult<GitOutput> pull(GitPullMode mode, std::stop_token stop = {}) override;
    GitResult<GitOutput> push(const QString &remote, const QString &localBranch,
                              const QString &remoteBranch, bool setUpstream, bool forceWithLease,
                              std::stop_token stop = {}) override;

    // When git needs a password, passphrase or a yes/no, it runs `program` (git's
    // askpass, and ssh's), which asks the process listening on `socketPath`.
    // Without this git cannot ask, and fails with AuthFailed instead.
    GitResult<QStringList> rememberedPushRemotes(std::stop_token stop = {}) override;
    GitResult<GitOutput> setRememberedPushRemotes(const QStringList &remotes,
                                                  std::stop_token stop = {}) override;

    GitResult<GitOutput> removeRemote(const QString &name, std::stop_token stop = {}) override;
    GitResult<GitOutput> renameRemote(const QString &oldName, const QString &newName,
                                      std::stop_token stop = {}) override;
    GitResult<GitOutput> addPushUrl(const QString &remote, const QString &url, std::stop_token stop = {}) override;
    GitResult<GitOutput> setPushUrl(const QString &remote, const QString &oldUrl, const QString &newUrl,
                                    std::stop_token stop = {}) override;
    GitResult<GitOutput> removePushUrl(const QString &remote, const QString &url, std::stop_token stop = {}) override;
    GitResult<GitOutput> setRemoteUrl(const QString &name, const QString &url,
                                      std::stop_token stop = {}) override;
    GitResult<QList<GitCommit>> log(size_t skip, size_t count, std::stop_token stop = {}) override;
    GitResult<QString> commitMessage(const QString &revision, std::stop_token stop = {}) override;
    GitResult<QByteArray> commitDiff(const QString &revision, const QStringList &paths,
                                     std::stop_token stop = {}) override;
    GitResult<QList<GitTag>> tags(std::stop_token stop = {}) override;
    GitResult<GitOutput> createTag(const QString &name, const QString &message, const QString &atRevision,
                                   std::stop_token stop = {}) override;
    GitResult<GitOutput> deleteTag(const QString &name, std::stop_token stop = {}) override;
    GitResult<GitOutput> pushTags(const QString &remote, const QString &tag, std::stop_token stop = {}) override;
    GitResult<GitOutput> fetchTags(const QString &remote, std::stop_token stop = {}) override;

    void setAskpass(const QString &program, const QString &socketPath);

private:
    // The addresses a push to `remote` goes to, as written in the config
    // (credentials included): its pushurl entries, else its url entries.
    GitResult<QStringList> effectivePushUrls(const QString &remote, std::stop_token stop);
    // The same addresses as git will print them: after url.<base>.insteadOf, and without passwords.
    QStringList shownPushUrls(const QString &remote, const QStringList &raw, std::stop_token stop);
    // Replaces the pushurl entries of `remote` with `urls`, in that order.
    GitResult<GitOutput> writePushUrls(const QString &remote, const QStringList &urls, std::stop_token stop);

    struct Raw {
        QByteArray out;
        QByteArray err;
        int exitCode = -1; // -1 when killed by a signal
        int signal = 0;
        bool cancelled = false;
    };

    GitResult<Raw> run(const QStringList &args, bool readOnly, const QByteArray *input,
                       const QString &dir, std::stop_token stop, const QStringList &extraEnv = {});
    // Runs a rebase command and tells a stop on conflicts from other failures.
    GitResult<GitOutput> runRebase(const QStringList &args, const QStringList &extraEnv);
    // run() in the repository root, with a non-zero exit turned into an error.
    GitResult<Raw> exec(const QStringList &args, bool readOnly, const QByteArray *input,
                        std::stop_token stop);
    GitResult<GitOutput> execForOutput(const QStringList &args, const QByteArray *input,
                                       std::stop_token stop);
    GitResult<GitOutput> mergeRef(const QString &ref, GitMergeMode mode, const QString &message);
    GitResult<QString> ensureRoot(std::stop_token stop);
    // The .git folder (for a worktree or submodule, its own), cached.
    GitResult<QString> ensureGitDir(std::stop_token stop);

    QString m_workDir;
    QString m_program;
    QString m_root; // cached by ensureRoot()
    QString m_gitDir; // cached by ensureGitDir()
    QString m_askpassProgram;
    QString m_askpassSocket;
};
