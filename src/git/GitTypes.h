#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <utility>
#include <variant>

// Types shared by every GitBackend implementation. Paths are relative to the
// repository root and use '/' as the separator.

enum class GitErrorKind {
    NotARepository,
    GitNotFound,
    CommandFailed,
    InvalidOutput,
    Cancelled,
    IdentityMissing, // git does not know user.name or user.email
    MergeConflict,   // a merge stopped on conflicts; the repository is now mid-merge
    AuthFailed,      // the remote refused our credentials, or none were given
    PushRejected,    // the remote has commits we lack (or the force-push lease was stale)
    NotFastForward,  // a fast-forward-only pull or merge cannot be done
    RebaseConflict,  // a rebase stopped on conflicts; it waits to be continued, skipped or aborted
};

struct GitError {
    GitErrorKind kind = GitErrorKind::CommandFailed;
    QString message;    // short, readable
    QString stderrText; // raw output from git, if any
    int exitCode = -1;
};

inline GitError gitCancelledError()
{
    GitError error;
    error.kind = GitErrorKind::Cancelled;
    error.message = QStringLiteral("Cancelled");
    return error;
}

// Either a value or a GitError. std::expected would do this but needs C++23.
template <class T>
class [[nodiscard]] GitResult
{
public:
    GitResult(T value) : m_data(std::move(value)) {}
    GitResult(GitError error) : m_data(std::move(error)) {}

    bool ok() const { return std::holds_alternative<T>(m_data); }
    explicit operator bool() const { return ok(); }

    T &value() & { return std::get<T>(m_data); }
    const T &value() const & { return std::get<T>(m_data); }
    T &&value() && { return std::get<T>(std::move(m_data)); }

    const GitError &error() const { return std::get<GitError>(m_data); }

private:
    std::variant<T, GitError> m_data;
};

// What a successful command printed. Hooks and warnings show up here.
struct GitOutput {
    QString stdoutText;
    QString stderrText;
};

// One side of a file's status, using git's own letters
// (see `git status --porcelain=v2`).
enum class GitFileState : char {
    Unmodified = '.',
    Modified = 'M',
    TypeChanged = 'T',
    Added = 'A',
    Deleted = 'D',
    Renamed = 'R',
    Copied = 'C',
};

// Why a file is unmerged, from the two letters git prints for it. "Us" is the
// branch you are on, "them" the one being merged in.
enum class GitConflictKind {
    None,         // not a conflict
    BothModified, // UU
    BothAdded,    // AA
    BothDeleted,  // DD
    AddedByUs,    // AU
    AddedByThem,  // UA
    DeletedByUs,  // DU
    DeletedByThem // UD
};

// Which side of a conflict to take.
enum class GitConflictSide { Ours, Theirs };

// What an interactive rebase does with one commit. Squash and Fixup fold the
// commit into the one before it; Squash keeps its message, Fixup drops it.
enum class GitRebaseAction { Pick, Drop, Squash, Fixup };

struct GitRebaseStep {
    QString hash;
    GitRebaseAction action = GitRebaseAction::Pick;
    QString subject; // for the todo list only

    bool operator==(const GitRebaseStep &) const = default;
};

struct GitStatusEntry {
    QString path;
    QString origPath; // set for renames and copies
    GitFileState index = GitFileState::Unmodified;    // staged side
    GitFileState worktree = GitFileState::Unmodified; // unstaged side
    bool untracked = false;
    bool unmerged = false; // conflict; index and worktree are not meaningful
    GitConflictKind conflict = GitConflictKind::None; // set when unmerged

    bool operator==(const GitStatusEntry &) const = default;
};

struct GitBranchInfo {
    QString head;     // branch name, empty when detached
    QString oid;      // HEAD commit, empty on a branch with no commits yet
    QString upstream; // empty when none
    int ahead = 0;
    int behind = 0;
    bool detached = false;

    bool operator==(const GitBranchInfo &) const = default;
};

// A rebase that stopped and waits for the user.
struct GitRebaseState {
    bool active = false;
    int step = 0;   // the commit it stopped at, counting from 1
    int total = 0;
    QString branch; // the branch being rebased, empty when it was detached

