#include "GitCli.h"
#include "GitLogParser.h"
#include "PushSummary.h"

#include "BranchName.h"
#include "GitStatusParser.h"

#include <QFile>
#include <QRegularExpression>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>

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
    else if (error.stderrText.contains(QLatin1String("Authentication failed"))
             || error.stderrText.contains(QLatin1String("could not read Username"))
             || error.stderrText.contains(QLatin1String("could not read Password"))
             || error.stderrText.contains(QLatin1String("Permission denied (publickey"))
             || error.stderrText.contains(QLatin1String("Permission denied (password"))
             || error.stderrText.contains(QLatin1String("Host key verification failed"))
             || error.stderrText.contains(QLatin1String("terminal prompts disabled"))
             || error.stderrText.contains(QLatin1String("invalid credentials")))
        error.kind = GitErrorKind::AuthFailed;
    else if (error.stderrText.contains(QLatin1String("failed to push some refs"))
             || error.stderrText.contains(QLatin1String("[rejected]"))
             || error.stderrText.contains(QLatin1String("[remote rejected]")))
        error.kind = GitErrorKind::PushRejected;
    else if (error.stderrText.contains(QLatin1String("Not possible to fast-forward"))
             || error.stderrText.contains(QLatin1String("can't be fast-forwarded")))
        error.kind = GitErrorKind::NotFastForward;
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
                                   const QString &dir, std::stop_token stop, const QStringList &extraEnv)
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
    for (const QString &extra : extraEnv) {
        const std::string entry = extra.toUtf8().toStdString();
        const std::string name = entry.substr(0, entry.find('=') + 1);
        std::erase_if(envStrings, [&](const std::string &e) { return e.starts_with(name); });
        envStrings.push_back(entry);
    }
    envStrings.push_back("LC_ALL=C");
    envStrings.push_back("GIT_TERMINAL_PROMPT=0");
    if (readOnly)
        envStrings.push_back("GIT_OPTIONAL_LOCKS=0");
    if (!m_askpassProgram.isEmpty()) {
        // Drop whatever the user's session has, so a stray askpass cannot answer for us.
        for (size_t i = 0; i < envStrings.size();) {
            const std::string &e = envStrings[i];
            if (e.starts_with("GIT_ASKPASS=") || e.starts_with("SSH_ASKPASS=") || e.starts_with("SSH_ASKPASS_REQUIRE=")
                || e.starts_with("PANIC_ASKPASS_SOCKET="))
                envStrings.erase(envStrings.begin() + std::ptrdiff_t(i));
            else
                ++i;
        }
        const std::string program = m_askpassProgram.toLocal8Bit().toStdString();
        envStrings.push_back("GIT_ASKPASS=" + program);
        envStrings.push_back("SSH_ASKPASS=" + program);
        envStrings.push_back("SSH_ASKPASS_REQUIRE=force"); // ssh uses it even with a terminal
        envStrings.push_back("PANIC_ASKPASS_SOCKET=" + m_askpassSocket.toLocal8Bit().toStdString());
    }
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

namespace {

QString readSmallFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.read(4096)).trimmed();
}

// A rebase leaves its state in the git folder: rebase-merge/ for the usual
// kind, rebase-apply/ for the older one (which `git am` also uses).
GitRebaseState readRebaseState(const QString &gitDir)
{
    GitRebaseState state;
    QString branch;
    if (QFileInfo(gitDir + QStringLiteral("/rebase-merge")).isDir()) {
        const QString dir = gitDir + QStringLiteral("/rebase-merge/");
        state.step = readSmallFile(dir + QStringLiteral("msgnum")).toInt();
        state.total = readSmallFile(dir + QStringLiteral("end")).toInt();
        branch = readSmallFile(dir + QStringLiteral("head-name"));
    } else if (QFileInfo(gitDir + QStringLiteral("/rebase-apply")).isDir()
               && !QFileInfo::exists(gitDir + QStringLiteral("/rebase-apply/applying"))) {
        const QString dir = gitDir + QStringLiteral("/rebase-apply/");
        state.step = readSmallFile(dir + QStringLiteral("next")).toInt();
        state.total = readSmallFile(dir + QStringLiteral("last")).toInt();
        branch = readSmallFile(dir + QStringLiteral("head-name"));
    } else {
        return state;
    }
    state.active = true;
    static const QString prefix = QStringLiteral("refs/heads/");
    state.branch = branch.startsWith(prefix) ? branch.mid(prefix.size()) : QString();
    return state;
}

} // namespace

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
        if (gitDir) {
            status.value().merging = QFileInfo::exists(gitDir.value() + QStringLiteral("/MERGE_HEAD"));
            status.value().rebase = readRebaseState(gitDir.value());
        }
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

