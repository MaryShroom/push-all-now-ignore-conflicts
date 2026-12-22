#include "RepoWatcher.h"

#include <QFile>
#include <QSocketNotifier>

#include <cerrno>

#include <sys/inotify.h>
#include <unistd.h>

namespace {
constexpr int kDebounceMs = 200;
constexpr int kMaxDelayMs = 1000;

constexpr uint32_t kMask = IN_CLOSE_WRITE | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO
    | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR | IN_EXCL_UNLINK;
} // namespace

RepoWatcher::RepoWatcher(QObject *parent) : QObject(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(kDebounceMs);
    connect(&m_debounce, &QTimer::timeout, this, &RepoWatcher::fire);

    m_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (m_fd >= 0) {
        m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
        connect(m_notifier, &QSocketNotifier::activated, this, &RepoWatcher::onReadable);
    }
}

RepoWatcher::~RepoWatcher()
{
    if (m_fd >= 0)
        ::close(m_fd);
}

void RepoWatcher::setDirectories(const QStringList &dirs)
{
    if (m_fd < 0)
        return;

    const QSet<QString> wanted(dirs.begin(), dirs.end());

    for (auto it = m_watches.begin(); it != m_watches.end();) {
        if (wanted.contains(it.key())) {
            ++it;
            continue;
        }
        inotify_rm_watch(m_fd, it.value());
        m_paths.remove(it.value());
        it = m_watches.erase(it);
    }

    m_limitReached = false;
    for (const QString &dir : wanted) {
        if (m_watches.contains(dir))
            continue;
        const int wd = inotify_add_watch(m_fd, QFile::encodeName(dir).constData(), kMask);
        if (wd < 0) {
            if (errno == ENOSPC) {
                m_limitReached = true;
                break;
            }
            continue; // gone already, or not readable
        }
        // A moved directory keeps its watch, so the same wd can come back under a new name.
        const auto old = m_paths.constFind(wd);
        if (old != m_paths.constEnd())
            m_watches.remove(*old);
        m_paths.insert(wd, dir);
        m_watches.insert(dir, wd);
    }
}

bool RepoWatcher::isGitInternal(const QString &dir)
{
    return dir.endsWith(QLatin1String("/.git")) || dir.contains(QLatin1String("/.git/"));
}

bool RepoWatcher::isNoise(const QString &dir, const QByteArray &name)
{
    if (!isGitInternal(dir))
        return false;
    return name.endsWith(".lock") || name == "COMMIT_EDITMSG" || name == "FETCH_HEAD";
}

void RepoWatcher::onReadable()
{
    alignas(inotify_event) char buffer[64 * 1024];
    bool any = false;
    while (true) {
        const ssize_t n = ::read(m_fd, buffer, sizeof buffer);
        if (n <= 0) {
            if (n < 0 && errno == EINTR)
                continue;
            break; // EAGAIN: drained
        }
        for (char *p = buffer; p < buffer + n;) {
            const auto *event = reinterpret_cast<const inotify_event *>(p);
            p += sizeof(inotify_event) + event->len;

            if (event->mask & IN_Q_OVERFLOW) {
                m_structure = true;
                any = true;
                continue;
            }
            if (event->mask & IN_IGNORED) {
                // The kernel dropped the watch (directory deleted).
                const auto it = m_paths.constFind(event->wd);
                if (it != m_paths.constEnd()) {
                    m_watches.remove(*it);
                    m_paths.erase(it);
                }
                continue;
            }
            const QString dir = m_paths.value(event->wd);
            if (dir.isEmpty())
                continue;
            if (event->len && isNoise(dir, QByteArray(event->name)))
                continue;

            if (event->mask & (IN_DELETE_SELF | IN_MOVE_SELF))
                m_structure = true;
            if ((event->mask & IN_ISDIR)
                && (event->mask & (IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO)))
                m_structure = true;
            any = true;
        }
    }
    if (any)
        schedule();
}

void RepoWatcher::schedule()
{
    if (!m_debounce.isActive()) {
        m_firstEvent.start();
        m_debounce.start();
    } else if (m_firstEvent.elapsed() < kMaxDelayMs - kDebounceMs) {
        m_debounce.start(); // restart the quiet period
    }
}

void RepoWatcher::fire()
{
    const bool structure = m_structure;
    m_structure = false;
    emit changed(structure);
}
