#pragma once

#include "GitTypes.h"

#include <optional>
#include <stop_token>

// What the UI needs from git. Implementations (the git CLI first, maybe
// libgit2 later) hide how it is done.
//
// Contract:
// - Calls are synchronous and may block, so run them off the UI thread.
// - Calls on one instance are not required to be thread-safe. Serialize them.
// - Pass a stop_token to make a call cancellable. A cancelled call returns
//   GitErrorKind::Cancelled and must not leave the repository half-changed.
// - Parsing is not the backend's job. diff() returns raw bytes.
class GitBackend
{
public:
    GitBackend() = default;
    virtual ~GitBackend() = default;

    GitBackend(const GitBackend &) = delete;
    GitBackend &operator=(const GitBackend &) = delete;

    // Top-level directory of the repository. Fails with NotARepository when
    // the working directory is not inside one.
    virtual GitResult<QString> repoRoot(std::stop_token stop = {}) = 0;

    virtual GitResult<GitStatus> status(std::stop_token stop = {}) = 0;

    // Directories that hold at least one tracked file or one untracked file
    // that is not ignored, as paths relative to the repository root ("" is the
    // root itself). A file watcher needs these and nothing more: it skips
    // node_modules and build trees that .gitignore already hides.
    virtual GitResult<QStringList> workTreeDirectories(std::stop_token stop = {}) = 0;

    // Raw unified diff of the given paths. No paths means the whole
    // repository. Name both paths of a rename to see it as a rename.
    // Untracked takes exactly one path and shows the file as all added.
    virtual GitResult<QByteArray> diff(const QStringList &paths, GitDiffSide side,
                                       std::stop_token stop = {}) = 0;

    // The contents of a file as committed at HEAD, byte for byte. `relativePath`
    // is relative to the repository root. The value is empty when HEAD has no such
    // file: an unborn branch, an untracked or new file, a directory.
    virtual GitResult<std::optional<QByteArray>> fileAtHead(const QString &relativePath,
                                                            std::stop_token stop = {}) = 0;

    virtual GitResult<GitOutput> stage(const QStringList &paths, std::stop_token stop = {}) = 0;
    // Settles a conflicted file by taking one side whole and staging that. A
    // side that deleted the file deletes it. Only for unmerged paths.
    virtual GitResult<GitOutput> resolveConflict(const QString &path, GitConflictSide side,
                                                 std::stop_token stop = {}) = 0;
    virtual GitResult<GitOutput> unstage(const QStringList &paths, std::stop_token stop = {}) = 0;

    // Throws away working tree changes to tracked files. Destructive, so
    // callers confirm with the user first.
    virtual GitResult<GitOutput> discard(const QStringList &paths, std::stop_token stop = {}) = 0;

    // Applies a unified diff to the index only. This is how hunk and line
    // staging work: Apply stages the change, Reverse unstages it.
    virtual GitResult<GitOutput> applyToIndex(const QByteArray &patch, GitPatchDirection direction,
                                              std::stop_token stop = {}) = 0;

    // Deletes untracked files and folders. Destructive, so callers confirm
    // with the user first. Ignored files are never touched.
    virtual GitResult<GitOutput> removeUntracked(const QStringList &paths,
                                                 std::stop_token stop = {}) = 0;

    // Applies a unified diff to the working tree only. Reverse throws away
    // the change the patch describes, which is how a single hunk is discarded.
    virtual GitResult<GitOutput> applyToWorktree(const QByteArray &patch,
                                                 GitPatchDirection direction,
                                                 std::stop_token stop = {}) = 0;

    // Applies a whole patch (what `git apply` reads, so also the diff part of a mail
    // made by format-patch). With `checkOnly` nothing is changed: it only says whether
    // the patch would apply. Reverse takes the patch's change out again.
    virtual GitResult<GitOutput> applyPatch(const QByteArray &patch, GitPatchTarget target,
                                            GitPatchDirection direction, bool checkOnly,
                                            std::stop_token stop = {}) = 0;