GitResult<std::optional<QByteArray>> GitCli::fileAtHead(const QString &relativePath, std::stop_token stop)
{
    const GitResult<QString> root = ensureRoot(stop);
    if (!root)
        return root.error();
    // cat-file gives the blob as stored: no filters, no line ending conversion.
    GitResult<Raw> result = run({QStringLiteral("cat-file"), QStringLiteral("blob"),
                                 QStringLiteral("HEAD:") + relativePath},
                                true, nullptr, root.value(), stop);
    if (!result)
        return result.error();
    const Raw &raw = result.value();
    if (raw.exitCode == 0)
        return std::optional<QByteArray>(raw.out);
    if (raw.cancelled)
        return gitCancelledError();
    if (raw.signal != 0)
        return failureFrom(raw.err, raw.exitCode, raw.signal);
    return std::optional<QByteArray>(); // not in HEAD, or no HEAD yet
}

GitResult<GitOutput> GitCli::stage(const QStringList &paths, std::stop_token stop)
{
    if (paths.isEmpty())
        return GitOutput{};
    return execForOutput(withPaths({QStringLiteral("add")}, paths), nullptr, stop);
}

GitResult<GitOutput> GitCli::resolveConflict(const QString &path, GitConflictSide side,
                                             std::stop_token stop)
{
    if (path.isEmpty())
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("No file given"));
    // The index holds the sides of an unmerged path as stages 1 (base), 2
    // (ours) and 3 (theirs). A side that deleted the file has no stage.
    const GitResult<GitOutput> listed = execForOutput(
        withPaths({QStringLiteral("ls-files"), QStringLiteral("-u"), QStringLiteral("-z")}, {path}), nullptr,
        stop);
    if (!listed)
        return listed.error();
    const int wanted = side == GitConflictSide::Ours ? 2 : 3;
    bool unmerged = false;
    bool present = false;
    for (const QString &record : listed.value().stdoutText.split(QChar(0), Qt::SkipEmptyParts)) {
        const qsizetype tab = record.indexOf(QChar('\t'));
        const QStringList head = (tab < 0 ? record : record.left(tab)).split(QChar(' '));
        if (head.size() != 3)
            continue;
        unmerged = true;
        present = present || head[2].toInt() == wanted;
    }
    if (!unmerged)
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("%1 is not in conflict").arg(path));

    if (present) {
        const GitResult<GitOutput> taken = execForOutput(
            withPaths({QStringLiteral("checkout"), side == GitConflictSide::Ours ? QStringLiteral("--ours")
                                                                                 : QStringLiteral("--theirs")},
                      {path}),
            nullptr, stop);
        if (!taken)
            return taken.error();
        return execForOutput(withPaths({QStringLiteral("add")}, {path}), nullptr, stop);
    }
    return execForOutput(withPaths({QStringLiteral("rm"), QStringLiteral("-q"), QStringLiteral("-f")}, {path}),
                         nullptr, stop);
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

