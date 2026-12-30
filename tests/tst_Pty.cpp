#include "Pty.h"

#include <QtTest>
#include <QTemporaryDir>
#include <signal.h>

using term::Pty;

namespace {
struct Run {
    QByteArray out;
    int code = -1;
    bool done = false;
};

Pty::Options sh(const QString &script, const QString &cwd = {})
{
    Pty::Options o;
    o.program = "/bin/sh";
    o.arguments = {"-c", script};
    o.workingDirectory = cwd;
    return o;
}

bool runTo(Pty &p, Run &r, int ms = 10000)
{
    QObject::connect(&p, &Pty::dataReceived, &p, [&r](const QByteArray &d) { r.out += d; });
    QObject::connect(&p, &Pty::finished, &p, [&r](int c) {
        r.code = c;
        r.done = true;
    });
    return QTest::qWaitFor([&] { return r.done; }, ms);
}
} // namespace

class tst_Pty : public QObject
{
    Q_OBJECT
private slots:
    void outputAndExitCode()
    {
        Pty p;
        Run r;
        QString err;
        QVERIFY2(p.start(sh("echo hello; exit 3"), &err), qPrintable(err));
        QVERIFY(runTo(p, r));
        QVERIFY(r.out.contains("hello"));
        QCOMPARE(r.code, 3);
        QVERIFY(!p.isRunning());
    }
    void workingDirectory()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Pty p;
        Run r;
        QVERIFY(p.start(sh("pwd", dir.path())));
        QVERIFY(runTo(p, r));
        QVERIFY(r.out.contains(QFileInfo(dir.path()).canonicalFilePath().toUtf8()));
    }
    void environment()
    {
        qputenv("PANIC_TEST_REMOVED", "yes");
        Pty::Options o = sh("echo A=$PANIC_TEST_ADDED R=$PANIC_TEST_REMOVED T=$TERM");
        o.environment = {"PANIC_TEST_ADDED=1", "TERM=xterm-256color"};
        o.removeEnvironment = {"PANIC_TEST_REMOVED"};
        Pty p;
        Run r;
        QVERIFY(p.start(o));
        QVERIFY(runTo(p, r));
        QVERIFY2(r.out.contains("A=1 R= T=xterm-256color"), r.out.constData());
    }
    void inputReachesTheProgram()
    {
        Pty p;
        Run r;
        QVERIFY(p.start(sh("read x; echo got:$x")));
        p.write("abc\n");
        QVERIFY(runTo(p, r));
        QVERIFY(r.out.contains("got:abc"));
    }
    void isATerminal()
    {
        Pty p;
        Run r;
        QVERIFY(p.start(sh("[ -t 0 ] && [ -t 1 ] && echo tty")));
        QVERIFY(runTo(p, r));
        QVERIFY(r.out.contains("tty"));
    }
    void sizeAndResize()
    {
        Pty::Options o = sh("stty size; read x; stty size");
        o.cols = 100;
        o.rows = 30;
        Pty p;
        Run r;
        QObject::connect(&p, &Pty::dataReceived, &p, [&r](const QByteArray &d) { r.out += d; });
        QObject::connect(&p, &Pty::finished, &p, [&r](int c) {
            r.code = c;
            r.done = true;
        });
        QVERIFY(p.start(o));
        QVERIFY(QTest::qWaitFor([&] { return r.out.contains("30 100"); }, 5000));
        p.setSize(60, 20);
        p.write("\n");
        QVERIFY(QTest::qWaitFor([&] { return r.done; }, 10000));
        QVERIFY2(r.out.contains("20 60"), r.out.constData());
    }
    void unknownProgram()
    {
        Pty p;
        Pty::Options o;
        o.program = "/nonexistent/shell";
        QString err;
        Run r;
        const bool ok = p.start(o, &err);
        if (ok) { // the failure may only show as the child exiting
            QVERIFY(runTo(p, r));
            QVERIFY(r.code != 0);
        } else {
            QVERIFY(!err.isEmpty());
        }
    }
    void hangUpEndsTheShell()
    {
        Pty p;
        Run r;
        QVERIFY(p.start(sh("sleep 30")));
        QTRY_VERIFY(p.isRunning());
        p.hangUp();
        QVERIFY(runTo(p, r));
        QVERIFY(r.code != 0);
    }
    void bigOutputIsNotLost()
    {
        Pty p;
        Run r;
        QVERIFY(p.start(sh("seq 1 20000")));
        QVERIFY(runTo(p, r, 20000));
        QVERIFY(r.out.contains("\n20000"));
        QVERIFY(r.out.size() > 100000);
    }
    void bigInputIsNotLost()
    {
        Pty p;
        Run r;
        QVERIFY(p.start(sh("stty -echo; wc -c")));
        QTest::qWait(200);
        QByteArray data(100000, 'x');
        for (int i = 4095; i < data.size(); i += 4096)
            data[i] = '\n'; // lines short enough for the terminal's line buffer
        data.append("\n");
        p.write(data);
        p.write(QByteArray(1, '\x04')); // EOF at the start of a line
        QVERIFY(runTo(p, r, 20000));
        QVERIFY2(r.out.contains(QByteArray::number(data.size())), r.out.constData());
    }
    void destroyingRunningPtyKillsIt()
    {
        qint64 pid = 0;
        {
            Pty p;
            QVERIFY(p.start(sh("sleep 30")));
            pid = p.processId();
            QVERIFY(pid > 0);
        }
        QTRY_VERIFY_WITH_TIMEOUT(::kill(pid_t(pid), 0) != 0, 5000);
    }
};

QTEST_MAIN(tst_Pty)
#include "tst_Pty.moc"
