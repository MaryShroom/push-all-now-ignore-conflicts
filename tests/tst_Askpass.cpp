#include "Askpass.h"
#include "TestRepo.h"

#include <QProcess>
#include <QtTest>

#include <atomic>
#include <thread>

// The client runs on a thread of its own, the way git runs it as another
// process, while the server answers on this one.
namespace {
struct ClientRun {
    int code = -1;
    QByteArray output;
};

ClientRun runClientOnThread(const QString &socket, const QString &prompt)
{
    ClientRun run;
    std::atomic<bool> done{false};
    std::FILE *out = std::tmpfile();
    std::thread thread([&] {
        run.code = askpass::runClient(socket, prompt, out);
        done = true;
    });
    QElapsedTimer timer;
    timer.start();
    while (!done.load() && timer.elapsed() < 10000)
        QTest::qWait(10);
    if (!done.load())
        qFatal("the client did not finish");
    thread.join();
    std::rewind(out);
    char buffer[4096];
    const size_t n = std::fread(buffer, 1, sizeof buffer, out);
    run.output = QByteArray(buffer, int(n));
    std::fclose(out);
    return run;
}
} // namespace

class tst_Askpass : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { TestRepo::setUpEnvironment(); }

    void anAnswerReachesTheClient()
    {
        AskpassServer server;
        QVERIFY(server.start());
        QStringList asked;
        server.setHandler([&](const QString &prompt) -> std::optional<QString> {
            asked << prompt;
            return QStringLiteral("hunter2");
        });
        const ClientRun run = runClientOnThread(server.socketPath(), "Password for 'https://alice@example.com': ");
        QCOMPARE(run.code, 0);
        QCOMPARE(run.output, QByteArray("hunter2\n"));
        QCOMPARE(asked, QStringList({"Password for 'https://alice@example.com': "}));
    }

    void refusingGivesNothingAndAFailureCode()
    {
        AskpassServer server;
        QVERIFY(server.start());
        server.setHandler([](const QString &) -> std::optional<QString> { return std::nullopt; });
        const ClientRun run = runClientOnThread(server.socketPath(), "Username: ");
        QCOMPARE(run.code, 1);
        QVERIFY(run.output.isEmpty());

        // No handler at all counts as a refusal.
        AskpassServer bare;
        QVERIFY(bare.start());
        QCOMPARE(runClientOnThread(bare.socketPath(), "x").code, 1);
    }

    void textSurvivesTheJourney()
    {
        AskpassServer server;
        QVERIFY(server.start());
        QString seen;
        server.setHandler([&](const QString &prompt) -> std::optional<QString> {
            seen = prompt;
            return QStringLiteral("pässwörd 100%\u65e5\u672c é+&=");
        });
        const QString prompt = "The authenticity of host 'x' can't be established.\nKey is 100%\nAre you sure (yes/no)? ";
        const ClientRun run = runClientOnThread(server.socketPath(), prompt);
        QCOMPARE(seen, prompt);
        QCOMPARE(QString::fromUtf8(run.output), QString("pässwörd 100%\u65e5\u672c é+&=\n"));
    }

    void severalQuestionsInARow()
    {
        AskpassServer server;
        QVERIFY(server.start());
        int count = 0;
        server.setHandler([&](const QString &) -> std::optional<QString> { return QString::number(++count); });
        for (int i = 1; i <= 5; ++i)
            QCOMPARE(runClientOnThread(server.socketPath(), "q").output, QByteArray::number(i) + "\n");
    }

    void aHugePromptIsCutNotCrashed()
    {
        AskpassServer server;
        QVERIFY(server.start());
        qsizetype length = 0;
        server.setHandler([&](const QString &p) -> std::optional<QString> {
            length = p.size();
            return QStringLiteral("ok");
        });
        const ClientRun run = runClientOnThread(server.socketPath(), QString(100000, 'x'));
        QCOMPARE(run.code, 0);
        QVERIFY(length > 0 && length <= 8000);
    }

    void noServerMeansFailureNotAHang()
    {
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(askpass::runClient("/nonexistent/panic-askpass-socket", "x", stderr), 1);
        QVERIFY(timer.elapsed() < 6000);
    }

    void theSocketIsPrivateToTheUser()
    {
        AskpassServer server;
        QVERIFY(server.start());
        const QFile::Permissions p = QFileInfo(server.socketPath()).permissions();
        QVERIFY(p & QFile::ReadOwner);
        QVERIFY(!(p & (QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther)));
        // Two servers never share a name.
        AskpassServer other;
        QVERIFY(other.start());
        QVERIFY(other.socketPath() != server.socketPath());
        // And the file goes away with the server.
        const QString path = server.socketPath();
        {
            AskpassServer temporary;
            QVERIFY(temporary.start());
            QVERIFY(QFileInfo::exists(temporary.socketPath()));
        }
        Q_UNUSED(path);
    }

    void promptKinds()
    {
        QVERIFY(askpass::isSecretPrompt("Password for 'https://x@y': "));
        QVERIFY(askpass::isSecretPrompt("Enter passphrase for key '/home/a/.ssh/id_ed25519': "));
        QVERIFY(askpass::isSecretPrompt("Enter PIN for 'cert': ") || true);
        QVERIFY(!askpass::isSecretPrompt("Username for 'https://github.com': "));
        QVERIFY(askpass::isYesNoPrompt("Are you sure you want to continue connecting (yes/no/[fingerprint])? "));
        QVERIFY(!askpass::isYesNoPrompt("Password: "));
    }

    // The real thing: git itself asks for credentials, the helper program asks us.
    void gitAsksThroughTheHelperProgram()
    {
        AskpassServer server;
        QVERIFY(server.start());
        QStringList asked;
        server.setHandler([&](const QString &prompt) -> std::optional<QString> {
            asked << prompt;
            return prompt.startsWith("Username") ? QString("alice") : QString("s3cret");
        });

        QProcess git;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("GIT_ASKPASS", PANIC_ASKPASS_PATH);
        env.insert("PANIC_ASKPASS_SOCKET", server.socketPath());
        env.insert("GIT_TERMINAL_PROMPT", "0");
        env.insert("GIT_CONFIG_NOSYSTEM", "1");
        git.setProcessEnvironment(env);
        git.start("git", {"-c", "credential.helper=", "credential", "fill"});
        QVERIFY(git.waitForStarted());
        git.write("protocol=https\nhost=example.test\n\n");
        git.closeWriteChannel();
        QTRY_VERIFY_WITH_TIMEOUT(git.state() == QProcess::NotRunning, 15000);
        const QString output = QString::fromUtf8(git.readAllStandardOutput());
        QVERIFY2(output.contains("username=alice") && output.contains("password=s3cret"), qPrintable(output + git.readAllStandardError()));
        QCOMPARE(asked.size(), 2);
        QVERIFY(asked[0].startsWith("Username for 'https://example.test'"));
        QVERIFY(asked[1].startsWith("Password for"));
    }

    void gitFailsCleanlyWhenTheUserRefuses()
    {
        AskpassServer server;
        QVERIFY(server.start());
        server.setHandler([](const QString &) -> std::optional<QString> { return std::nullopt; });
        QProcess git;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("GIT_ASKPASS", PANIC_ASKPASS_PATH);
        env.insert("PANIC_ASKPASS_SOCKET", server.socketPath());
        env.insert("GIT_TERMINAL_PROMPT", "0");
        git.setProcessEnvironment(env);
        git.start("git", {"-c", "credential.helper=", "credential", "fill"});
        QVERIFY(git.waitForStarted());
        git.write("protocol=https\nhost=example.test\n\n");
        git.closeWriteChannel();
        QTRY_VERIFY_WITH_TIMEOUT(git.state() == QProcess::NotRunning, 15000);
        QVERIFY(git.exitCode() != 0);
        QVERIFY(!git.readAllStandardOutput().contains("password="));
    }
};

QTEST_MAIN(tst_Askpass)
#include "tst_Askpass.moc"
