#include "GitCli.h"

#include "BranchName.h"
#include "GitStatusParser.h"

#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace {

class Fd
{
public:
    Fd() = default;
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    ~Fd() { reset(); }

    int get() const { return m_fd; }
    bool valid() const { return m_fd >= 0; }
    void set(int fd)
    {
        reset();
        m_fd = fd;
    }
    void reset()
    {
        if (m_fd >= 0)
            ::close(m_fd);
        m_fd = -1;
    }

private:
    int m_fd = -1;
};

bool makePipe(Fd &read, Fd &write)
{
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) < 0)
        return false;
    read.set(fds[0]);
    write.set(fds[1]);
    return true;
}

void setNonBlocking(int fd)
{
    const int flags = fcntl(fd, F_GETFL);
    if (flags >= 0)
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

// Reads what is available. Closes the fd at end of file or on an error.
void readAvailable(Fd &fd, QByteArray &into)
{
    char buffer[65536];
    while (fd.valid()) {
        const ssize_t n = ::read(fd.get(), buffer, sizeof buffer);
        if (n > 0) {
            into.append(buffer, n);
        } else if (n == 0) {
            fd.reset();
        } else if (errno == EINTR) {
            continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return;
        } else {
            fd.reset();
        }
    }
}

GitError makeError(GitErrorKind kind, const QString &message)
{
    GitError error;
    error.kind = kind;
    error.message = message;
    return error;
}

QString firstLine(const QByteArray &text)
{
    for (const QByteArray &line : text.split('\n')) {
        const QByteArray trimmed = line.trimmed();
        if (!trimmed.isEmpty())
            return QString::fromUtf8(trimmed);
    }
    return {};
}

GitError failureFrom(const QByteArray &err, int exitCode, int signal)
{
    GitError error;
    error.kind = GitErrorKind::CommandFailed;
    error.stderrText = QString::fromUtf8(err);
    error.exitCode = exitCode;
    error.message = firstLine(err);
    if (error.message.isEmpty()) {
        error.message = signal ? QStringLiteral("git was stopped by signal %1").arg(signal)
                               : QStringLiteral("git exited with code %1").arg(exitCode);
    }
    if (error.stderrText.contains(QLatin1String("not a git repository"))
        || error.stderrText.contains(QLatin1String("must be run in a work tree")))
        error.kind = GitErrorKind::NotARepository;
    else if (error.stderrText.contains(QLatin1String("Author identity unknown"))
             || error.stderrText.contains(QLatin1String("Committer identity unknown"))
             || error.stderrText.contains(QLatin1String("unable to auto-detect email address"))
             || error.stderrText.contains(QLatin1String("empty ident name")))
        error.kind = GitErrorKind::IdentityMissing;
    return error;
}

QStringList withPaths(QStringList args, const QStringList &paths)
{
    args << QStringLiteral("--");
    for (const QString &path : paths)
        args << path;
    return args;
}

// A name git would refuse, or one that would be read as an option.
GitError badBranchName(const QString &name)
{
    const QString problem = gitBranchNameProblem(name);
    return makeError(GitErrorKind::CommandFailed, problem.isEmpty() ? QString() : QStringLiteral("Invalid branch name: %1").arg(problem));
}
bool isBad(const GitError &error) { return !error.message.isEmpty(); }

} // namespace

GitCli::GitCli(QString workDir, QString program)
    : m_workDir(std::move(workDir)), m_program(std::move(program))
{
}

