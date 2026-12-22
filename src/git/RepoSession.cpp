#include "RepoSession.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

RepoSession::RepoSession(std::unique_ptr<GitBackend> backend, QObject *parent)
    : QObject(parent), m_runner(std::move(backend))
{
    connect(&m_watcher, &RepoWatcher::changed, this, [this](bool structure) {
        if (structure)
            m_needDirs = true;
        refresh();
    });
}

void RepoSession::start()
{
    m_runner.submit(
        [](GitBackend &git, std::stop_token stop) { return git.repoRoot(stop); }, this,
        [this](GitResult<QString> result) {
            if (!result) {
                const GitError &error = result.error();
                if (error.kind == GitErrorKind::NotARepository)
                    emit notARepository();
                else if (error.kind != GitErrorKind::Cancelled)
                    emit failed(error);
                return;
            }
            m_root = std::move(result).value();
            emit opened(m_root);
            m_needDirs = true;
            refresh();
        });
}

void RepoSession::refresh()
{
    if (m_root.isEmpty())
        return;
    if (m_busy) {
        m_pending = true;
        return;
    }
    m_busy = true;

    if (!m_needDirs) {
        requestStatus();
        return;
    }
    m_needDirs = false;
    // Watch before reading the status, so a change in between is not missed.
    m_runner.submit(
        [](GitBackend &git, std::stop_token stop) { return git.workTreeDirectories(stop); }, this,
        [this](GitResult<QStringList> result) {
            if (result)
                syncWatches(result.value());
            else if (result.error().kind != GitErrorKind::Cancelled)
                emit failed(result.error());
            requestStatus();
        });
}

void RepoSession::requestStatus()
{
    m_runner.submit([](GitBackend &git, std::stop_token stop) { return git.status(stop); }, this,
                    [this](GitResult<GitStatus> result) {
                        m_busy = false;
                        if (result)
                            emit statusReady(result.value());
                        else if (result.error().kind != GitErrorKind::Cancelled)
                            emit failed(result.error());
                        if (m_pending) {
                            m_pending = false;
                            refresh();
                        }
                    });
}

void RepoSession::syncWatches(const QStringList &relativeDirs)
{
    QStringList dirs = gitDirectories();
    for (const QString &relative : relativeDirs)
        dirs << (relative.isEmpty() ? m_root : m_root + QLatin1Char('/') + relative);

    m_watcher.setDirectories(dirs);

    if (m_watcher.limitReached() && !m_limitReported) {
        m_limitReported = true;
        emit watchLimitReached();
    } else if (!m_watcher.limitReached()) {
        m_limitReported = false;
    }
}

// The places inside .git where HEAD, the index and the branches change.
QStringList RepoSession::gitDirectories() const
{
    const QString dotGit = m_root + QStringLiteral("/.git");
    QString gitDir;
    const QFileInfo info(dotGit);
    if (info.isDir()) {
        gitDir = dotGit;
    } else if (info.isFile()) {
        // A worktree or submodule: ".git" is a file that says "gitdir: <path>".
        QFile file(dotGit);
        if (file.open(QIODevice::ReadOnly)) {
            const QString line = QString::fromUtf8(file.readLine()).trimmed();
            if (line.startsWith(QLatin1String("gitdir:"))) {
                const QString target = line.mid(7).trimmed();
                gitDir = QDir::cleanPath(QDir::isAbsolutePath(target) ? target
                                                                      : m_root + QLatin1Char('/') + target);
            }
        }
    }
    if (gitDir.isEmpty())
        return {};

    QStringList dirs = {gitDir, gitDir + QStringLiteral("/refs/heads")};
    const QDir remotes(gitDir + QStringLiteral("/refs/remotes"));
    for (const QString &name : remotes.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        dirs << remotes.filePath(name);
    return dirs;
}