GitResult<GitOutput> GitCli::applyPatch(const QByteArray &patch, GitPatchTarget target, GitPatchDirection direction,
                                        bool checkOnly, std::stop_token stop)
{
    QStringList args = {QStringLiteral("apply"), QStringLiteral("--whitespace=nowarn")};
    if (checkOnly)
        args << QStringLiteral("--check");
    if (target == GitPatchTarget::Index)
        args << QStringLiteral("--cached");
    else if (target == GitPatchTarget::Both) {
        // `apply --index` refuses files whose index entry has no stat data, which is what an
        // earlier `apply --cached` (staging a hunk) leaves behind. Refreshing fixes that. It
        // exits non-zero when a file is modified, which is not an error here.
        (void)exec({QStringLiteral("update-index"), QStringLiteral("-q"), QStringLiteral("--refresh")}, false, nullptr, stop);
        args << QStringLiteral("--index");
    }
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
    const QString base = QStringLiteral("--format=%(HEAD)%1f%(refname)%1f%(upstream:short)%1f"
                                        "%(upstream:track,nobracket)%1f%(objectname:short)%1f%(contents:subject)%1f"
                                        "%(upstream:remotename)%1f%(upstream:remoteref)");
    // "ahead-behind" needs git 2.41. Without it, or with no commit to compare to, go without.
    GitResult<Raw> result = exec({QStringLiteral("for-each-ref"), base + QStringLiteral("%1f%(ahead-behind:HEAD)"),
                                  QStringLiteral("refs/heads"), QStringLiteral("refs/remotes")},
                                 true, nullptr, stop);
    if (!result && result.error().kind != GitErrorKind::Cancelled)
        result = exec({QStringLiteral("for-each-ref"), base, QStringLiteral("refs/heads"), QStringLiteral("refs/remotes")},
                      true, nullptr, stop);
    if (!result)
        return result.error();

    const QString localPrefix = QStringLiteral("refs/heads/");
    const QString remotePrefix = QStringLiteral("refs/remotes/");
    QList<GitBranch> list;
    for (const QByteArray &line : result.value().out.split('\n')) {
        const QList<QByteArray> fields = line.split('\x1f');
        if (fields.size() < 8)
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
        branch.upstreamRemote = QString::fromUtf8(fields[6]);
        const QString remoteRef = QString::fromUtf8(fields[7]);
        const QString headsPrefix = QStringLiteral("refs/heads/");
        if (remoteRef.startsWith(headsPrefix))
            branch.upstreamBranch = remoteRef.mid(headsPrefix.size());
        if (fields.size() >= 9) { // "3 1": ahead 3, behind 1
            const QList<QByteArray> counts = fields[8].trimmed().split(' ');
            bool okAhead = false, okBehind = false;
            if (counts.size() == 2) {
                const int a = counts[0].toInt(&okAhead);
                const int b = counts[1].toInt(&okBehind);
                if (okAhead && okBehind) {
                    branch.hasHeadCompare = true;
                    branch.headAhead = a;
                    branch.headBehind = b;
                }
            }
        }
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
    Q_UNUSED(stop);
    return mergeRef(branch, mode, message);
}

GitResult<GitOutput> GitCli::mergeRef(const QString &branch, GitMergeMode mode, const QString &message)
{
    const std::stop_token stop;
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

// ---- remotes ----

namespace {
// Remote names are ref-like. Anything git would refuse, or that could pass for an option.
bool badRemoteName(const QString &name)
{
    if (name.isEmpty() || name.startsWith(QLatin1Char('-')) || name.startsWith(QLatin1Char('.')))
        return true;
    for (QChar c : name) {
        if (c.unicode() < 0x21 || c.unicode() == 0x7f || QStringLiteral("~^:?*[\\@{}\"'`$;&|<>()").contains(c))
            return true;
    }
    return name.contains(QLatin1String("..")) || name.endsWith(QLatin1Char('/')) || name.endsWith(QLatin1String(".lock"));
}

// "https://user:secret@host/x" -> "https://user@host/x". Never keep or show a password.
QString withoutPassword(QString url)
{
    const int scheme = url.indexOf(QLatin1String("://"));
    if (scheme < 0)
        return url; // scp-style "git@host:path" and local paths hold no password
    const int authorityStart = scheme + 3;
    int authorityEnd = url.indexOf(QLatin1Char('/'), authorityStart);
    if (authorityEnd < 0)
        authorityEnd = url.size();
    const int at = url.lastIndexOf(QLatin1Char('@'), authorityEnd - 1);
    if (at < authorityStart)
        return url;
    const int colon = url.indexOf(QLatin1Char(':'), authorityStart);
    if (colon >= authorityStart && colon < at)
        url.remove(colon, at - colon);
    return url;
}

GitError badRemote(const QString &name)
{
    return makeError(GitErrorKind::CommandFailed, QStringLiteral("Invalid remote name: %1").arg(name));
}
} // namespace

GitResult<QList<GitRemote>> GitCli::remotes(std::stop_token stop)
{
    GitResult<Raw> result = exec({QStringLiteral("remote"), QStringLiteral("-v")}, true, nullptr, stop);
    if (!result)
        return result.error();
    QList<GitRemote> list;
    for (const QByteArray &line : result.value().out.split('\n')) {
        // "origin\thttps://host/x (fetch)"
        const int tab = line.indexOf('\t');
        const int space = line.lastIndexOf(' ');
        if (tab <= 0 || space < tab)
            continue;
        const QString name = QString::fromUtf8(line.left(tab));
        const QString url = withoutPassword(QString::fromUtf8(line.mid(tab + 1, space - tab - 1)));
        const QByteArray kind = line.mid(space + 1);
        int index = -1;
        for (int i = 0; i < list.size(); ++i) {
            if (list[i].name == name)
                index = i;
        }
        if (index < 0) {
            list.append(GitRemote{name, QString(), QStringList()}); // spelled out: newer Qt finds a bare {..} ambiguous
            index = int(list.size()) - 1;
        }
        if (kind == "(fetch)")
            list[index].fetchUrl = url;
        else if (kind == "(push)")
            list[index].pushUrls << url;
    }
    return list;
}

GitResult<GitOutput> GitCli::addRemote(const QString &name, const QString &url, std::stop_token stop)
{
    if (badRemoteName(name))
        return badRemote(name);
    if (url.trimmed().isEmpty() || url.startsWith(QLatin1Char('-')))
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("Invalid remote address"));
    return execForOutput({QStringLiteral("remote"), QStringLiteral("add"), QStringLiteral("--"), name, url.trimmed()},
                         nullptr, stop);
}

GitResult<GitOutput> GitCli::fetch(const QString &remote, std::stop_token stop)
{
    QStringList args = {QStringLiteral("fetch"), QStringLiteral("--prune")};
    if (remote.isEmpty()) {
        args << QStringLiteral("--all");
    } else {
        if (badRemoteName(remote))
            return badRemote(remote);
        args << remote;
    }
    return execForOutput(args, nullptr, stop);
}

GitResult<GitOutput> GitCli::pull(GitPullMode mode, std::stop_token stop)
{
    // Does the branch track anything? Better to say so than to let git guess a remote.
    GitResult<Raw> upstream = run({QStringLiteral("rev-parse"), QStringLiteral("--abbrev-ref"), QStringLiteral("--symbolic-full-name"),
                                   QStringLiteral("@{upstream}")},
                                  true, nullptr, m_workDir, stop);
    if (!upstream)
        return upstream.error();
    if (upstream.value().cancelled)
        return gitCancelledError();
    if (upstream.value().exitCode != 0)
        return makeError(GitErrorKind::CommandFailed,
                         QStringLiteral("This branch does not track a remote branch. Push it first, or pick one with: git branch --set-upstream-to"));

    // Download first. This is the part that can be cancelled.
    GitResult<GitOutput> fetched = execForOutput({QStringLiteral("fetch"), QStringLiteral("--prune")}, nullptr, stop);
    if (!fetched)
        return fetched.error();

    GitResult<GitOutput> merged = mergeRef(QStringLiteral("@{upstream}"),
                                           mode == GitPullMode::FastForwardOnly ? GitMergeMode::FastForwardOnly
                                                                                : GitMergeMode::FastForwardIfPossible,
                                           QString());
    if (!merged)
        return merged.error();
    GitOutput out = merged.value();
    out.stderrText = fetched.value().stderrText + out.stderrText;
    return out;
}

GitResult<GitOutput> GitCli::push(const QString &remote, const QString &localBranch, const QString &remoteBranch,
                                  bool setUpstream, bool forceWithLease, std::stop_token stop)
{
    if (badRemoteName(remote))
        return badRemote(remote);
    if (const GitError bad = badBranchName(localBranch); isBad(bad))
        return bad;
    const QString target = remoteBranch.isEmpty() ? localBranch : remoteBranch;
    if (const GitError bad = badBranchName(target); isBad(bad))
        return bad;
    // A remote with several push addresses is pushed to once per address.
    QStringList addresses;
    if (GitResult<QStringList> raw = effectivePushUrls(remote, stop); raw && raw.value().size() > 1) {
        addresses = shownPushUrls(remote, raw.value(), stop);
    }
    const bool several = addresses.size() > 1;

    QStringList args = {QStringLiteral("push")};
    if (setUpstream)
        args << QStringLiteral("--set-upstream");
    if (forceWithLease) {
        if (several) {
            // A bare --force-with-lease compares with the remote-tracking branch as it is
            // when each address is tried, and the first address already moved it: every
            // later one would be refused as stale. Fix what we expect before pushing.
            QString expect;
            GitResult<Raw> tip = run({QStringLiteral("rev-parse"), QStringLiteral("-q"), QStringLiteral("--verify"),
                                      QStringLiteral("refs/remotes/%1/%2^{commit}").arg(remote, target)},
                                     true, nullptr, m_workDir, stop);
            if (tip && tip.value().exitCode == 0)
                expect = QString::fromUtf8(tip.value().out).trimmed();
            args << QStringLiteral("--force-with-lease=refs/heads/%1:%2").arg(target, expect);
        } else {
            args << QStringLiteral("--force-with-lease");
        }
    }
    args << remote << QStringLiteral("refs/heads/%1:refs/heads/%2").arg(localBranch, target);
    GitResult<GitOutput> result = execForOutput(args, nullptr, stop);
    if (result || !several || result.error().kind == GitErrorKind::Cancelled)
        return result;
    GitError error = result.error();
    if (const QString summary = summarizePushByAddress(addresses, error.stderrText); !summary.isEmpty())
        error.stderrText = summary + QStringLiteral("\n\n") + error.stderrText;
    return error;
}

QStringList GitCli::shownPushUrls(const QString &remote, const QStringList &raw, std::stop_token stop)
{
    QStringList shown;
    GitResult<Raw> result = run({QStringLiteral("remote"), QStringLiteral("get-url"), QStringLiteral("--push"),
                                 QStringLiteral("--all"), remote},
                                true, nullptr, m_workDir, stop);
    if (result && result.value().exitCode == 0) {
        for (const QByteArray &line : result.value().out.split('\n')) {
            if (!line.isEmpty())
                shown << withoutPassword(QString::fromUtf8(line));
        }
    }
    if (shown.size() != raw.size()) { // cannot pair them up: show what is stored
        shown.clear();
        for (const QString &url : raw)
            shown << withoutPassword(url);
    }
    return shown;
}

GitResult<QStringList> GitCli::effectivePushUrls(const QString &remote, std::stop_token stop)
{
    auto all = [&](const QString &key) -> GitResult<QStringList> {
        GitResult<Raw> result = run({QStringLiteral("config"), QStringLiteral("--get-all"), key}, true, nullptr,
                                    m_workDir, stop);
        if (!result)
            return result.error();
        if (result.value().cancelled)
            return gitCancelledError();
        QStringList values;
        if (result.value().exitCode == 0) { // 1 means "not set"
            for (const QByteArray &line : result.value().out.split('\n')) {
                if (!line.isEmpty())
                    values << QString::fromUtf8(line);
            }
        }
        return values;
    };
    GitResult<QStringList> pushUrls = all(QStringLiteral("remote.%1.pushurl").arg(remote));
    if (!pushUrls || !pushUrls.value().isEmpty())
        return pushUrls;
    GitResult<QStringList> urls = all(QStringLiteral("remote.%1.url").arg(remote));
    if (urls && urls.value().isEmpty())
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("No such remote: %1").arg(remote));
    return urls;
}