GitResult<GitCli::Raw> GitCli::run(const QStringList &args, bool readOnly, const QByteArray *input,
                                   const QString &dir, std::stop_token stop)
{
    if (stop.stop_requested())
        return gitCancelledError();

    // A write to a git that has exited must fail with EPIPE, not kill us.
    static std::once_flag sigpipeOnce;
    std::call_once(sigpipeOnce, [] { std::signal(SIGPIPE, SIG_IGN); });

    std::vector<std::string> argvStrings;
    argvStrings.push_back(m_program.toLocal8Bit().toStdString());
    for (const QString &arg : {QStringLiteral("-C"), dir, QStringLiteral("--no-pager"),
                               QStringLiteral("--literal-pathspecs"), QStringLiteral("-c"),
                               QStringLiteral("color.ui=false")})
        argvStrings.push_back(arg.toUtf8().toStdString());
    for (const QString &arg : args)
        argvStrings.push_back(arg.toUtf8().toStdString());
    std::vector<char *> argv;
    for (std::string &s : argvStrings)
        argv.push_back(s.data());
    argv.push_back(nullptr);

    std::vector<std::string> envStrings;
    for (char **e = environ; e && *e; ++e) {
        const std::string entry(*e);
        if (entry.starts_with("LC_ALL=") || entry.starts_with("LANGUAGE=")
            || entry.starts_with("GIT_OPTIONAL_LOCKS=") || entry.starts_with("GIT_TERMINAL_PROMPT="))
            continue;
        envStrings.push_back(entry);
    }
    envStrings.push_back("LC_ALL=C");
    envStrings.push_back("GIT_TERMINAL_PROMPT=0");
    if (readOnly)
        envStrings.push_back("GIT_OPTIONAL_LOCKS=0");
    std::vector<char *> envp;
    for (std::string &s : envStrings)
        envp.push_back(s.data());
    envp.push_back(nullptr);

    Fd inRead, inWrite, outRead, outWrite, errRead, errWrite, stopFd, pidFd;
    const bool hasInput = input != nullptr;
    if ((hasInput && !makePipe(inRead, inWrite)) || !makePipe(outRead, outWrite)
        || !makePipe(errRead, errWrite))
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("Could not create pipes"));
    stopFd.set(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
    if (!stopFd.valid())
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("Could not create eventfd"));

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    if (hasInput)
        posix_spawn_file_actions_adddup2(&actions, inRead.get(), 0);
    else
        posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, outWrite.get(), 1);
    posix_spawn_file_actions_adddup2(&actions, errWrite.get(), 2);

    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    sigset_t defaults;
    sigset_t blocked;
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGPIPE);
    sigemptyset(&blocked);
    posix_spawnattr_setsigdefault(&attr, &defaults);
    posix_spawnattr_setsigmask(&attr, &blocked);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);

    pid_t pid = 0;
    const int spawnError = posix_spawnp(&pid, argv[0], &actions, &attr, argv.data(), envp.data());
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    if (spawnError != 0) {
        const QString reason = QString::fromLocal8Bit(std::strerror(spawnError));
        const bool missing = spawnError == ENOENT || spawnError == EACCES || spawnError == ENOEXEC;
        return makeError(missing ? GitErrorKind::GitNotFound : GitErrorKind::CommandFailed,
                         QStringLiteral("Could not run '%1': %2").arg(m_program, reason));
    }

    // The child has its own copies of these ends.
    inRead.reset();
    outWrite.reset();
    errWrite.reset();
    setNonBlocking(outRead.get());
    setNonBlocking(errRead.get());
    if (hasInput) {
        setNonBlocking(inWrite.get());
        if (input->isEmpty())
            inWrite.reset();
    }
    // Wakes when the process exits. Without it we fall back to end of output.
    pidFd.set(static_cast<int>(syscall(SYS_pidfd_open, pid, 0)));

    const int stopEvent = stopFd.get();
    std::stop_callback onStop(stop, [stopEvent] {
        const std::uint64_t one = 1;
        (void)!::write(stopEvent, &one, sizeof one);
    });

    Raw raw;
    qsizetype written = 0;
    bool killed = false;
    bool exited = false;
    bool pollFailed = false;

    while (true) {
        if (!pidFd.valid() && !outRead.valid() && !errRead.valid())
            break;

        pollfd fds[5];
        int count = 0;
        int iOut = -1, iErr = -1, iIn = -1, iPid = -1, iStop = -1;
        if (outRead.valid()) {
            iOut = count;
            fds[count++] = {outRead.get(), POLLIN, 0};
        }
        if (errRead.valid()) {
            iErr = count;
            fds[count++] = {errRead.get(), POLLIN, 0};
        }
        if (inWrite.valid()) {
            iIn = count;
            fds[count++] = {inWrite.get(), POLLOUT, 0};
        }
        if (pidFd.valid()) {
            iPid = count;
            fds[count++] = {pidFd.get(), POLLIN, 0};
        }
        if (!raw.cancelled) {
            iStop = count;
            fds[count++] = {stopFd.get(), POLLIN, 0};
        }

        // Only a cancelled git that ignores SIGTERM ever times out.
        const int timeout = (raw.cancelled && !killed) ? 2000 : -1;
        const int ready = ::poll(fds, count, timeout);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            pollFailed = true;
            break;
        }
        if (ready == 0) {
            ::kill(pid, SIGKILL);
            killed = true;
            continue;
        }

        if (iStop >= 0 && fds[iStop].revents) {
            std::uint64_t value;
            (void)!::read(stopFd.get(), &value, sizeof value);
            raw.cancelled = true;
            ::kill(pid, SIGTERM);
        }
        if (iIn >= 0 && fds[iIn].revents) {
            while (written < input->size()) {
                const ssize_t n = ::write(inWrite.get(), input->constData() + written,
                                          static_cast<size_t>(input->size() - written));
                if (n > 0) {
                    written += n;
                } else if (n < 0 && errno == EINTR) {
                    continue;
                } else if (n < 0 && errno == EAGAIN) {
                    break;
                } else {
                    written = input->size(); // git stopped reading
                    break;
                }
            }
            if (written >= input->size())
                inWrite.reset();
        }
        if (iOut >= 0 && fds[iOut].revents)
            readAvailable(outRead, raw.out);
        if (iErr >= 0 && fds[iErr].revents)
            readAvailable(errRead, raw.err);
        if (iPid >= 0 && fds[iPid].revents)
            exited = true;

        if (exited) {
            // A hook may have left a background process holding the pipes
            // open. Take what is there and stop waiting for end of output.
            readAvailable(outRead, raw.out);
            readAvailable(errRead, raw.err);
            break;
        }
    }

    if (pollFailed && !exited)
        ::kill(pid, SIGKILL);

    int wstatus = 0;
    while (::waitpid(pid, &wstatus, 0) < 0 && errno == EINTR) {
    }
    if (WIFEXITED(wstatus)) {
        raw.exitCode = WEXITSTATUS(wstatus);
    } else if (WIFSIGNALED(wstatus)) {
        raw.signal = WTERMSIG(wstatus);
    }
    return raw;
}

