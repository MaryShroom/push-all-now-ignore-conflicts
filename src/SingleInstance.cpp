#include "SingleInstance.h"

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>
#include <QSharedPointer>
#include <QTimer>

#include <unistd.h>

namespace {
constexpr int kMaxMessage = 256 * 1024; // bytes
constexpr int kMaxFiles = 200;
constexpr int kReadTimeoutMs = 2000;    // a client that does not finish its message is dropped
constexpr int kClientWaitMs = 2000;
} // namespace

QString SingleInstance::defaultName()
{
    QString dir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        dir = QDir::tempPath();
    return QDir(dir).filePath(QStringLiteral("panic-%1.sock").arg(::getuid()));
}

bool SingleInstance::forward(const QString &name, const QStringList &files)
{
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(kClientWaitMs / 4))
        return false;
    QJsonArray list;
    for (const QString &file : files)
        list.append(file);
    QByteArray message = QJsonDocument(QJsonObject{{"v", 1}, {"files", list}}).toJson(QJsonDocument::Compact);
    message += '\n';
    socket.write(message);
    if (!socket.waitForBytesWritten(kClientWaitMs))
        return false;
    // The answer tells the file was taken over; without it the caller starts a
    // window of its own, so a hung or half-dead instance cannot swallow a file.
    while (!socket.canReadLine()) {
        if (!socket.waitForReadyRead(kClientWaitMs))
            return false;
    }
    return socket.readLine().trimmed() == "ok";
}

SingleInstance::SingleInstance(QObject *parent)
    : QObject(parent)
{
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&m_server, &QLocalServer::newConnection, this, &SingleInstance::onNewConnection);
}

bool SingleInstance::listen(const QString &name)
{
    if (m_server.isListening())
        return true;
    // A name that is taken is taken by a live instance (leave it alone) or by a
    // file a crashed one left behind (clear it). Only a connection tells them
    // apart, so ask before listening: listen() itself may clear the file.
    {
        QLocalSocket probe;
        probe.connectToServer(name);
        if (probe.waitForConnected(kClientWaitMs / 4))
            return false;
    }
    QLocalServer::removeServer(name);
    return m_server.listen(name);
}

void SingleInstance::onNewConnection()
{
    while (QLocalSocket *socket = m_server.nextPendingConnection()) {
        const auto buffer = QSharedPointer<QByteArray>::create(); // lives as long as the connection's slot
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(kReadTimeoutMs, socket, [socket] { socket->abort(); });
        connect(socket, &QLocalSocket::readyRead, this, [this, socket, buffer] {
            buffer->append(socket->readAll());
            if (buffer->size() > kMaxMessage) {
                socket->abort();
                return;
            }
            const int end = buffer->indexOf('\n');
            if (end < 0)
                return; // the rest is still on its way
            const QJsonObject object = QJsonDocument::fromJson(buffer->left(end)).object();
            buffer->clear();
            QStringList files;
            for (const QJsonValue &value : object.value("files").toArray()) {
                const QString path = value.toString();
                if (QDir::isAbsolutePath(path) && files.size() < kMaxFiles)
                    files << path;
            }
            if (object.value("v").toInt() != 1 || files.isEmpty()) {
                socket->write("no\n");
                socket->disconnectFromServer();
                return;
            }
            socket->write("ok\n");
            socket->flush();
            socket->disconnectFromServer();
            emit filesRequested(files);
        });
    }
}
