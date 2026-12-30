#pragma once

#include <QList>
#include <QString>
#include <functional>

namespace term {

struct ShellInfo {
    QString path; // as listed
    QString name; // what to show: "fish", or "bash (/usr/local/bin/bash)" when two differ
    bool operator==(const ShellInfo &) const = default;
};

// The shells in the text of /etc/shells that `usable` accepts (an existing
// executable), each once (/bin/bash and /usr/bin/bash are one when
// `canonical` maps them to the same file). Programs that are no shell to work
// in (nologin, false, tmux, screen) are left out.
QList<ShellInfo> parseShells(const QString &etcShells, const std::function<bool(const QString &)> &usable,
                             const std::function<QString(const QString &)> &canonical);

// The shells installed here: /etc/shells and $SHELL, checked on disk.
QList<ShellInfo> installedShells();

// Which of `shells` a new terminal starts: the saved choice when it is still
// installed, else $SHELL, else the first, else /bin/sh.
QString chooseShell(const QList<ShellInfo> &shells, const QString &saved, const QString &envShell,
                    const std::function<QString(const QString &)> &canonical);

} // namespace term