    // The full message of the latest commit, without trailing blank lines.
    // Fails on a branch with no commits.
    virtual GitResult<QString> lastCommitMessage(std::stop_token stop = {}) = 0;

    // Sets user.name and user.email, for this repository or for every
    // repository of the user (--global).
    virtual GitResult<GitOutput> setIdentity(const QString &name, const QString &email,
                                             bool global, std::stop_token stop = {}) = 0;

    // Commits what is staged. Hook output comes back in GitOutput.
    virtual GitResult<GitOutput> commit(const QString &message, bool amend,
                                        std::stop_token stop = {}) = 0;

    // Local and remote-tracking branches. Remote ones have remote = true and
    // never include "origin/HEAD".
    virtual GitResult<QList<GitBranch>> branches(std::stop_token stop = {}) = 0;

    // Switches to an existing local branch. Git carries uncommitted changes
    // along when it can and refuses when they would be overwritten.
    virtual GitResult<GitOutput> checkout(const QString &branch, std::stop_token stop = {}) = 0;

    // Makes a branch at startPoint (HEAD when empty), optionally switching to
    // it. Starting from "origin/foo" makes a local branch that tracks it.
    virtual GitResult<GitOutput> createBranch(const QString &name, const QString &startPoint,
                                              bool checkoutAfter, std::stop_token stop = {}) = 0;

    // Without force, only a branch that is fully merged can go.
    virtual GitResult<GitOutput> deleteBranch(const QString &name, bool force,
                                              std::stop_token stop = {}) = 0;

    // Merges a branch into the current one. Conflicts are reported as
    // GitErrorKind::MergeConflict, and leave the merge waiting in the
    // repository (see GitStatus::merging).
    virtual GitResult<GitOutput> merge(const QString &branch, GitMergeMode mode,
                                       const QString &message, std::stop_token stop = {}) = 0;

    virtual GitResult<GitOutput> abortMerge(std::stop_token stop = {}) = 0;

    // The message git prepared for the merge in progress, or empty when there
    // is none.
    virtual GitResult<QString> mergeMessage(std::stop_token stop = {}) = 0;

    // ---- rebase ----

    // The commits `rebase(onto)` would replay, oldest first. Merge commits are
    // left out, as a rebase leaves them out.
    virtual GitResult<QList<GitCommit>> rebaseCommits(const QString &onto, std::stop_token stop = {}) = 0;
    // Replays the current branch on top of `onto`. Conflicts come back as
    // GitErrorKind::RebaseConflict and leave the rebase waiting (see
    // GitStatus::rebase). Never opens an editor. Cannot be cancelled once begun.
    virtual GitResult<GitOutput> rebase(const QString &onto, std::stop_token stop = {}) = 0;
    // The same with a plan: commits in the order given, each picked, dropped or
    // folded into the one before. The first kept commit must be a Pick.
    virtual GitResult<GitOutput> rebaseInteractive(const QString &onto, const QList<GitRebaseStep> &steps,
                                                   std::stop_token stop = {}) = 0;
    virtual GitResult<GitOutput> rebaseContinue(std::stop_token stop = {}) = 0;
    virtual GitResult<GitOutput> rebaseSkip(std::stop_token stop = {}) = 0;
    virtual GitResult<GitOutput> rebaseAbort(std::stop_token stop = {}) = 0;

    // ---- remotes ----

    virtual GitResult<QList<GitRemote>> remotes(std::stop_token stop = {}) = 0;

    // Adds a remote. Does not contact it.
    virtual GitResult<GitOutput> addRemote(const QString &name, const QString &url,
                                           std::stop_token stop = {}) = 0;

    // Downloads from one remote, or from all of them when `remote` is empty,
    // and forgets remote branches that were deleted there. Changes no local branch.
    virtual GitResult<GitOutput> fetch(const QString &remote, std::stop_token stop = {}) = 0;

    // Fetches what the current branch tracks, then merges it in. Can fail with
    // NotFastForward (FastForwardOnly) or MergeConflict (Merge). Cancelling
    // stops the download, never the merge.
    virtual GitResult<GitOutput> pull(GitPullMode mode, std::stop_token stop = {}) = 0;