GitResult<GitCli::Raw> GitCli::exec(const QStringList &args, bool readOnly, const QByteArray *input,
                                    std::stop_token stop)
{
    const GitResult<QString> root = ensureRoot(stop);
    if (!root)
        return root.error();

    GitResult<Raw> result = run(args, readOnly, input, root.value(), stop);
    if (!result)
        return result;

    const Raw &raw = result.value();
    if (raw.exitCode == 0)
        return result; // finished before the cancel took effect, so keep the result
    if (raw.cancelled)
        return gitCancelledError();
    return failureFrom(raw.err, raw.exitCode, raw.signal);
}

GitResult<GitOutput> GitCli::execForOutput(const QStringList &args, const QByteArray *input,
                                           std::stop_token stop)
{
    GitResult<Raw> result = exec(args, false, input, stop);
    if (!result)
        return result.error();
    return GitOutput{QString::fromUtf8(result.value().out), QString::fromUtf8(result.value().err)};
}

GitResult<QString> GitCli::ensureRoot(std::stop_token stop)
{
    if (!m_root.isEmpty())
        return m_root;
    return repoRoot(stop);
}

GitResult<QString> GitCli::repoRoot(std::stop_token stop)
{
    GitResult<Raw> result =
        run({QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel")}, true, nullptr,
            m_workDir, stop);
    if (!result)
        return result.error();

    const Raw &raw = result.value();
    if (raw.exitCode != 0) {
        if (raw.cancelled)
            return gitCancelledError();
        return failureFrom(raw.err, raw.exitCode, raw.signal);
    }
    QByteArray out = raw.out;
    while (out.endsWith('\n') || out.endsWith('\r'))
        out.chop(1);
    if (out.isEmpty())
        return makeError(GitErrorKind::InvalidOutput, QStringLiteral("git did not print a root"));
    m_root = QString::fromUtf8(out);
    return m_root;
}

GitResult<GitStatus> GitCli::status(std::stop_token stop)
{
    GitResult<Raw> result =
        exec({QStringLiteral("status"), QStringLiteral("--porcelain=v2"), QStringLiteral("-z"),
              QStringLiteral("--branch")},
             true, nullptr, stop);
    if (!result)
        return result.error();
    GitResult<GitStatus> status = parseStatusV2(result.value().out);
    if (status) {
        // git status does not say that a merge is waiting, but MERGE_HEAD does.
        const GitResult<QString> gitDir = ensureGitDir(stop);
        if (gitDir)
            status.value().merging = QFileInfo::exists(gitDir.value() + QStringLiteral("/MERGE_HEAD"));
    }
    return status;
}

GitResult<QString> GitCli::ensureGitDir(std::stop_token stop)
{
    if (!m_gitDir.isEmpty())
        return m_gitDir;
    GitResult<Raw> result = exec({QStringLiteral("rev-parse"), QStringLiteral("--absolute-git-dir")},
                                 true, nullptr, stop);
    if (!result)
        return result.error();
    QByteArray out = result.value().out;
    while (out.endsWith('\n') || out.endsWith('\r'))
        out.chop(1);
    if (out.isEmpty())
        return makeError(GitErrorKind::InvalidOutput, QStringLiteral("git did not print a git directory"));
    m_gitDir = QString::fromUtf8(out);
    return m_gitDir;
}

GitResult<QStringList> GitCli::workTreeDirectories(std::stop_token stop)
{
    GitResult<Raw> result =
        exec({QStringLiteral("ls-files"), QStringLiteral("-z"), QStringLiteral("--cached"),
              QStringLiteral("--others"), QStringLiteral("--exclude-standard")},
             true, nullptr, stop);
    if (!result)
        return result.error();

    QSet<QString> dirs;
    dirs.insert(QString()); // the root
    const QByteArray &out = result.value().out;
    qsizetype pos = 0;
    while (pos < out.size()) {
        qsizetype end = out.indexOf('\0', pos);
        if (end < 0)
            end = out.size();
        const QByteArray file = out.mid(pos, end - pos);
        pos = end + 1;
        for (qsizetype slash = file.indexOf('/'); slash >= 0; slash = file.indexOf('/', slash + 1))
            dirs.insert(QString::fromUtf8(file.left(slash)));
    }
    QStringList list(dirs.begin(), dirs.end());
    list.sort();
    return list;
}

GitResult<QByteArray> GitCli::diff(const QStringList &paths, GitDiffSide side, std::stop_token stop)
{
    // Fixed prefixes, so the output does not depend on diff.noprefix or
    // diff.mnemonicPrefix in the user's configuration.
    QStringList args = {QStringLiteral("diff"),
                        QStringLiteral("--no-color"),
                        QStringLiteral("--no-ext-diff"),
                        QStringLiteral("--src-prefix=a/"),
                        QStringLiteral("--dst-prefix=b/")};

    if (side == GitDiffSide::Untracked) {
        if (paths.size() != 1)
            return makeError(GitErrorKind::CommandFailed,
                             QStringLiteral("An untracked diff needs exactly one path"));
        const GitResult<QString> root = ensureRoot(stop);
        if (!root)
            return root.error();

        // --no-index compares two files outside git's view, here /dev/null
        // against the new file. It exits with 1 when they differ.
        args << QStringLiteral("--no-index") << QStringLiteral("--") << QStringLiteral("/dev/null")
             << paths.first();
        GitResult<Raw> result = run(args, true, nullptr, root.value(), stop);
        if (!result)
            return result.error();
        const Raw &raw = result.value();
        if (raw.exitCode == 0 || raw.exitCode == 1)
            return raw.out;
        if (raw.cancelled)
            return gitCancelledError();
        return failureFrom(raw.err, raw.exitCode, raw.signal);
    }

    args << QStringLiteral("-M");
    if (side == GitDiffSide::Staged)
        args << QStringLiteral("--cached");
    if (!paths.isEmpty())
        args = withPaths(args, paths);

    GitResult<Raw> result = exec(args, true, nullptr, stop);
    if (!result)
        return result.error();
    return result.value().out;
}

GitResult<GitOutput> GitCli::stage(const QStringList &paths, std::stop_token stop)
{
    if (paths.isEmpty())
        return GitOutput{};
    return execForOutput(withPaths({QStringLiteral("add")}, paths), nullptr, stop);
}

GitResult<GitOutput> GitCli::unstage(const QStringList &paths, std::stop_token stop)
{
    if (paths.isEmpty())
        return GitOutput{};
    // `git reset` also works before the first commit, where `restore --staged` does not.
    return execForOutput(withPaths({QStringLiteral("reset"), QStringLiteral("-q")}, paths), nullptr,
                         stop);
}

GitResult<GitOutput> GitCli::discard(const QStringList &paths, std::stop_token stop)
{
    if (paths.isEmpty())
        return GitOutput{};
    return execForOutput(
        withPaths({QStringLiteral("restore"), QStringLiteral("--worktree")}, paths), nullptr, stop);
}

GitResult<GitOutput> GitCli::removeUntracked(const QStringList &paths, std::stop_token stop)
{
    if (paths.isEmpty())
        return GitOutput{};
    // -d so that an untracked folder goes with its files. No -x: ignored files stay.
    return execForOutput(withPaths({QStringLiteral("clean"), QStringLiteral("-f"),
                                    QStringLiteral("-d"), QStringLiteral("-q")},
                                   paths),
                         nullptr, stop);
}

GitResult<GitOutput> GitCli::applyToWorktree(const QByteArray &patch, GitPatchDirection direction,
                                             std::stop_token stop)
{
    QStringList args = {QStringLiteral("apply"), QStringLiteral("--whitespace=nowarn")};
    if (direction == GitPatchDirection::Reverse)
        args << QStringLiteral("--reverse");
    args << QStringLiteral("-");
    return execForOutput(args, &patch, stop);
}

GitResult<GitOutput> GitCli::applyToIndex(const QByteArray &patch, GitPatchDirection direction,
                                          std::stop_token stop)
{
    QStringList args = {QStringLiteral("apply"), QStringLiteral("--cached"),
                        QStringLiteral("--whitespace=nowarn")};
    if (direction == GitPatchDirection::Reverse)
        args << QStringLiteral("--reverse");
    args << QStringLiteral("-");
    return execForOutput(args, &patch, stop);
}

GitResult<QString> GitCli::lastCommitMessage(std::stop_token stop)
{
    GitResult<Raw> result = exec({QStringLiteral("log"), QStringLiteral("-1"),
                                  QStringLiteral("--format=%B")},
                                 true, nullptr, stop);
    if (!result)
        return result.error();
    QString text = QString::fromUtf8(result.value().out);
    while (text.endsWith(QLatin1Char('\n')) || text.endsWith(QLatin1Char('\r')))
        text.chop(1);
    return text;
}

GitResult<GitOutput> GitCli::setIdentity(const QString &name, const QString &email, bool global,
                                         std::stop_token stop)
{
    // A value starting with '-' would be read as an option.
    if (name.trimmed().isEmpty() || email.trimmed().isEmpty() || name.startsWith(QLatin1Char('-'))
        || email.startsWith(QLatin1Char('-')))
        return makeError(GitErrorKind::CommandFailed,
                         QStringLiteral("A name and an email are needed, and neither may start with '-'"));

    const QString scope = global ? QStringLiteral("--global") : QStringLiteral("--local");
    GitOutput all;
    const QList<QPair<QString, QString>> settings = {{QStringLiteral("user.name"), name.trimmed()},
                                                     {QStringLiteral("user.email"), email.trimmed()}};
    for (const auto &[key, value] : settings) {
        GitResult<GitOutput> result =
            execForOutput({QStringLiteral("config"), scope, key, value}, nullptr, stop);
        if (!result)
            return result;
        all.stderrText += result.value().stderrText;
    }
    return all;
}

GitResult<GitOutput> GitCli::commit(const QString &message, bool amend, std::stop_token stop)
{
    QStringList args = {QStringLiteral("commit")};
    if (amend)
        args << QStringLiteral("--amend");
    args << QStringLiteral("-F") << QStringLiteral("-");
    const QByteArray input = message.toUtf8();
    return execForOutput(args, &input, stop);
}

GitResult<QList<GitBranch>> GitCli::branches(std::stop_token stop)
{
    // Fields are separated by 0x1f, which cannot occur in a ref name or a subject line.
    GitResult<Raw> result =
        exec({QStringLiteral("for-each-ref"),
              QStringLiteral("--format=%(HEAD)%1f%(refname)%1f%(upstream:short)%1f"
                             "%(upstream:track,nobracket)%1f%(objectname:short)%1f%(contents:subject)"),
              QStringLiteral("refs/heads"), QStringLiteral("refs/remotes")},
             true, nullptr, stop);
    if (!result)
        return result.error();

    const QString localPrefix = QStringLiteral("refs/heads/");
    const QString remotePrefix = QStringLiteral("refs/remotes/");
    QList<GitBranch> list;
    for (const QByteArray &line : result.value().out.split('\n')) {
        const QList<QByteArray> fields = line.split('\x1f');
        if (fields.size() < 6)
            continue;
        const QString ref = QString::fromUtf8(fields[1]);
        GitBranch branch;
        if (ref.startsWith(localPrefix)) {
            branch.name = ref.mid(localPrefix.size());
        } else if (ref.startsWith(remotePrefix)) {
            branch.name = ref.mid(remotePrefix.size());
            branch.remote = true;
            if (branch.name.endsWith(QLatin1String("/HEAD")))
                continue; // "origin/HEAD" only points at another branch
        } else {
            continue;
        }
        branch.current = fields[0] == "*";
        branch.upstream = QString::fromUtf8(fields[2]);
        const QString track = QString::fromUtf8(fields[3]);
        if (track == QLatin1String("gone")) {
            branch.upstreamGone = true;
        } else {
            for (const QString &part : track.split(QLatin1String(", "))) {
                if (part.startsWith(QLatin1String("ahead ")))
                    branch.ahead = part.mid(6).toInt();
                else if (part.startsWith(QLatin1String("behind ")))
                    branch.behind = part.mid(7).toInt();
            }
        }
        branch.oid = QString::fromLatin1(fields[4]);
        branch.subject = QString::fromUtf8(fields[5]);
        list.append(std::move(branch));
    }
    return list;
}

GitResult<GitOutput> GitCli::checkout(const QString &branch, std::stop_token stop)
{
    if (const GitError bad = badBranchName(branch); isBad(bad))
        return bad;
    return execForOutput({QStringLiteral("switch"), branch}, nullptr, stop);
}

GitResult<GitOutput> GitCli::createBranch(const QString &name, const QString &startPoint,
                                          bool checkoutAfter, std::stop_token stop)
{
    if (const GitError bad = badBranchName(name); isBad(bad))
        return bad;
    if (startPoint.startsWith(QLatin1Char('-')))
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("Invalid start point"));

    QStringList args;
    if (checkoutAfter)
        args = {QStringLiteral("switch"), QStringLiteral("-c"), name};
    else
        args = {QStringLiteral("branch"), name};
    if (!startPoint.isEmpty())
        args << startPoint;
    return execForOutput(args, nullptr, stop);
}

