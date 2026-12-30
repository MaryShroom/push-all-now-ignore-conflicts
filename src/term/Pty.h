#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>

class QSocketNotifier;
class QTimer;

namespace term {

// A program running on a pseudo-terminal: what a terminal emulator talks to.
// Reading and writing are driven by the event loop (no polling, no threads), so
// a quiet terminal costs no CPU at all.
class Pty : public QObject
{
    Q_OBJECT

public:
    struct Options {
        QString program;               // full path
        QStringList arguments;         // after the program name
        QString workingDirectory;
        QStringList environment;       // "NAME=value", added to (and replacing) the environment of PANIC
        QStringList removeEnvironment; // names left out
        int cols = 80;
        int rows = 24;
    };

    explicit Pty(QObject *parent = nullptr);
    ~Pty() override;

    // False with `error` set when the program could not be started.
    bool start(const Options &options, QString *error = nullptr);
    bool isRunning() const { return m_pid > 0 && !m_finished; }
    qint64 processId() const { return m_pid; }

    // To the program's keyboard. Never blocks: what the pty does not take now
    // is kept and written when it can.
    void write(const QByteArray &data);
    void setSize(int cols, int rows);
    // Asks the program to quit (hangs up the terminal).
    void hangUp();

signals:
    void dataReceived(const QByteArray &data);
    // exitCode is the program's, or 128 + signal number when a signal ended it.
    void finished(int exitCode);

private:
    void readable();
    void writable();
    void reap();
    void closeMaster();

    int m_master = -1;
    qint64 m_pid = 0;
    bool m_finished = false;
    QSocketNotifier *m_readNotifier = nullptr;
    QSocketNotifier *m_writeNotifier = nullptr;
    QTimer *m_reapTimer = nullptr;
    QByteArray m_pending;
    int m_reapTries = 0;
};

} // namespace term
