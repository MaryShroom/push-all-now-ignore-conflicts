#pragma once

#include <QLocalServer>
#include <QObject>
#include <QString>

#include <cstdio>
#include <functional>
#include <optional>

// How git asks for a password without a terminal.
//
// Git (and ssh) run the program named by GIT_ASKPASS / SSH_ASKPASS with the
// prompt as its only argument, and read the answer from its output. Ours is
// the small `panic-askpass` program. It connects to this server, which runs
// inside the IDE, so the question can be shown in a dialog.
//
// The socket belongs to the user alone (mode 0600). Prompts and answers are
// never written to disk or logged.
class AskpassServer : public QObject
{
    Q_OBJECT

public:
    // Returns the answer, or nothing when the user refused. Called on the
    // thread of the server, once per question. It may run a dialog.
    using Handler = std::function<std::optional<QString>(const QString &prompt)>;

    explicit AskpassServer(QObject *parent = nullptr);
    ~AskpassServer() override;

    bool start();
    QString socketPath() const { return m_server.fullServerName(); }
    void setHandler(Handler handler) { m_handler = std::move(handler); }

private:
    void onNewConnection();

    QLocalServer m_server;
    Handler m_handler;
};

namespace askpass {

// The program's whole job: ask the server, print the answer and a newline to
// `out`. Returns the exit code: 0 when answered, 1 otherwise.
int runClient(const QString &socketPath, const QString &prompt, std::FILE *out);

// Questions that want a secret typed in the dark.
bool isSecretPrompt(const QString &prompt);
// Questions that want "yes" or "no".
bool isYesNoPrompt(const QString &prompt);

} // namespace askpass
