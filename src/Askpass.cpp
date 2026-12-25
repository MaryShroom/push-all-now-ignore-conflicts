#include "Askpass.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QStandardPaths>

namespace {
constexpr qsizetype kMaxPromptBytes = 16 * 1024;
} // namespace

AskpassServer::AskpassServer(QObject *parent) : QObject(parent)
{
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&m_server, &QLocalServer::newConnection, this, &AskpassServer::onNewConnection);
}

AskpassServer::~AskpassServer()
{
    m_server.close();
}

bool AskpassServer::start()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        dir = QDir::tempPath();
    const QString name = QStringLiteral("panic-askpass-%1").arg(QRandomGenerator::system()->generate64(), 16, 16, QLatin1Char('0'));
    QLocalServer::removeServer(dir + QLatin1Char('/') + name);
    return m_server.listen(dir + QLatin1Char('/') + name);
}

void AskpassServer::onNewConnection()
{
    while (QLocalSocket *socket = m_server.nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
            // One question per connection: a percent-encoded line.
            if (socket->property("answered").toBool())
                return;
            const QByteArray buffered = socket->property("buffer").toByteArray() + socket->readAll();
            const int newline = buffered.indexOf('\n');
            if (newline < 0) {
                if (buffered.size() > kMaxPromptBytes)
                    socket->disconnectFromServer();
                else
                    socket->setProperty("buffer", buffered);
                return;
            }
            socket->setProperty("answered", true);
            socket->setProperty("buffer", QByteArray());
            const QString prompt = QString::fromUtf8(QByteArray::fromPercentEncoding(buffered.left(newline)));
            std::optional<QString> answer;
            if (m_handler)
                answer = m_handler(prompt);
            if (socket->state() != QLocalSocket::ConnectedState)
                return; // git gave up while the dialog was open
            if (answer)
                socket->write("+" + answer->toUtf8().toPercentEncoding() + "\n");
            else
                socket->write("-\n");
            socket->flush();
            socket->disconnectFromServer();
        });
    }
}

namespace askpass {

int runClient(const QString &socketPath, const QString &prompt, std::FILE *out)
{
    QLocalSocket socket;
    socket.connectToServer(socketPath);
    if (!socket.waitForConnected(5000))
        return 1;
    socket.write(prompt.left(8000).toUtf8().toPercentEncoding() + "\n");
    if (!socket.waitForBytesWritten(5000))
        return 1;

    // The user may take as long as they like to type.
    QByteArray reply;
    while (!reply.contains('\n')) {
        if (!socket.waitForReadyRead(-1) && socket.bytesAvailable() == 0)
            break;
        reply += socket.readAll();
    }
    const int newline = reply.indexOf('\n');
    if (newline < 1 || reply[0] != '+')
        return 1;
    const QByteArray answer = QByteArray::fromPercentEncoding(reply.mid(1, newline - 1));
    std::fwrite(answer.constData(), 1, size_t(answer.size()), out);
    std::fputc('\n', out);
    std::fflush(out);
    return 0;
}

bool isSecretPrompt(const QString &prompt)
{
    const QString p = prompt.toLower();
    return p.contains(QLatin1String("password")) || p.contains(QLatin1String("passphrase"))
        || p.contains(QLatin1String("pin for")) || p.contains(QLatin1String("token"));
}

bool isYesNoPrompt(const QString &prompt)
{
    return prompt.contains(QLatin1String("(yes/no"));
}

} // namespace askpass
