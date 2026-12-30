#include "Pty.h"

#include <QProcessEnvironment>
#include <QSocketNotifier>
#include <QTimer>

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <thread>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#include <vector>

namespace term {

namespace {
void setWinsize(int fd, int cols, int rows)
{
    struct winsize ws {};
    ws.ws_col = ushort(cols);
    ws.ws_row = ushort(rows);
    ioctl(fd, TIOCSWINSZ, &ws);
}

int exitCodeOf(int status)
{
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return -1;
}

// The program's process group; until the child has made its own session (a
// moment after fork) there is none, and then the program itself is signalled.
void signalGroup(pid_t pid, int sig)
{
    if (kill(-pid, sig) != 0)
        kill(pid, sig);
}
} // namespace

Pty::Pty(QObject *parent) : QObject(parent) {}

Pty::~Pty()
{
    closeMaster();
    if (m_pid > 0 && !m_finished) {
        // Hang up the program's session, then collect it on a thread of its own so
        // a program that is slow to quit never holds up the window.
        const pid_t pid = pid_t(m_pid);
        signalGroup(pid, SIGHUP);
        signalGroup(pid, SIGCONT);
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) == 0)
            std::thread([pid] {
                int st = 0;
                waitpid(pid, &st, 0);
            }).detach();
    }
}

bool Pty::start(const Options &options, QString *error)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    if (m_pid > 0)
        return fail("already started");

    const int master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (master < 0)
        return fail(QString("cannot open a pseudo-terminal: %1").arg(QString::fromLocal8Bit(strerror(errno))));
    if (grantpt(master) != 0 || unlockpt(master) != 0) {
        ::close(master);
        return fail("cannot set up the pseudo-terminal");
    }
    char slaveName[128];
    if (ptsname_r(master, slaveName, sizeof slaveName) != 0) {
        ::close(master);
        return fail("cannot name the pseudo-terminal");
    }
    setWinsize(master, options.cols, options.rows);

    // Input is UTF-8, so the line editor erases whole characters.
    struct termios tio {};
    if (tcgetattr(master, &tio) == 0) {
        tio.c_iflag |= IUTF8;
        tcsetattr(master, TCSANOW, &tio);
    }

    // Everything the child needs is built before fork: after it only calls that are
    // safe in a multi-threaded program may run.
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const QString &name : options.removeEnvironment)
        env.remove(name);
    for (const QString &entry : options.environment) {
        const int eq = entry.indexOf('=');
        if (eq > 0)
            env.insert(entry.left(eq), entry.mid(eq + 1));
    }
    std::vector<QByteArray> envStrings;
    for (const QString &key : env.keys())
        envStrings.push_back((key + '=' + env.value(key)).toLocal8Bit());
    std::vector<char *> envp;
    for (QByteArray &s : envStrings)
        envp.push_back(s.data());
    envp.push_back(nullptr);

    const QByteArray program = options.program.toLocal8Bit();
    const QByteArray base = QByteArray(program).mid(program.lastIndexOf('/') + 1);
    std::vector<QByteArray> argStrings{base};
    for (const QString &a : options.arguments)
        argStrings.push_back(a.toLocal8Bit());
    std::vector<char *> argv;
    for (QByteArray &s : argStrings)
        argv.push_back(s.data());
    argv.push_back(nullptr);
    const QByteArray cwd = options.workingDirectory.toLocal8Bit();

    // The slave is opened in the parent only to be handed over: a failure shows up here.
    // Signals are held back in the child until it has reset their handlers, so one
    // sent in that moment (a hang-up) is not lost to a handler or "ignore" inherited
    // from PANIC; it is delivered, with its default action, once the child is ready.
    sigset_t blockAll;
    sigset_t previous;
    sigfillset(&blockAll);
    pthread_sigmask(SIG_SETMASK, &blockAll, &previous);
    const pid_t pid = fork();
    if (pid != 0)
        pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    if (pid < 0) {
        ::close(master);
        return fail(QString("cannot start a process: %1").arg(QString::fromLocal8Bit(strerror(errno))));
    }
    if (pid == 0) {
        // child
        setsid();
        const int slave = open(slaveName, O_RDWR);
        if (slave < 0)
            _exit(127);
        ioctl(slave, TIOCSCTTY, 0);
        dup2(slave, 0);
        dup2(slave, 1);
        dup2(slave, 2);
        if (slave > 2)
            ::close(slave);
        // every other descriptor (including the master) belongs to PANIC
        for (int fd = 3; fd < 1024; ++fd)
            ::close(fd);
        for (int sig : {SIGPIPE, SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGCHLD, SIGTSTP, SIGTTIN, SIGTTOU, SIGWINCH})
            signal(sig, SIG_DFL);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr); // a held-back SIGHUP now ends the child
        if (!cwd.isEmpty() && chdir(cwd.constData()) != 0) {
            // stay where we are: a missing folder is no reason not to start
        }
        execve(program.constData(), argv.data(), envp.data());
        const char msg[] = "panic: cannot run the shell\n";
        if (::write(2, msg, sizeof msg - 1) < 0) {
        }
        _exit(127);
    }

    m_master = master;
    m_pid = pid;
    m_finished = false;
    fcntl(m_master, F_SETFL, fcntl(m_master, F_GETFL) | O_NONBLOCK);
    m_readNotifier = new QSocketNotifier(m_master, QSocketNotifier::Read, this);
    connect(m_readNotifier, &QSocketNotifier::activated, this, &Pty::readable);
    m_writeNotifier = new QSocketNotifier(m_master, QSocketNotifier::Write, this);
    m_writeNotifier->setEnabled(false);
    connect(m_writeNotifier, &QSocketNotifier::activated, this, &Pty::writable);
    return true;
}

