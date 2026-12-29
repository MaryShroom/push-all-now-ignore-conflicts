#include "FileOps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace fileops {

QString validateName(const QString &name)
{
    if (name.trimmed().isEmpty())
        return QStringLiteral("The name is empty.");
    if (name == QLatin1String(".") || name == QLatin1String(".."))
        return QStringLiteral("\"%1\" is not a valid name.").arg(name);
    if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')))
        return QStringLiteral("A name cannot contain / or \\.");
    if (name.contains(QChar(0)))
        return QStringLiteral("A name cannot contain a null character.");
    if (name.toUtf8().size() > 255)
        return QStringLiteral("The name is too long.");
    return {};
}

static Result fail(const QString &message)
{
    return Result{QString(), message};
}

static QString checkTarget(const QString &dir, const QString &name)
{
    if (const QString why = validateName(name); !why.isEmpty())
        return why;
    if (!QFileInfo(dir).isDir())
        return QStringLiteral("The folder %1 does not exist.").arg(dir);
    const QFileInfo target(QDir(dir).filePath(name));
    if (target.exists() || target.isSymLink())
        return QStringLiteral("\"%1\" already exists.").arg(name);
    return {};
}

Result createFile(const QString &dir, const QString &name)
{
    if (const QString why = checkTarget(dir, name); !why.isEmpty())
        return fail(why);
    const QString path = QDir(dir).filePath(name);
    QFile file(path);
    // NewOnly refuses to touch a file that appeared since the check above.
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return fail(QStringLiteral("Cannot create %1: %2").arg(name, file.errorString()));
    file.close();
    return Result{path, QString()};
}

Result createFolder(const QString &dir, const QString &name)
{
    if (const QString why = checkTarget(dir, name); !why.isEmpty())
        return fail(why);
    const QString path = QDir(dir).filePath(name);
    if (!QDir().mkdir(path))
        return fail(QStringLiteral("Cannot create the folder %1.").arg(name));
    return Result{path, QString()};
}

Result rename(const QString &path, const QString &newName)
{
    const QFileInfo info(path);
    if (!info.exists() && !info.isSymLink())
        return fail(QStringLiteral("%1 no longer exists.").arg(info.fileName()));
    if (const QString why = validateName(newName); !why.isEmpty())
        return fail(why);
    if (newName == info.fileName())
        return Result{path, QString()};
    const QString target = info.dir().filePath(newName);
    const QFileInfo targetInfo(target);
    if (targetInfo.exists() || targetInfo.isSymLink())
        return fail(QStringLiteral("\"%1\" already exists.").arg(newName));
    // QFile::rename moves folders too (it falls back to QDir::rename logic via rename(2)).
    if (!QFile::rename(path, target))
        return fail(QStringLiteral("Cannot rename %1 to %2.").arg(info.fileName(), newName));
    return Result{target, QString()};
}

Result moveToTrash(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists() && !info.isSymLink())
        return fail(QStringLiteral("%1 no longer exists.").arg(info.fileName()));
    QString trashed;
    if (!QFile::moveToTrash(path, &trashed))
        return fail(QStringLiteral("Cannot move %1 to the trash.").arg(info.fileName()));
    return Result{trashed, QString()};
}

bool isInside(const QString &path, const QString &base)
{
    if (path == base)
        return true;
    QString prefix = base;
    if (!prefix.endsWith(QLatin1Char('/')))
        prefix += QLatin1Char('/');
    return path.startsWith(prefix);
}

QString retarget(const QString &path, const QString &from, const QString &to)
{
    if (!isInside(path, from))
        return path;
    return to + path.mid(from.size());
}

QString findRepoRoot(const QString &path)
{
    const QFileInfo start(path);
    QDir dir = start.isDir() ? QDir(start.absoluteFilePath()) : start.dir();
    const QString canonical = dir.canonicalPath();
    if (canonical.isEmpty())
        return {};
    dir = QDir(canonical);
    while (true) {
        if (QFileInfo::exists(dir.filePath(QStringLiteral(".git"))))
            return dir.absolutePath();
        if (!dir.cdUp())
            return {};
    }
}

} // namespace fileops
