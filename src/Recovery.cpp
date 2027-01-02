#include "Recovery.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringDecoder>

#include <algorithm>

namespace recovery {

namespace {
constexpr int kVersion = 1;
constexpr qint64 kMaxHeaderBytes = 64 * 1024;
constexpr auto kOwner = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
constexpr auto kOwnerDir = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
}

Store::Store(const QString &dir)
    : m_dir(dir)
{
}

Store::~Store() = default;

QString Store::defaultDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/panic/recovery");
}

QString Store::newId()
{
    QString id;
    for (int i = 0; i < 4; ++i)
        id += QStringLiteral("%1").arg(QRandomGenerator::system()->generate(), 8, 16, QLatin1Char('0'));
    return id;
}

bool Store::validId(const QString &id)
{
    static const QRegularExpression pattern(QStringLiteral("^[0-9a-f]{32}$"));
    return pattern.match(id).hasMatch();
}

QString Store::fileFor(const QString &id) const
{
    return m_dir + QLatin1Char('/') + id + QStringLiteral(".txt");
}

bool Store::lock()
{
    if (m_dir.isEmpty() || !QDir().mkpath(m_dir))
        return false;
    QFile::setPermissions(m_dir, kOwnerDir); // the folder keeps everybody else out
    auto lockFile = std::make_unique<QLockFile>(m_dir + QStringLiteral("/lock"));
    lockFile->setStaleLockTime(0); // a lock is stale when its process is gone, however old
    if (!lockFile->tryLock(0))
        return false;
    m_lock = std::move(lockFile);
    return true;
}

bool Store::write(const Entry &entry)
{
    if (!validId(entry.id))
        return false;
    const QByteArray body = entry.text.toUtf8();
    if (body.size() > kMaxBytes)
        return false;

    QJsonObject header;
    header[QStringLiteral("v")] = kVersion;
    header[QStringLiteral("path")] = entry.path;
    header[QStringLiteral("name")] = entry.name;
    header[QStringLiteral("eol")] = entry.eol;
    header[QStringLiteral("bom")] = entry.bom;
    header[QStringLiteral("mtime")] = double(entry.mtime); // ms since 1970 is exact in a double
    header[QStringLiteral("size")] = double(entry.size);
    QByteArray bytes = QJsonDocument(header).toJson(QJsonDocument::Compact);
    bytes += '\n';
    bytes += body;

    const QString path = fileFor(entry.id);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return false;
    QFile::setPermissions(path, kOwner);
    return true;
}

void Store::remove(const QString &id)
{
    if (validId(id))
        QFile::remove(fileFor(id));
}

QList<Entry> Store::readAll() const
{
    QList<Entry> entries;
    QFileInfoList files = QDir(m_dir).entryInfoList({QStringLiteral("*.txt")}, QDir::Files, QDir::Time | QDir::Reversed);
    for (const QFileInfo &info : std::as_const(files)) {
        const QString id = info.completeBaseName();
        if (!validId(id) || info.size() > kMaxBytes + kMaxHeaderBytes)
            continue;
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QByteArray bytes = file.readAll();
        const qsizetype split = bytes.indexOf('\n');
        if (split < 0 || split > kMaxHeaderBytes)
            continue;
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(bytes.left(split), &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject())
            continue;
        const QJsonObject header = doc.object();
        if (header.value(QStringLiteral("v")).toInt() != kVersion)
            continue;
        QStringDecoder decoder(QStringConverter::Utf8);
        const QString text = decoder(QByteArrayView(bytes).sliced(split + 1));
        if (decoder.hasError())
            continue;

        Entry entry;
        entry.id = id;
        entry.path = header.value(QStringLiteral("path")).toString();
        entry.name = header.value(QStringLiteral("name")).toString();
        entry.eol = header.value(QStringLiteral("eol")).toString();
        if (entry.eol != QStringLiteral("\r\n") && entry.eol != QStringLiteral("\r"))
            entry.eol = QStringLiteral("\n"); // only the three line endings are real
        entry.bom = header.value(QStringLiteral("bom")).toBool();
        entry.mtime = qint64(header.value(QStringLiteral("mtime")).toDouble());
        entry.size = qint64(header.value(QStringLiteral("size")).toDouble());
        entry.text = text;
        if (entry.path.isEmpty() && entry.name.isEmpty())
            continue; // belongs to nothing
        entries.append(entry);
    }
    return entries;
}

} // namespace recovery
