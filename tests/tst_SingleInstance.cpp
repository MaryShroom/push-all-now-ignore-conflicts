#include "SingleInstance.h"

#include <QFileInfo>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <atomic>
#include <thread>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

// Runs SingleInstance::forward on its own thread, so the server in this one can answer.
struct Forwarder {
    std::atomic<int> state{0}; // 0 running, 1 took it, 2 refused
    std::thread thread;
    Forwarder(const QString &name, const QStringList &files)
        : thread([this, name, files] { state = SingleInstance::forward(name, files) ? 1 : 2; })
    {
    }
    ~Forwarder() { thread.join(); }
};

// What the server says to a raw line, asked on another thread so that the server in this one can answer.
QByteArray ask(const QString &name, const QByteArray &line)
{
    std::atomic<bool> done{false};
    QByteArray answer;
    std::thread thread([&] {
        QLocalSocket socket;
        socket.connectToServer(name);
        if (!socket.waitForConnected(1000)) {
            answer = "<no connection>";
        } else {
            socket.write(line);
            socket.waitForBytesWritten(1000);
            if (!socket.canReadLine() && !socket.waitForReadyRead(2000))
                answer = "<no answer>";
            else
                answer = socket.readLine().trimmed();
        }
        done = true;
    });
    for (int i = 0; i < 500 && !done.load(); ++i)
        QTest::qWait(10);
    thread.join();
    return answer;
}

} // namespace