GitResult<GitOutput> GitCli::writePushUrls(const QString &remote, const QStringList &urls, std::stop_token stop)
{
    const QString key = QStringLiteral("remote.%1.pushurl").arg(remote);
    GitResult<Raw> cleared = run({QStringLiteral("config"), QStringLiteral("--unset-all"), key}, false, nullptr,
                                 m_workDir, stop);
    if (!cleared)
        return cleared.error();
    if (cleared.value().cancelled)
        return gitCancelledError();
    if (cleared.value().exitCode != 0 && cleared.value().exitCode != 5) // 5: there was none
        return makeError(GitErrorKind::CommandFailed, QString::fromUtf8(cleared.value().err).trimmed());
    GitOutput out;
    for (const QString &url : urls) {
        GitResult<GitOutput> added =
            execForOutput({QStringLiteral("config"), QStringLiteral("--add"), key, url}, nullptr, stop);
        if (!added)
            return added;
    }
    return out;
}

namespace {
GitError badPushUrl()
{
    return makeError(GitErrorKind::CommandFailed, QStringLiteral("Invalid push address"));
}
// Which stored address `given` means: as stored, without its password, or as git prints it.
qsizetype indexOfAddress(const QStringList &raw, const QStringList &shown, const QString &given)
{
    for (qsizetype i = 0; i < raw.size(); ++i) {
        if (raw[i] == given || withoutPassword(raw[i]) == given || shown[i] == given)
            return i;
    }
    return -1;
}
} // namespace