    // Sends local branch `localBranch` to `remoteBranch` on `remote`. With
    // setUpstream the local branch then tracks it. forceWithLease overwrites
    // the remote branch, but only if it is where our last fetch saw it.
    virtual GitResult<GitOutput> push(const QString &remote, const QString &localBranch,
                                      const QString &remoteBranch, bool setUpstream,
                                      bool forceWithLease, std::stop_token stop = {}) = 0;

    // The remotes the user last chose to push the current repository's
    // branches to together. Kept in the repository's own config, as
    // panic.pushRemotes. Empty when never chosen.
    virtual GitResult<QStringList> rememberedPushRemotes(std::stop_token stop = {}) = 0;
    virtual GitResult<GitOutput> setRememberedPushRemotes(const QStringList &remotes,
                                                          std::stop_token stop = {}) = 0;

    // ---- managing remotes ----

    virtual GitResult<GitOutput> removeRemote(const QString &name, std::stop_token stop = {}) = 0;
    // Also renames the remote-tracking branches (origin/x -> new/x) and
    // keeps a remembered push set in step.
    virtual GitResult<GitOutput> renameRemote(const QString &oldName, const QString &newName,
                                              std::stop_token stop = {}) = 0;
    virtual GitResult<GitOutput> setRemoteUrl(const QString &name, const QString &url,
                                              std::stop_token stop = {}) = 0;

    // Push addresses: a remote can send to several (git's `pushurl`), for
    // example the same project on two hosts. With none set a push goes to the
    // fetch address, and the first one added keeps that address in the list.
    // Addresses are given as remotes() shows them (without passwords).
    virtual GitResult<GitOutput> addPushUrl(const QString &remote, const QString &url,
                                            std::stop_token stop = {}) = 0;
    virtual GitResult<GitOutput> setPushUrl(const QString &remote, const QString &oldUrl, const QString &newUrl,
                                            std::stop_token stop = {}) = 0;
    virtual GitResult<GitOutput> removePushUrl(const QString &remote, const QString &url,
                                               std::stop_token stop = {}) = 0;

    // ---- history ----

    // `count` commits of the history from the newest, after skipping `skip`: all
    // local and remote branches, all tags and HEAD, newest first but never a
    // parent before its children (topological order, which a graph needs). Empty
    // when there are no commits. Pages are only consistent while the history does
    // not change between calls.
    virtual GitResult<QList<GitCommit>> log(size_t skip, size_t count, std::stop_token stop = {}) = 0;

    // The whole message of a commit. `revision` is a commit id.
    virtual GitResult<QString> commitMessage(const QString &revision, std::stop_token stop = {}) = 0;

    // Raw unified diff of what a commit changed against its first parent (against
    // nothing for a first commit). No paths means every file. Like diff().
    virtual GitResult<QByteArray> commitDiff(const QString &revision, const QStringList &paths,
                                             std::stop_token stop = {}) = 0;

    // ---- tags ----

    virtual GitResult<QList<GitTag>> tags(std::stop_token stop = {}) = 0;
    // A plain tag on `atRevision` (empty: HEAD), or an annotated one when a
    // message is given.
    virtual GitResult<GitOutput> createTag(const QString &name, const QString &message,
                                           const QString &atRevision, std::stop_token stop = {}) = 0;
    virtual GitResult<GitOutput> deleteTag(const QString &name, std::stop_token stop = {}) = 0;
    // One tag, or every tag when `tag` is empty. Never overwrites a tag that
    // differs on the remote.
    virtual GitResult<GitOutput> pushTags(const QString &remote, const QString &tag,
                                          std::stop_token stop = {}) = 0;
    // Downloads all tags of one remote, or of all remotes when `remote` is
    // empty. Never replaces a tag we already have.
    virtual GitResult<GitOutput> fetchTags(const QString &remote, std::stop_token stop = {}) = 0;
};
