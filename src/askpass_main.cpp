// panic-askpass: what git and ssh run when they need a password. It asks the
// IDE (see Askpass.h) and prints the answer.
#include "Askpass.h"

#include <QCoreApplication>

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QString socket = qEnvironmentVariable("PANIC_ASKPASS_SOCKET");
    if (socket.isEmpty())
        return 1;
    const QString prompt = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    return askpass::runClient(socket, prompt, stdout);
}