GitResult<GitOutput> GitCli::addPushUrl(const QString &remote, const QString &url, std::stop_token stop)
{
    if (badRemoteName(remote))
        return badRemote(remote);
    const QString added = url.trimmed();
    if (added.isEmpty() || added.startsWith(QLatin1Char('-')))
        return badPushUrl();
    GitResult<QStringList> current = effectivePushUrls(remote, stop);
    if (!current)
        return current.error();
    QStringList list = current.value();
    if (indexOfAddress(list, shownPushUrls(remote, list, stop), added) >= 0)
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("%1 is already a push address of %2").arg(added, remote));
    list << added;
    return writePushUrls(remote, list, stop);
}

GitResult<GitOutput> GitCli::setPushUrl(const QString &remote, const QString &oldUrl, const QString &newUrl,
                                        std::stop_token stop)
{
    if (badRemoteName(remote))
        return badRemote(remote);
    const QString replacement = newUrl.trimmed();
    if (replacement.isEmpty() || replacement.startsWith(QLatin1Char('-')))
        return badPushUrl();
    GitResult<QStringList> current = effectivePushUrls(remote, stop);
    if (!current)
        return current.error();
    QStringList list = current.value();
    const QStringList shown = shownPushUrls(remote, list, stop);
    const qsizetype at = indexOfAddress(list, shown, oldUrl);
    if (at < 0)
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("%1 is not a push address of %2").arg(oldUrl, remote));
    const qsizetype clash = indexOfAddress(list, shown, replacement);
    if (clash >= 0 && clash != at)
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("%1 is already a push address of %2").arg(replacement, remote));
    list[at] = replacement;
    return writePushUrls(remote, list, stop);
}

GitResult<GitOutput> GitCli::removePushUrl(const QString &remote, const QString &url, std::stop_token stop)
{
    if (badRemoteName(remote))
        return badRemote(remote);
    GitResult<QStringList> current = effectivePushUrls(remote, stop);
    if (!current)
        return current.error();
    QStringList list = current.value();
    const qsizetype at = indexOfAddress(list, shownPushUrls(remote, list, stop), url);
    if (at < 0)
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("%1 is not a push address of %2").arg(url, remote));
    list.removeAt(at);
    return writePushUrls(remote, list, stop); // none left: pushes go to the fetch address again
}

void GitCli::setAskpass(const QString &program, const QString &socketPath)
{
    m_askpassProgram = program;
    m_askpassSocket = socketPath;
}

GitResult<QStringList> GitCli::rememberedPushRemotes(std::stop_token stop)
{
    GitResult<Raw> result = run({QStringLiteral("config"), QStringLiteral("--local"), QStringLiteral("--get"),
                                 QStringLiteral("panic.pushRemotes")},
                                true, nullptr, m_workDir, stop);
    if (!result)
        return result.error();
    if (result.value().cancelled)
        return gitCancelledError();
    QStringList names;
    if (result.value().exitCode == 0) { // 1 means "not set"
        for (const QString &name : QString::fromUtf8(result.value().out).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            if (!badRemoteName(name.trimmed()))
                names << name.trimmed();
        }
    }
    return names;
}

GitResult<GitOutput> GitCli::setRememberedPushRemotes(const QStringList &remotes, std::stop_token stop)
{
    for (const QString &name : remotes) {
        if (badRemoteName(name))
            return badRemote(name);
    }
    if (remotes.isEmpty()) {
        // Unsetting something that is not there is fine.
        GitResult<Raw> result = run({QStringLiteral("config"), QStringLiteral("--local"), QStringLiteral("--unset-all"),
                                     QStringLiteral("panic.pushRemotes")},
                                    false, nullptr, m_workDir, stop);
        if (!result)
            return result.error();
        return GitOutput{};
    }
    return execForOutput({QStringLiteral("config"), QStringLiteral("--local"), QStringLiteral("panic.pushRemotes"),
                          remotes.join(QLatin1Char(' '))},
                         nullptr, stop);
}

