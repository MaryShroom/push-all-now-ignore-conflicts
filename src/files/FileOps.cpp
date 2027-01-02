#include "FileOps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <unistd.h>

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

QString copyName(const QString &dir, const QString &name)
{
    const QDir folder(dir);
    // "archive.tar.gz" keeps ".tar.gz"; a dotfile (".bashrc") has no extension, but ".a.txt" has.
    const QFileInfo info(name.startsWith(QLatin1Char('.')) ? name.mid(1) : name);
    const QString suffix = info.completeSuffix().isEmpty() ? QString() : QLatin1Char('.') + info.completeSuffix();
    const QString base = suffix.isEmpty() ? name : name.left(name.size() - suffix.size());
    for (int n = 1;; ++n) {
        const QString candidate = base + (n == 1 ? QStringLiteral(" copy") : QStringLiteral(" copy %1").arg(n)) + suffix;
        const QFileInfo taken(folder.filePath(candidate));
        if (!taken.exists() && !taken.isSymLink())
            return candidate;
    }
}

QString transferProblem(const QString &path, const QString &dir)
{
    const QFileInfo info(path);
    if (!info.exists() && !info.isSymLink())
        return QStringLiteral("%1 no longer exists.").arg(info.fileName());
    if (!QFileInfo(dir).isDir())
        return QStringLiteral("The folder %1 does not exist.").arg(dir);
    // A symbolic link is moved as itself, so only a real folder can contain `dir`.
    if (info.isDir() && !info.isSymLink()) {
        const QString from = QDir(info.absoluteFilePath()).canonicalPath();
        const QString to = QDir(dir).canonicalPath();
        if (!from.isEmpty() && isInside(to, from))
            return QStringLiteral("A folder cannot be put inside itself.");
    }
    return {};
}

namespace {

QString readLink(const QString &path)
{
    char buffer[4096];
    const ssize_t size = ::readlink(QFile::encodeName(path).constData(), buffer, sizeof buffer);
    return size < 0 ? QString() : QFile::decodeName(QByteArray(buffer, int(size)));
}

// Copies a file, a link or a folder tree; `error` says what went wrong first.
bool copyTree(const QString &from, const QString &to, QString &error)
{
    const QFileInfo info(from);
    if (info.isSymLink()) {
        const QString target = readLink(from);
        if (target.isEmpty() || ::symlink(QFile::encodeName(target).constData(), QFile::encodeName(to).constData()) != 0) {
            error = QStringLiteral("Cannot copy the link %1.").arg(info.fileName());
            return false;
        }
        return true;
    }
    if (info.isDir()) {
        if (!QDir().mkdir(to)) {
            error = QStringLiteral("Cannot create the folder %1.").arg(QFileInfo(to).fileName());
            return false;
        }
        const QDir dir(from);
        const QFileInfoList entries = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        for (const QFileInfo &entry : entries) {
            if (!copyTree(entry.absoluteFilePath(), QDir(to).filePath(entry.fileName()), error))
                return false;
        }
        QFile::setPermissions(to, QFile::permissions(from));
        return true;
    }
    if (!info.isFile()) {
        error = QStringLiteral("%1 is not a regular file.").arg(info.fileName()); // a socket, a device...
        return false;
    }
    if (!QFile::copy(from, to)) {
        error = QStringLiteral("Cannot copy %1.").arg(info.fileName());
        return false;
    }
    return true;
}

} // namespace

Result moveInto(const QString &path, const QString &dir)
{
    if (const QString why = transferProblem(path, dir); !why.isEmpty())
        return fail(why);
    const QFileInfo info(path);
    const QString target = QDir(dir).filePath(info.fileName());
    if (QFileInfo(info.absolutePath()).canonicalFilePath() == QFileInfo(dir).canonicalFilePath())
        return Result{path, QString()}; // already there
    const QFileInfo taken(target);
    if (taken.exists() || taken.isSymLink())
        return fail(QStringLiteral("\"%1\" already exists in the target folder.").arg(info.fileName()));
    if (QFile::rename(path, target) || QDir().rename(path, target))
        return Result{target, QString()};
    // Another drive: copy, and remove the original only when the copy is whole.
    if (!info.isDir() || info.isSymLink())
        return fail(QStringLiteral("Cannot move %1.").arg(info.fileName()));
    QString error;
    if (!copyTree(path, target, error)) {
        QDir(target).removeRecursively(); // what was copied so far
        return fail(error);
    }
    if (!QDir(path).removeRecursively())
        return fail(QStringLiteral("Copied %1, but could not remove the original.").arg(info.fileName()));
    return Result{target, QString()};
}

Result copyInto(const QString &path, const QString &dir)
{
    if (const QString why = transferProblem(path, dir); !why.isEmpty())
        return fail(why);
    const QFileInfo info(path);
    QString name = info.fileName();
    const QFileInfo taken(QDir(dir).filePath(name));
    if (taken.exists() || taken.isSymLink()) {
        if (QFileInfo(info.absolutePath()).canonicalFilePath() != QFileInfo(dir).canonicalFilePath())
            return fail(QStringLiteral("\"%1\" already exists in the target folder.").arg(name));
        name = copyName(dir, name);
    }
    const QString target = QDir(dir).filePath(name);
    QString error;
    if (!copyTree(path, target, error)) {
        if (QFileInfo(target).isDir() && !QFileInfo(target).isSymLink())
            QDir(target).removeRecursively();
        else
            QFile::remove(target);
        return fail(error);
    }
    return Result{target, QString()};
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