GitResult<GitOutput> GitCli::deleteBranch(const QString &name, bool force, std::stop_token stop)
{
    if (const GitError bad = badBranchName(name); isBad(bad))
        return bad;
    return execForOutput({QStringLiteral("branch"), force ? QStringLiteral("-D") : QStringLiteral("-d"), name},
                         nullptr, stop);
}

GitResult<GitOutput> GitCli::merge(const QString &branch, GitMergeMode mode, const QString &message,
                                   std::stop_token stop)
{
    if (const GitError bad = badBranchName(branch); isBad(bad))
        return bad;
    QStringList args = {QStringLiteral("merge")};
    switch (mode) {
    case GitMergeMode::FastForwardIfPossible: args << QStringLiteral("--ff"); break;
    case GitMergeMode::NoFastForward: args << QStringLiteral("--no-ff"); break;
    case GitMergeMode::FastForwardOnly: args << QStringLiteral("--ff-only"); break;
    }
    // Never open an editor: there is no terminal to show one in.
    args << QStringLiteral("--no-edit");
    if (!message.trimmed().isEmpty())
        args << QStringLiteral("-m") << message;
    args << branch;

    const GitResult<QString> root = ensureRoot(stop);
    if (!root)
        return root.error();
    // A merge is not stopped half way: it leaves the repository either merged
    // or waiting on conflicts, and killing git in between helps nobody.
    GitResult<Raw> result = run(args, false, nullptr, root.value(), {});
    if (!result)
        return result.error();

    const Raw &raw = result.value();
    const QString out = QString::fromUtf8(raw.out);
    const QString err = QString::fromUtf8(raw.err);
    if (raw.exitCode == 0)
        return GitOutput{out, err};
    if (raw.exitCode == 1 && (out.contains(QLatin1String("CONFLICT"))
                              || out.contains(QLatin1String("Automatic merge failed")))) {
        GitError error = makeError(GitErrorKind::MergeConflict,
                                   QStringLiteral("The merge stopped on conflicts"));
        error.stderrText = out + err;
        error.exitCode = raw.exitCode;
        return error;
    }
    return failureFrom(raw.err.isEmpty() ? raw.out : raw.err, raw.exitCode, raw.signal);
}

GitResult<GitOutput> GitCli::abortMerge(std::stop_token stop)
{
    return execForOutput({QStringLiteral("merge"), QStringLiteral("--abort")}, nullptr, stop);
}

GitResult<QString> GitCli::mergeMessage(std::stop_token stop)
{
    const GitResult<QString> gitDir = ensureGitDir(stop);
    if (!gitDir)
        return gitDir.error();
    QFile file(gitDir.value() + QStringLiteral("/MERGE_MSG"));
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    QString text = QString::fromUtf8(file.readAll());
    // Git adds a comment block ("# Conflicts:" ...) for the editor. A commit
    // box has no use for it, and commit would strip it anyway.
    QStringList kept;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (!line.startsWith(QLatin1Char('#')))
            kept << line;
    }
    text = kept.join(QLatin1Char('\n'));
    while (text.endsWith(QLatin1Char('\n')) || text.endsWith(QLatin1Char('\r')))
        text.chop(1);
    return text;
}