// ---- managing remotes ----

GitResult<GitOutput> GitCli::removeRemote(const QString &name, std::stop_token stop)
{
    if (badRemoteName(name))
        return badRemote(name);
    GitResult<GitOutput> result = execForOutput({QStringLiteral("remote"), QStringLiteral("remove"), name}, nullptr, stop);
    if (!result)
        return result;
    // Forget it in the remembered push set too.
    if (GitResult<QStringList> saved = rememberedPushRemotes(); saved && saved.value().contains(name)) {
        QStringList rest = saved.value();
        rest.removeAll(name);
        (void)setRememberedPushRemotes(rest); // housekeeping: the rename itself already worked
    }
    return result;
}

GitResult<GitOutput> GitCli::renameRemote(const QString &oldName, const QString &newName, std::stop_token stop)
{
    if (badRemoteName(oldName))
        return badRemote(oldName);
    if (badRemoteName(newName))
        return badRemote(newName);
    GitResult<GitOutput> result =
        execForOutput({QStringLiteral("remote"), QStringLiteral("rename"), oldName, newName}, nullptr, stop);
    if (!result)
        return result;
    if (GitResult<QStringList> saved = rememberedPushRemotes(); saved && saved.value().contains(oldName)) {
        QStringList names = saved.value();
        names.replaceInStrings(QRegularExpression(QStringLiteral("^%1$").arg(QRegularExpression::escape(oldName))), newName);
        (void)setRememberedPushRemotes(names);
    }
    return result;
}

GitResult<GitOutput> GitCli::setRemoteUrl(const QString &name, const QString &url, std::stop_token stop)
{
    if (badRemoteName(name))
        return badRemote(name);
    if (url.trimmed().isEmpty() || url.startsWith(QLatin1Char('-')))
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("Invalid remote address"));
    return execForOutput({QStringLiteral("remote"), QStringLiteral("set-url"), QStringLiteral("--"), name, url.trimmed()},
                         nullptr, stop);
}

// ---- tags ----

namespace {
GitError badTag(const QString &name, const QString &why)
{
    return makeError(GitErrorKind::CommandFailed, QStringLiteral("Invalid tag name '%1': %2").arg(name, why));
}
// Same rules as a branch name, minus the ones about HEAD: git check-ref-format for refs/tags/<name>.
QString tagNameProblem(const QString &name)
{
    if (name == QLatin1String("HEAD") || name == QLatin1String("@"))
        return QStringLiteral("that name is reserved");
    return gitBranchNameProblem(name);
}
} // namespace

