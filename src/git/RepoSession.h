#pragma once

#include "GitJobRunner.h"
#include "RepoWatcher.h"

#include <QObject>

// One open repository: finds it, reads its status off the UI thread, and
// refreshes that status when files change.
//
// - All git calls go through a GitJobRunner, so nothing blocks the UI.
// - At most one refresh runs at a time. Changes that arrive meanwhile are
//   folded into a single follow-up refresh.
// - Nothing runs while the repository is idle (see RepoWatcher).
// - Signals arrive on the thread the session was created on.
class RepoSession : public QObject
{
    Q_OBJECT

public:
    explicit RepoSession(std::unique_ptr<GitBackend> backend, QObject *parent = nullptr);

    // Looks for the repository, then reads its status and starts watching.
    void start();

    // Re-reads the status. Safe to call at any time and as often as you like.
    void refresh();

    const QString &root() const { return m_root; }

    // The runner that serves this session. Other git work for the same
    // repository (diffs, staging) should go through it, so git is never run
    // from two threads at once.
    GitJobRunner *runner() { return &m_runner; }

signals:
    void opened(const QString &root);
    void notARepository();
    void statusReady(const GitStatus &status);
    void failed(const GitError &error); // not cancellations
    void watchLimitReached();

private:
    void requestStatus();
    void syncWatches(const QStringList &relativeDirs);
    QStringList gitDirectories() const;

    QString m_root;
    RepoWatcher m_watcher;
    bool m_busy = false;
    bool m_pending = false;
    bool m_needDirs = false;
    bool m_limitReported = false;
    GitJobRunner m_runner; // last, so the worker stops before the rest goes away
};