class tst_SingleInstance : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(m_dir.isValid()); }

    void nobodyListeningMeansNoForwarding()
    {
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!SingleInstance::forward(m_dir.path() + "/none.sock", {"/tmp/a.txt"}));
        QVERIFY(timer.elapsed() < 2000);
    }

    void aRunningInstanceTakesTheFiles()
    {
        const QString name = m_dir.path() + "/a.sock";
        SingleInstance server;
        QVERIFY(server.listen(name));
        QSignalSpy spy(&server, &SingleInstance::filesRequested);
        Forwarder client(name, {"/tmp/a b.txt", "/home/x/ü.cpp"});
        QTRY_COMPARE(client.state.load(), 1);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toStringList(), (QStringList{"/tmp/a b.txt", "/home/x/ü.cpp"}));
    }

    void theSocketIsOnlyForTheUser()
    {
        const QString name = m_dir.path() + "/perm.sock";
        SingleInstance server;
        QVERIFY(server.listen(name));
        QVERIFY(server.listen(name)); // again: nothing changes
        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
        QVERIFY(!(QFileInfo(name).permissions() & others));
        QVERIFY(QFileInfo(name).permissions() & QFile::WriteOwner);
    }

    void aSecondListenerLeavesTheFirstAlone()
    {
        const QString name = m_dir.path() + "/two.sock";
        SingleInstance first;
        QVERIFY(first.listen(name));
        SingleInstance second;
        QVERIFY(!second.listen(name));
        QSignalSpy spy(&first, &SingleInstance::filesRequested);
        Forwarder client(name, {"/tmp/x.txt"});
        QTRY_COMPARE(client.state.load(), 1);
        QCOMPARE(spy.count(), 1);
    }

    void aSocketLeftByACrashIsReplaced()
    {
        const QString name = m_dir.path() + "/stale.sock";
        // a socket file with nobody behind it
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        QVERIFY(fd >= 0);
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        const QByteArray path = QFile::encodeName(name);
        QVERIFY(size_t(path.size()) < sizeof address.sun_path);
        std::memcpy(address.sun_path, path.constData(), size_t(path.size()));
        QCOMPARE(::bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof address), 0);
        ::close(fd);
        QVERIFY(QFileInfo::exists(name));
        QVERIFY(!SingleInstance::forward(name, {"/tmp/x.txt"})); // nobody answers
        SingleInstance server;
        QVERIFY(server.listen(name));
        QSignalSpy spy(&server, &SingleInstance::filesRequested);
        Forwarder client(name, {"/tmp/x.txt"});
        QTRY_COMPARE(client.state.load(), 1);
    }

    void onlyAbsolutePathsAreTaken()
    {
        const QString name = m_dir.path() + "/abs.sock";
        SingleInstance server;
        QVERIFY(server.listen(name));
        QSignalSpy spy(&server, &SingleInstance::filesRequested);
        Forwarder relative(name, {"relative.txt", "../up.txt"});
        QTRY_COMPARE(relative.state.load(), 2); // refused: the caller opens its own window
        QCOMPARE(spy.count(), 0);
        // a mix gives the absolute ones
        Forwarder mixed(name, {"rel.txt", "/tmp/ok.txt"});
        QTRY_COMPARE(mixed.state.load(), 1);
        QCOMPARE(spy.at(0).at(0).toStringList(), QStringList{"/tmp/ok.txt"});
    }

    void nonsenseIsAnsweredNoAndIgnored()
    {
        const QString name = m_dir.path() + "/junk.sock";
        SingleInstance server;
        QVERIFY(server.listen(name));
        QSignalSpy spy(&server, &SingleInstance::filesRequested);
        QCOMPARE(ask(name, "not json\n"), QByteArray("no"));
        QCOMPARE(ask(name, "{\"v\":2,\"files\":[\"/tmp/a\"]}\n"), QByteArray("no"));
        QCOMPARE(ask(name, "{\"v\":1,\"files\":[]}\n"), QByteArray("no"));
        QCOMPARE(ask(name, "{\"v\":1,\"files\":\"/tmp/a\"}\n"), QByteArray("no"));
        QCOMPARE(ask(name, "{\"v\":1,\"files\":[1,null,{}]}\n"), QByteArray("no"));
        QCOMPARE(spy.count(), 0);
        QCOMPARE(ask(name, "{\"v\":1,\"files\":[\"/tmp/good\"]}\n"), QByteArray("ok"));
        QCOMPARE(spy.count(), 1);
    }

    void tooManyFilesAreCut()
    {
        const QString name = m_dir.path() + "/many.sock";
        SingleInstance server;
        QVERIFY(server.listen(name));
        QSignalSpy spy(&server, &SingleInstance::filesRequested);
        QStringList files;
        for (int i = 0; i < 300; ++i)
            files << QString("/tmp/f%1.txt").arg(i);
        Forwarder client(name, files);
        QTRY_COMPARE(client.state.load(), 1);
        QCOMPARE(spy.at(0).at(0).toStringList().size(), 200);
        QCOMPARE(spy.at(0).at(0).toStringList().first(), QString("/tmp/f0.txt"));
    }

    void anEndlessMessageIsDropped()
    {
        const QString name = m_dir.path() + "/big.sock";
        SingleInstance server;
        QVERIFY(server.listen(name));
        QSignalSpy spy(&server, &SingleInstance::filesRequested);
        QLocalSocket socket;
        socket.connectToServer(name);
        QVERIFY(socket.waitForConnected(1000));
        const QByteArray chunk(64 * 1024, 'x'); // never a newline
        for (int i = 0; i < 8 && socket.state() == QLocalSocket::ConnectedState; ++i) {
            socket.write(chunk);
            socket.waitForBytesWritten(1000);
            QTest::qWait(20);
        }
        QTRY_VERIFY_WITH_TIMEOUT(socket.state() != QLocalSocket::ConnectedState, 1000); // before the time limit would do it
        QCOMPARE(spy.count(), 0);
        // and the server still works
        QCOMPARE(ask(name, "{\"v\":1,\"files\":[\"/tmp/good\"]}\n"), QByteArray("ok"));
    }

    void aClientThatNeverFinishesIsDropped()
    {
        const QString name = m_dir.path() + "/slow.sock";
        SingleInstance server;
        QVERIFY(server.listen(name));
        QLocalSocket socket;
        socket.connectToServer(name);
        QVERIFY(socket.waitForConnected(1000));
        socket.write("{\"v\":1,");
        socket.waitForBytesWritten(1000);
        QTRY_VERIFY_WITH_TIMEOUT(socket.state() != QLocalSocket::ConnectedState, 5000);
    }

    void severalMessagesAreEachAnswered()
    {
        const QString name = m_dir.path() + "/seq.sock";
        SingleInstance server;
        QVERIFY(server.listen(name));
        QSignalSpy spy(&server, &SingleInstance::filesRequested);
        for (int i = 0; i < 3; ++i) {
            Forwarder client(name, {QString("/tmp/n%1.txt").arg(i)});
            QTRY_COMPARE(client.state.load(), 1);
        }
        QCOMPARE(spy.count(), 3);
    }

    void theDefaultNameIsInTheRuntimeFolder()
    {
        const QByteArray saved = qgetenv("XDG_RUNTIME_DIR");
        qputenv("XDG_RUNTIME_DIR", m_dir.path().toUtf8());
        QCOMPARE(SingleInstance::defaultName(), m_dir.path() + QString("/panic-%1.sock").arg(::getuid()));
        qputenv("XDG_RUNTIME_DIR", m_dir.path().toUtf8() + "/missing");
        QVERIFY(SingleInstance::defaultName().startsWith(QDir::tempPath())); // not usable: the temp folder
        if (saved.isNull())
            qunsetenv("XDG_RUNTIME_DIR");
        else
            qputenv("XDG_RUNTIME_DIR", saved);
    }

private:
    QTemporaryDir m_dir;
};

QTEST_MAIN(tst_SingleInstance)
#include "tst_SingleInstance.moc"