void Pty::closeMaster()
{
    if (m_readNotifier) {
        m_readNotifier->setEnabled(false);
        m_readNotifier->deleteLater();
        m_readNotifier = nullptr;
    }
    if (m_writeNotifier) {
        m_writeNotifier->setEnabled(false);
        m_writeNotifier->deleteLater();
        m_writeNotifier = nullptr;
    }
    if (m_master >= 0) {
        ::close(m_master);
        m_master = -1;
    }
}

void Pty::readable()
{
    if (m_master < 0)
        return;
    char buffer[65536];
    const ssize_t n = ::read(m_master, buffer, sizeof buffer);
    if (n > 0) {
        emit dataReceived(QByteArray(buffer, int(n)));
        return;
    }
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    // EOF (or EIO on Linux): the program closed its end.
    m_readNotifier->setEnabled(false);
    reap();
}

void Pty::reap()
{
    if (m_finished || m_pid <= 0)
        return;
    int status = 0;
    const pid_t r = waitpid(pid_t(m_pid), &status, WNOHANG);
    if (r == pid_t(m_pid)) {
        m_finished = true;
        closeMaster();
        emit finished(exitCodeOf(status));
        return;
    }
    // The terminal is closed but the program has not quite gone: look again shortly.
    if (++m_reapTries > 100) {
        m_finished = true;
        closeMaster();
        emit finished(-1);
        return;
    }
    if (!m_reapTimer) {
        m_reapTimer = new QTimer(this);
        m_reapTimer->setSingleShot(true);
        m_reapTimer->setInterval(50);
        connect(m_reapTimer, &QTimer::timeout, this, &Pty::reap);
    }
    m_reapTimer->start();
}

void Pty::write(const QByteArray &data)
{
    if (m_master < 0 || data.isEmpty())
        return;
    m_pending += data;
    writable();
}

void Pty::writable()
{
    while (m_master >= 0 && !m_pending.isEmpty()) {
        const ssize_t n = ::write(m_master, m_pending.constData(), size_t(m_pending.size()));
        if (n > 0) {
            m_pending.remove(0, int(n));
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && errno == EAGAIN) {
            if (m_writeNotifier)
                m_writeNotifier->setEnabled(true);
            return;
        }
        m_pending.clear(); // the program is gone
        break;
    }
    if (m_writeNotifier)
        m_writeNotifier->setEnabled(false);
}

void Pty::setSize(int cols, int rows)
{
    if (m_master >= 0)
        setWinsize(m_master, cols, rows);
}

void Pty::hangUp()
{
    if (m_pid > 0 && !m_finished) {
        signalGroup(pid_t(m_pid), SIGHUP);
        signalGroup(pid_t(m_pid), SIGCONT);
    }
}

} // namespace term
