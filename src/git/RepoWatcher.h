#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

class QSocketNotifier;

// Reports that something in a set of directories changed, using inotify.
//
// - Nothing runs while nothing changes: the inotify descriptor is read through
//   a QSocketNotifier, and the debounce timer only runs for a moment after an
//   event.
// - Directories are not watched recursively. The caller lists every directory
//   it wants, so it can leave out the ones git ignores.
// - changed() is debounced: it fires 200 ms after the last event, and at the
//   latest about a second after the first one, so a build that keeps writing
//   files still refreshes now and then.
// - Events for git's own lock files and bookkeeping files are dropped. Git
//   writes them while it works and the real change follows as a rename.
class RepoWatcher : public QObject
{
    Q_OBJECT

public:
    explicit RepoWatcher(QObject *parent = nullptr);
    ~RepoWatcher() override;

    // Makes `dirs` (absolute paths) the watched set. Missing directories are
    // skipped. If the system runs out of watches, limitReached() turns true
    // and the rest are not watched.
    void setDirectories(const QStringList &dirs);

    bool limitReached() const { return m_limitReached; }
    int watchedCount() const { return m_paths.size(); }

signals:
    // structure: a directory appeared, disappeared or moved, or events were
    // lost, so the set of directories to watch may be out of date.
    void changed(bool structure);

private:
    void onReadable();
    void schedule();
    void fire();
    static bool isGitInternal(const QString &dir);
    static bool isNoise(const QString &dir, const QByteArray &name);

    int m_fd = -1;
    QSocketNotifier *m_notifier = nullptr;
    QHash<int, QString> m_paths; // watch descriptor to directory
    QHash<QString, int> m_watches; // directory to watch descriptor
    bool m_limitReached = false;

    QTimer m_debounce;
    QElapsedTimer m_firstEvent;
    bool m_structure = false;
};
