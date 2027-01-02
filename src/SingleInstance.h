#pragma once

#include <QLocalServer>
#include <QObject>
#include <QStringList>

// One PANIC that files are opened in. The first instance listens on a socket in
// the user's runtime folder (only the user can reach it); `panic file.txt` run
// again hands the file to it and exits instead of starting a second window.
// Nothing runs while idle: the server is a socket the event loop waits on.
//
// What travels is only a list of absolute file paths; the receiver opens them as
// tabs and does nothing else with them.
class SingleInstance : public QObject
{
    Q_OBJECT
public:
    // The socket of this user, e.g. $XDG_RUNTIME_DIR/panic-<uid>.sock.
    static QString defaultName();

    // Gives `files` (absolute paths) to the instance listening on `name`. True when
    // it took them, false when nobody is listening (or it did not answer in time).
    // Blocks for a moment at most; needs no event loop.
    static bool forward(const QString &name, const QStringList &files);

    explicit SingleInstance(QObject *parent = nullptr);

    // Starts listening on `name`, replacing a socket left by a crashed instance.
    // False when another instance is alive on it, or the socket cannot be made.
    bool listen(const QString &name);

signals:
    // Files another `panic` run wants opened here.
    void filesRequested(const QStringList &files);

private:
    void onNewConnection();

    QLocalServer m_server;
};