namespace {

// A commit id as git prints it. Anything else (a branch name, "-p", "HEAD~3")
// is not accepted where a commit is wanted, so no option sneaks in.
bool isCommitId(const QString &text)
{
    if (text.size() < 7 || text.size() > 64)
        return false;
    for (const QChar c : text) {
        const ushort u = c.unicode();
        if (!((u >= '0' && u <= '9') || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F')))
            return false;
    }
    return true;
}

GitError notACommit(const QString &text)
{
    return makeError(GitErrorKind::CommandFailed, QStringLiteral("Not a commit id: %1").arg(text.left(80)));
}

} // namespace

GitResult<QList<GitCommit>> GitCli::log(size_t skip, size_t count, std::stop_token stop)
{
    const auto arguments = [&](bool withHead) {
        QStringList args = {QStringLiteral("log"), QStringLiteral("-z"), QStringLiteral("--topo-order"),
                            QStringLiteral("--decorate=full"),
                            QStringLiteral("--format=%1").arg(QString::fromLatin1(kGitLogFormat)),
                            QStringLiteral("--skip=%1").arg(skip), QStringLiteral("--max-count=%1").arg(count),
                            QStringLiteral("--branches"), QStringLiteral("--remotes"), QStringLiteral("--tags")};
        if (withHead)
            args << QStringLiteral("HEAD"); // a detached HEAD may be on no branch
        return args;
    };
    if (count == 0)
        return QList<GitCommit>{};

    GitResult<Raw> result = exec(arguments(true), true, nullptr, stop);
    if (!result) {
        // A repository with no commits has no HEAD to name. Without it git says there is nothing.
        const GitError &error = result.error();
        if (error.kind == GitErrorKind::Cancelled)
            return error;
        if (error.stderrText.contains(QLatin1String("ambiguous argument 'HEAD'"))
            || error.stderrText.contains(QLatin1String("bad revision 'HEAD'"))
            || error.stderrText.contains(QLatin1String("unknown revision")))
            result = exec(arguments(false), true, nullptr, stop);
        if (!result)
            return result.error();
    }
    return parseLog(result.value().out);
}

GitResult<QString> GitCli::commitMessage(const QString &revision, std::stop_token stop)
{
    if (!isCommitId(revision))
        return notACommit(revision);
    GitResult<Raw> result = exec({QStringLiteral("show"), QStringLiteral("-s"), QStringLiteral("--format=%B"),
                                  revision},
                                 true, nullptr, stop);
    if (!result)
        return result.error();
    QString text = QString::fromUtf8(result.value().out);
    while (text.endsWith(QLatin1Char('\n')) || text.endsWith(QLatin1Char('\r')))
        text.chop(1);
    return text;
}

GitResult<QByteArray> GitCli::commitDiff(const QString &revision, const QStringList &paths, std::stop_token stop)
{
    if (!isCommitId(revision))
        return notACommit(revision);
    // --first-parent makes a merge show against its first parent, one plain
    // diff, not git's combined format. --format= leaves out the header.
    QStringList args = {QStringLiteral("show"),
                        QStringLiteral("--format="),
                        QStringLiteral("--no-color"),
                        QStringLiteral("--no-ext-diff"),
                        QStringLiteral("--first-parent"),
                        QStringLiteral("--src-prefix=a/"),
                        QStringLiteral("--dst-prefix=b/"),
                        QStringLiteral("-M"),
                        revision};
    if (!paths.isEmpty())
        args = withPaths(args, paths);
    GitResult<Raw> result = exec(args, true, nullptr, stop);
    if (!result)
        return result.error();
    return result.value().out;
}

GitResult<QList<GitTag>> GitCli::tags(std::stop_token stop)
{
    // For an annotated tag, %(*objectname) is the commit and %(contents:subject) the message.
    GitResult<Raw> result = exec({QStringLiteral("for-each-ref"), QStringLiteral("--sort=-creatordate"),
                                  QStringLiteral("--format=%(refname)%1f%(objecttype)%1f%(objectname:short)%1f"
                                                 "%(*objectname:short)%1f%(contents:subject)"),
                                  QStringLiteral("refs/tags")},
                                 true, nullptr, stop);
    if (!result)
        return result.error();
    const QString prefix = QStringLiteral("refs/tags/");
    QList<GitTag> list;
    for (const QByteArray &line : result.value().out.split('\n')) {
        const QList<QByteArray> fields = line.split('\x1f');
        if (fields.size() < 5)
            continue;
        const QString ref = QString::fromUtf8(fields[0]);
        if (!ref.startsWith(prefix))
            continue;
        GitTag tag;
        tag.name = ref.mid(prefix.size());
        tag.annotated = fields[1] == "tag";
        tag.oid = QString::fromLatin1(tag.annotated && !fields[3].isEmpty() ? fields[3] : fields[2]);
        tag.subject = QString::fromUtf8(fields[4]);
        list.append(std::move(tag));
    }
    return list;
}

GitResult<GitOutput> GitCli::createTag(const QString &name, const QString &message, const QString &atRevision,
                                       std::stop_token stop)
{
    if (const QString why = tagNameProblem(name); !why.isEmpty())
        return badTag(name, why);
    if (atRevision.startsWith(QLatin1Char('-')))
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("Invalid revision"));
    QStringList args = {QStringLiteral("tag")};
    if (!message.trimmed().isEmpty())
        args << QStringLiteral("-a") << QStringLiteral("-m") << message.trimmed();
    args << QStringLiteral("--") << name;
    if (!atRevision.isEmpty())
        args << atRevision;
    return execForOutput(args, nullptr, stop);
}

GitResult<GitOutput> GitCli::deleteTag(const QString &name, std::stop_token stop)
{
    if (const QString why = tagNameProblem(name); !why.isEmpty())
        return badTag(name, why);
    return execForOutput({QStringLiteral("tag"), QStringLiteral("-d"), QStringLiteral("--"), name}, nullptr, stop);
}

GitResult<GitOutput> GitCli::pushTags(const QString &remote, const QString &tag, std::stop_token stop)
{
    if (badRemoteName(remote))
        return badRemote(remote);
    QStringList args = {QStringLiteral("push"), remote};
    if (tag.isEmpty()) {
        args << QStringLiteral("--tags");
    } else {
        if (const QString why = tagNameProblem(tag); !why.isEmpty())
            return badTag(tag, why);
        args << QStringLiteral("refs/tags/%1:refs/tags/%1").arg(tag);
    }
    return execForOutput(args, nullptr, stop);
}

GitResult<GitOutput> GitCli::fetchTags(const QString &remote, std::stop_token stop)
{
    QStringList args = {QStringLiteral("fetch"), QStringLiteral("--tags")};
    if (remote.isEmpty()) {
        args << QStringLiteral("--all");
    } else {
        if (badRemoteName(remote))
            return badRemote(remote);
        args << remote;
    }
    return execForOutput(args, nullptr, stop);
}

// ---- rebase ---------------------------------------------------------------

namespace {

// No editor can open: there is no terminal. "true" accepts whatever git offers.
const QStringList kNoEditors = {QStringLiteral("GIT_EDITOR=true"), QStringLiteral("GIT_SEQUENCE_EDITOR=true")};

const char *todoWord(GitRebaseAction action)
{
    switch (action) {
    case GitRebaseAction::Pick: return "pick";
    case GitRebaseAction::Drop: return "drop";
    case GitRebaseAction::Squash: return "squash";
    case GitRebaseAction::Fixup: return "fixup";
    }
    return "pick";
}

QString shellQuote(const QString &text)
{
    QString quoted = text;
    quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + quoted + QLatin1Char('\'');
}

} // namespace

GitResult<QList<GitCommit>> GitCli::rebaseCommits(const QString &onto, std::stop_token stop)
{
    if (const GitError bad = badBranchName(onto); isBad(bad))
        return bad;
    GitResult<Raw> result = exec({QStringLiteral("log"), QStringLiteral("-z"), QStringLiteral("--reverse"),
                                  QStringLiteral("--no-merges"),
                                  QStringLiteral("--format=") + QString::fromLatin1(kGitLogFormat),
                                  QStringLiteral("%1..HEAD").arg(onto), QStringLiteral("--")},
                                 true, nullptr, stop);
    if (!result)
        return result.error();
    return parseLog(result.value().out);
}

GitResult<GitOutput> GitCli::runRebase(const QStringList &args, const QStringList &extraEnv)
{
    const std::stop_token stop;
    const GitResult<QString> root = ensureRoot(stop);
    if (!root)
        return root.error();
    // Like a merge, a rebase is not stopped half way: it ends done, or waiting.
    GitResult<Raw> result = run(args, false, nullptr, root.value(), stop, extraEnv);
    if (!result)
        return result.error();
    const Raw &raw = result.value();
    const QString out = QString::fromUtf8(raw.out);
    const QString err = QString::fromUtf8(raw.err);
    if (raw.exitCode == 0)
        return GitOutput{out, err};

    const GitResult<QString> gitDir = ensureGitDir(stop);
    const bool waiting = gitDir && readRebaseState(gitDir.value()).active;
    const QString all = out + err;
    if (waiting && (all.contains(QLatin1String("CONFLICT")) || all.contains(QLatin1String("could not apply")))) {
        GitError error = makeError(GitErrorKind::RebaseConflict, QStringLiteral("The rebase stopped on conflicts"));
        error.stderrText = all;
        error.exitCode = raw.exitCode;
        return error;
    }
    return failureFrom(raw.err.isEmpty() ? raw.out : raw.err, raw.exitCode, raw.signal);
}

GitResult<GitOutput> GitCli::rebase(const QString &onto, std::stop_token stop)
{
    Q_UNUSED(stop);
    if (const GitError bad = badBranchName(onto); isBad(bad))
        return bad;
    return runRebase({QStringLiteral("rebase"), onto}, kNoEditors);
}

GitResult<GitOutput> GitCli::rebaseInteractive(const QString &onto, const QList<GitRebaseStep> &steps,
                                               std::stop_token stop)
{
    Q_UNUSED(stop);
    if (const GitError bad = badBranchName(onto); isBad(bad))
        return bad;
    QByteArray todo;
    bool havePick = false;
    for (const GitRebaseStep &step : steps) {
        if (!isCommitId(step.hash))
            return makeError(GitErrorKind::CommandFailed, QStringLiteral("Not a commit: %1").arg(step.hash));
        if (step.action == GitRebaseAction::Pick)
            havePick = true;
        else if (step.action != GitRebaseAction::Drop && !havePick)
            return makeError(GitErrorKind::CommandFailed,
                             QStringLiteral("The first commit cannot be squashed into anything: make it a pick"));
        QString subject = step.subject;
        subject.replace(QLatin1Char('\n'), QLatin1Char(' ')).replace(QLatin1Char('\r'), QLatin1Char(' '));
        todo += todoWord(step.action);
        todo += ' ' + step.hash.toLatin1() + ' ' + subject.toUtf8() + '\n';
    }
    if (!havePick)
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("Nothing is left to rebase: every commit is dropped"));

