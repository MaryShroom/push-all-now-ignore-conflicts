#include "GitCli.h"
#include "RepoSession.h"
#include "TestRepo.h"

#include <QSignalSpy>
#include <QtTest>

Q_DECLARE_METATYPE(GitStatus)
Q_DECLARE_METATYPE(GitError)

namespace {
std::unique_ptr<GitBackend> cli(const QString &dir)
{
    return std::make_unique<GitCli>(dir);
}

bool hasEntry(const GitStatus &status, const QString &path)
{
    for (const GitStatusEntry &e : status.entries) {
        if (e.path == path)
            return true;
    }
    return false;
}
} // namespace

class tst_RepoSession : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        TestRepo::setUpEnvironment();
        qRegisterMetaType<GitStatus>();
        qRegisterMetaType<GitError>();
    }

    void reportsNotARepository()
    {
        TestRepo plain(false);
        RepoSession session(cli(plain.path()));
        QSignalSpy notRepo(&session, &RepoSession::notARepository);
        QSignalSpy status(&session, &RepoSession::statusReady);
        session.start();
        QTRY_COMPARE(notRepo.count(), 1);
        QCOMPARE(status.count(), 0);
    }

    void reportsMissingGit()
    {
        TestRepo repo;
        RepoSession session(std::make_unique<GitCli>(repo.path(), "/nonexistent/git"));
        QSignalSpy failed(&session, &RepoSession::failed);
        session.start();
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed[0][0].value<GitError>().kind, GitErrorKind::GitNotFound);
    }

    void firstStatusAfterStart()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        RepoSession session(cli(repo.path()));
        QSignalSpy opened(&session, &RepoSession::opened);
        QSignalSpy status(&session, &RepoSession::statusReady);
        session.start();
        QTRY_COMPARE(status.count(), 1);
        QCOMPARE(opened.count(), 1);
        QCOMPARE(opened[0][0].toString(), repo.path());
        QVERIFY(hasEntry(status[0][0].value<GitStatus>(), "a.txt"));
    }

    void refreshesWhenAFileChanges()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.commitAll("c");
        RepoSession session(cli(repo.path()));
        QSignalSpy status(&session, &RepoSession::statusReady);
        session.start();
        QTRY_COMPARE(status.count(), 1);

        repo.write("a.txt", "2");
        QTRY_VERIFY_WITH_TIMEOUT(status.count() >= 2, 3000);
        QVERIFY(hasEntry(status.last()[0].value<GitStatus>(), "a.txt"));
    }

    void idleMeansNoRefreshes()
    {
        // Guards against feedback: reading the status must not cause another one.
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.commitAll("c");
        repo.write("a.txt", "2");
        RepoSession session(cli(repo.path()));
        QSignalSpy status(&session, &RepoSession::statusReady);
        session.start();
        QTRY_COMPARE(status.count(), 1);
        QTest::qWait(1500);
        QCOMPARE(status.count(), 1);
    }

    void seesChangesMadeByGitItself()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.commitAll("c");
        repo.write("a.txt", "2");
        RepoSession session(cli(repo.path()));
        QSignalSpy status(&session, &RepoSession::statusReady);
        session.start();
        QTRY_COMPARE(status.count(), 1);

        repo.git({"add", "a.txt"});
        QTRY_VERIFY_WITH_TIMEOUT(status.count() >= 2, 3000);
        QCOMPARE(status.last()[0].value<GitStatus>().entries[0].index, GitFileState::Modified);

        const int before = status.count();
        repo.git({"commit", "-q", "-m", "two"});
        QTRY_VERIFY_WITH_TIMEOUT(status.count() > before, 3000);
        QVERIFY(status.last()[0].value<GitStatus>().entries.isEmpty());

        const int beforeBranch = status.count();
        repo.git({"switch", "-q", "-c", "other"});
        QTRY_VERIFY_WITH_TIMEOUT(status.count() > beforeBranch, 3000);
        QCOMPARE(status.last()[0].value<GitStatus>().branch.head, QString("other"));
    }

    void watchesDirectoriesCreatedLater()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.commitAll("c");
        RepoSession session(cli(repo.path()));
        QSignalSpy status(&session, &RepoSession::statusReady);
        session.start();
        QTRY_COMPARE(status.count(), 1);

        repo.write("deep/er/x.txt", "1");
        QTRY_VERIFY_WITH_TIMEOUT(status.count() >= 2, 3000);
        repo.commitAll("add");
        QTRY_VERIFY_WITH_TIMEOUT(status.last()[0].value<GitStatus>().entries.isEmpty(), 3000);

        // The new directory must be watched now, two levels down.
        const int before = status.count();
        repo.write("deep/er/x.txt", "2");
        QTRY_VERIFY_WITH_TIMEOUT(status.count() > before, 3000);
        QVERIFY(hasEntry(status.last()[0].value<GitStatus>(), "deep/er/x.txt"));
    }

    void ignoredDirectoriesAreNotWatched()
    {
        TestRepo repo;
        repo.write(".gitignore", "build/\n");
        repo.write("build/o.bin", "1");
        repo.commitAll("c");
        RepoSession session(cli(repo.path()));
        QSignalSpy status(&session, &RepoSession::statusReady);
        session.start();
        QTRY_COMPARE(status.count(), 1);

        repo.write("build/o.bin", "2");
        repo.write("build/new.bin", "2");
        QTest::qWait(1000);
        QCOMPARE(status.count(), 1);
    }

    void burstsAreCoalesced()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        repo.commitAll("c");
        RepoSession session(cli(repo.path()));
        QSignalSpy status(&session, &RepoSession::statusReady);
        session.start();
        QTRY_COMPARE(status.count(), 1);

        for (int i = 0; i < 100; ++i)
            repo.write(QStringLiteral("f%1.txt").arg(i), "x");
        QTRY_VERIFY_WITH_TIMEOUT(status.last()[0].value<GitStatus>().entries.size() == 100, 5000);
        QTest::qWait(500);
        // 100 file creations should cost a handful of refreshes, not 100.
        QVERIFY2(status.count() <= 6, qPrintable(QString::number(status.count())));
    }

    void manualRefreshWorksWhileBusy()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        RepoSession session(cli(repo.path()));
        QSignalSpy status(&session, &RepoSession::statusReady);
        session.start();
        for (int i = 0; i < 20; ++i)
            session.refresh();
        QTRY_VERIFY(status.count() >= 1);
        QTest::qWait(500);
        QVERIFY(status.count() <= 3);
    }

    void destroyingWhileBusyIsSafe()
    {
        TestRepo repo;
        repo.write("a.txt", "1");
        for (int i = 0; i < 20; ++i) {
            auto *session = new RepoSession(cli(repo.path()));
            QSignalSpy status(session, &RepoSession::statusReady);
            session->start();
            if (i % 2)
                QTest::qWait(i);
            delete session;
        }
        QTest::qWait(100); // nothing may arrive for the deleted sessions
    }
};

QTEST_GUILESS_MAIN(tst_RepoSession)
#include "tst_RepoSession.moc"