    bool operator==(const GitRebaseState &) const = default;
};

struct GitStatus {
    GitBranchInfo branch;
    QList<GitStatusEntry> entries;
    bool merging = false; // a merge is waiting to be finished or aborted
    GitRebaseState rebase;

    bool operator==(const GitStatus &) const = default;
};

struct GitBranch {
    QString name;     // "main", or "origin/main" for a remote-tracking branch
    bool current = false;
    bool remote = false;
    QString upstream; // local branches only, empty when none
    int ahead = 0;
    int behind = 0;
    bool upstreamGone = false; // the upstream branch was deleted on the remote
    QString upstreamRemote; // local branches: the remote it tracks, e.g. "origin"
    QString upstreamBranch; // ...and the branch's name there, e.g. "main"
    QString oid;      // abbreviated commit id
    QString subject;  // first line of the latest commit message
    // How this branch compares with the commit we are on: it has `headAhead`
    // commits ours lacks, and lacks `headBehind` of ours. Only when git can say.
    bool hasHeadCompare = false;
    int headAhead = 0;
    int headBehind = 0;

    bool operator==(const GitBranch &) const = default;
};

// A name that points at a commit.
struct GitRef {
    enum class Kind { Branch, Remote, Tag, Head }; // Head: HEAD itself, when detached
    QString name; // "main", "origin/main", "v1.0", "HEAD"
    Kind kind = Kind::Branch;
    bool current = false; // HEAD is on this branch (or, for Kind::Head, detached here)

    bool operator==(const GitRef &) const = default;
};

// One commit as the history list shows it.
struct GitCommit {
    QString hash; // full, 40 (or 64) hex digits
    QStringList parents;
    QString authorName;
    QString authorEmail;
    qint64 time = 0; // author time, seconds since 1970
    QString subject;
    QList<GitRef> refs;

    bool operator==(const GitCommit &) const = default;
};

struct GitTag {
    QString name;
    bool annotated = false; // has its own message and tagger, not just a name
    QString oid;            // the commit it points at, abbreviated
    QString subject;        // the tag message's first line, or the commit's for a plain tag

    bool operator==(const GitTag &) const = default;
};

// A configured remote. Passwords inside the URLs are never kept.
struct GitRemote {
    QString name;
    QString fetchUrl;
    // Every address a push goes to, in the order git tries them. When none is
    // set git lists the fetch address, so this is never empty for a real remote.
    QStringList pushUrls;

    QStringList pushAddresses() const { return pushUrls.isEmpty() ? QStringList{fetchUrl} : pushUrls; }
    // True when a push goes somewhere else than the fetch address, or to several places.
    bool pushesElsewhere() const { return pushAddresses() != QStringList{fetchUrl}; }

    bool operator==(const GitRemote &) const = default;
};

enum class GitPullMode {
    FastForwardOnly, // stop when the branches have diverged
    Merge,           // make a merge commit when they have
};

enum class GitMergeMode {
    FastForwardIfPossible, // git's default: no merge commit when none is needed
    NoFastForward,         // always make a merge commit
    FastForwardOnly,       // refuse unless it can fast-forward
};

enum class GitDiffSide {
    Unstaged,  // working tree against the index
    Staged,    // index against HEAD
    Untracked, // a file git does not know yet, shown as all added
    Commit,    // what a commit changed, against its first parent (read only)
};

// What a diff view shows: one file on one side. A rename has both paths. For
// the Commit side `revision` names the commit, and an empty `path` means every
// file of it.
struct GitDiffTarget {
    QString path;
    QString origPath; // set for renames and copies
    GitDiffSide side = GitDiffSide::Unstaged;
    QString revision; // Commit only

    bool operator==(const GitDiffTarget &) const = default;
};

// Where a whole patch goes.
enum class GitPatchTarget {
    Worktree, // the files only
    Index,    // the index only (stage it without touching the files)
    Both,     // files and index together (git apply --index)
};

enum class GitPatchDirection {
    Apply,   // stage the change
    Reverse, // unstage the change
};