    // git runs the sequence editor as `<editor> <todo file>`. Ours copies the
    // plan over the todo file.
    QTemporaryDir dir;
    if (!dir.isValid())
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("Could not make a temporary folder"));
    const QString planPath = dir.filePath(QStringLiteral("plan"));
    QFile plan(planPath);
    if (!plan.open(QIODevice::WriteOnly) || plan.write(todo) != todo.size())
        return makeError(GitErrorKind::CommandFailed, QStringLiteral("Could not write the rebase plan"));
    plan.close();

    return runRebase({QStringLiteral("rebase"), QStringLiteral("-i"), onto},
                     {QStringLiteral("GIT_EDITOR=true"), QStringLiteral("GIT_SEQUENCE_EDITOR=cp %1").arg(shellQuote(planPath))});
}

GitResult<GitOutput> GitCli::rebaseContinue(std::stop_token stop)
{
    Q_UNUSED(stop);
    return runRebase({QStringLiteral("rebase"), QStringLiteral("--continue")}, kNoEditors);
}

GitResult<GitOutput> GitCli::rebaseSkip(std::stop_token stop)
{
    Q_UNUSED(stop);
    return runRebase({QStringLiteral("rebase"), QStringLiteral("--skip")}, kNoEditors);
}

GitResult<GitOutput> GitCli::rebaseAbort(std::stop_token stop)
{
    return execForOutput({QStringLiteral("rebase"), QStringLiteral("--abort")}, nullptr, stop);
}
