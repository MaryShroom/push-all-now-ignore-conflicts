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

struct GitStatusEntry {
    QString path;
    QString origPath; // set for renames and copies
    GitFileState index = GitFileState::Unmodified;    // staged side
    GitFileState worktree = GitFileState::Unmodified; // unstaged side
    bool untracked = false;
    bool unmerged = false; // conflict; index and worktree are not meaningful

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

struct GitStatus {
    GitBranchInfo branch;
    QList<GitStatusEntry> entries;

    bool operator==(const GitStatus &) const = default;
};

struct GitBranch {
    QString name;
    bool current = false;
};

enum class GitDiffSide {
    Unstaged,  // working tree against the index
    Staged,    // index against HEAD
    Untracked, // a file git does not know yet, shown as all added
};

// What a diff view shows: one file on one side. A rename has both paths.
struct GitDiffTarget {
    QString path;
    QString origPath; // set for renames and copies
    GitDiffSide side = GitDiffSide::Unstaged;

    bool operator==(const GitDiffTarget &) const = default;
};

enum class GitPatchDirection {
    Apply,   // stage the change
    Reverse, // unstage the change
};
