#include "Shells.h"

#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStringList>
#include <QtGlobal>

namespace term {

namespace {
const QStringList kNotShells = {"nologin", "false", "true", "tmux", "screen", "git-shell", "systemd-home-fallback-shell", "sulogin"};

QString baseName(const QString &path)
{
    return path.mid(path.lastIndexOf('/') + 1);
}
} // namespace

QList<ShellInfo> parseShells(const QString &etcShells, const std::function<bool(const QString &)> &usable,
                             const std::function<QString(const QString &)> &canonical)
{
    QList<ShellInfo> out;
    QSet<QString> seen;
    const QStringList lines = etcShells.split('\n');
    for (QString line : lines) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#') || !line.startsWith('/'))
            continue;
        if (kNotShells.contains(baseName(line)))
            continue;
        if (!usable(line))
            continue;
        const QString real = canonical(line);
        if (seen.contains(real))
            continue;
        seen.insert(real);
        out.append(ShellInfo{line, baseName(line)});
    }
    // Two different programs with one name are told apart by their path.
    for (ShellInfo &shell : out) {
        int same = 0;
        for (const ShellInfo &other : out)
            same += baseName(other.path) == baseName(shell.path) ? 1 : 0;
        if (same > 1)
            shell.name = QString("%1 (%2)").arg(baseName(shell.path), shell.path);
    }
    return out;
}

QList<ShellInfo> installedShells()
{
    auto usable = [](const QString &path) {
        const QFileInfo info(path);
        return info.isFile() && info.isExecutable();
    };
    auto canonical = [](const QString &path) {
        const QString real = QFileInfo(path).canonicalFilePath();
        return real.isEmpty() ? path : real;
    };
    QString text;
    QFile file(QStringLiteral("/etc/shells"));
    if (file.open(QIODevice::ReadOnly))
        text = QString::fromLocal8Bit(file.readAll());
    // The login shell may be one that /etc/shells does not list (installed in the home folder).
    const QString env = qEnvironmentVariable("SHELL");
    if (env.startsWith('/') && usable(env))
        text += QStringLiteral("\n") + env + QStringLiteral("\n");
    QList<ShellInfo> shells = parseShells(text, usable, canonical);
    if (shells.isEmpty() && usable(QStringLiteral("/bin/sh")))
        shells.append(ShellInfo{QStringLiteral("/bin/sh"), QStringLiteral("sh")});
    return shells;
}

QString chooseShell(const QList<ShellInfo> &shells, const QString &saved, const QString &envShell,
                    const std::function<QString(const QString &)> &canonical)
{
    auto find = [&](const QString &path) -> QString {
        if (path.isEmpty())
            return {};
        const QString real = canonical(path);
        for (const ShellInfo &s : shells) {
            if (canonical(s.path) == real)
                return s.path;
        }
        return {};
    };
    if (const QString s = find(saved); !s.isEmpty())
        return s;
    if (const QString s = find(envShell); !s.isEmpty())
        return s;
    if (!shells.isEmpty())
        return shells.first().path;
    return QStringLiteral("/bin/sh");
}

} // namespace term
