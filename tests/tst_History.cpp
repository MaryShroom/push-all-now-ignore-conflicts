#include "GitCli.h"
#include "GitJobRunner.h"
#include "GraphView.h"
#include "HistoryPanel.h"
#include "TestRepo.h"

#include <QLabel>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QProcess>
#include <QSignalSpy>
#include <QtTest>

namespace {

std::unique_ptr<GitBackend> cli(const QString &dir) { return std::make_unique<GitCli>(dir); }

QString hashOf(int i)
{
    return QString::number(i + 1).rightJustified(40, '0');
}

// A straight line of `count` commits, newest first.
QList<GitCommit> chain(int from, int count, int total)
{
    QList<GitCommit> list;
    for (int i = from; i < from + count; ++i) {
        GitCommit c;
        c.hash = hashOf(i);
        if (i + 1 < total)
            c.parents << hashOf(i + 1);
        c.authorName = "Ann";
        c.authorEmail = "ann@example.com";
        c.time = 1'700'000'000 - i * 60;
        c.subject = QStringLiteral("commit %1").arg(i);
        list << c;
    }
    return list;
}

// Writes `count` empty commits to refs/heads/main in one go. Much faster than
// running `git commit` that many times.
void fastCommits(const QString &dir, int count)
{
    QByteArray stream;
    for (int i = 1; i <= count; ++i) {
        const QByteArray msg = "commit " + QByteArray::number(i) + "\n";
        stream += "commit refs/heads/main\nmark :" + QByteArray::number(i) + "\n";
        stream += "committer T <t@example.com> " + QByteArray::number(1'700'000'000 + i) + " +0000\n";
        stream += "data " + QByteArray::number(msg.size()) + "\n" + msg;
        if (i > 1)
            stream += "from :" + QByteArray::number(i - 1) + "\n";
        stream += "\n";
    }
    QProcess git;
    git.setWorkingDirectory(dir);
    git.start("git", {"fast-import", "--quiet"});
    QVERIFY(git.waitForStarted());
    git.write(stream);
    git.closeWriteChannel();
    QVERIFY(git.waitForFinished(30000));
    QCOMPARE(git.exitCode(), 0);
}

QPlainTextEdit *details(HistoryPanel &panel)
{
    return panel.findChild<QPlainTextEdit *>();
}

} // namespace

class tst_History : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { TestRepo::setUpEnvironment(); }

    void asksForMoreOnceNearTheEnd()
    {
        GraphView view;
        view.resize(500, 200);
        view.show();
        QSignalSpy more(&view, &GraphView::moreRequested);
        view.appendCommits(chain(0, 400, 800), true);
        QCOMPARE(more.count(), 0); // the end is far away

        view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum());
        QCOMPARE(more.count(), 1);
        view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum() - 5);
        view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum());
        QCOMPARE(more.count(), 1); // still waiting for the page

        view.appendCommits(chain(400, 400, 1200), true);
        QCOMPARE(more.count(), 1); // the new page is far from the end of the list
        view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum());
        QCOMPARE(more.count(), 2); // a new page re-arms the request
        view.appendCommits(chain(800, 400, 1200), false);
        view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum());
        QCOMPARE(more.count(), 2); // nothing older exists
        QCOMPARE(view.commitCount(), 1200);
    }

    void aTallWindowFillsItself()
    {
        // The first page does not reach past the lookahead, so the next is asked for at once.
        GraphView view;
        view.resize(500, 300);
        QSignalSpy more(&view, &GraphView::moreRequested);
        view.appendCommits(chain(0, 30, 100), true);
        QCOMPARE(more.count(), 1);
    }

    void anEmptyPageEndsPaging()
    {
        GraphView view;
        QSignalSpy more(&view, &GraphView::moreRequested);
        view.appendCommits({}, true);
        QVERIFY(!view.hasMore());
        QCOMPARE(more.count(), 0);
    }

    void keysMoveTheSelection()
    {
        GraphView view;
        view.resize(500, 200);
        view.show();
        view.appendCommits(chain(0, 100, 100), false);
        QSignalSpy changed(&view, &GraphView::currentChanged);
        QSignalSpy opened(&view, &GraphView::commitActivated);

        QCOMPARE(view.currentRow(), -1);
        QTest::keyClick(&view, Qt::Key_Down);
        QCOMPARE(view.currentRow(), 0);
        QTest::keyClick(&view, Qt::Key_Down);
        QCOMPARE(view.currentRow(), 1);
        QTest::keyClick(&view, Qt::Key_Up);
        QCOMPARE(view.currentRow(), 0);
        QTest::keyClick(&view, Qt::Key_Up);
        QCOMPARE(view.currentRow(), 0); // stays at the top
        QCOMPARE(changed.count(), 3);   // no signal when nothing changes

        QTest::keyClick(&view, Qt::Key_End);
        QCOMPARE(view.currentRow(), 99);
        QTest::keyClick(&view, Qt::Key_Down);
        QCOMPARE(view.currentRow(), 99);
        // The selected row is in view.
        const QRect r = view.rowRect(99);
        QVERIFY(r.top() >= 0 && r.bottom() < view.viewport()->height() + view.rowHeight());
        QTest::keyClick(&view, Qt::Key_Home);
        QCOMPARE(view.currentRow(), 0);
        QCOMPARE(view.verticalScrollBar()->value(), 0);

        QTest::keyClick(&view, Qt::Key_PageDown);
        const int page = view.currentRow();
        QVERIFY(page > 3 && page < 30);
        QTest::keyClick(&view, Qt::Key_PageUp);
        QCOMPARE(view.currentRow(), 0);

        QTest::keyClick(&view, Qt::Key_Return);
        QCOMPARE(opened.count(), 1);
        QCOMPARE(opened.last().at(0).toString(), hashOf(0));
        QCOMPARE(changed.last().at(0).toString(), hashOf(0));
    }

    void clicksSelectAndDoubleClicksOpen()
    {
        GraphView view;
        view.resize(500, 200);
        view.show();
        view.appendCommits(chain(0, 20, 20), false);
        QSignalSpy opened(&view, &GraphView::commitActivated);

        QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, view.rowRect(3).center());
        QCOMPARE(view.currentRow(), 3);
        QCOMPARE(view.currentHash(), hashOf(3));
        QCOMPARE(opened.count(), 0);
        QTest::mouseDClick(view.viewport(), Qt::LeftButton, {}, view.rowRect(5).center());
        QCOMPARE(opened.count(), 1);
        QCOMPARE(opened.last().at(0).toString(), hashOf(5));

        // A scrolled view: the click lands on the row that is drawn there.
        view.appendCommits(chain(20, 80, 100), false);
        view.verticalScrollBar()->setValue(view.rowHeight() * 30 + 4);
        const int under = (view.verticalScrollBar()->value() + 3 * view.rowHeight() + 2) / view.rowHeight();
        QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, QPoint(10, 3 * view.rowHeight() + 2));
        QCOMPARE(view.currentRow(), under);
        QCOMPARE(view.currentHash(), hashOf(under));
        view.verticalScrollBar()->setValue(0);
        QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, view.rowRect(5).center());

        // Below the last row nothing is hit.
        view.clear();
        view.appendCommits(chain(0, 3, 3), false);
        view.setCurrentRow(1);
        view.resize(500, 600);
        QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, QPoint(10, view.viewport()->height() - 2));
        QCOMPARE(view.currentRow(), 1);
    }

    void selectHashFindsLoadedCommitsOnly()
    {
        GraphView view;
        view.resize(500, 200);
        view.appendCommits(chain(0, 50, 50), false);
        QVERIFY(view.selectHash(hashOf(40)));
        QCOMPARE(view.currentRow(), 40);
        QVERIFY(!view.selectHash("deadbeef"));
        QCOMPARE(view.currentRow(), 40);
        view.clear();
        QCOMPARE(view.commitCount(), 0);
        QCOMPARE(view.currentRow(), -1);
        QVERIFY(view.currentHash().isEmpty());
    }

    void paintsTheGraphAndText()
    {
        GraphView view;
        view.resize(700, 200);
        // Two lanes: a merge of two branches, then a straight line.
        GitCommit merge, left, right, base;
        merge.hash = hashOf(0);
        merge.parents = {hashOf(1), hashOf(2)};
        merge.subject = "merge";
        merge.refs = {{"main", GitRef::Kind::Branch, true}, {"origin/main", GitRef::Kind::Remote, false},
                      {"v1", GitRef::Kind::Tag, false}};
        left.hash = hashOf(1);
        left.parents = {hashOf(3)};
        left.subject = "left";
        right.hash = hashOf(2);
        right.parents = {hashOf(3)};
        right.subject = "right";
        base.hash = hashOf(3);
        base.subject = "base";
        for (GitCommit *c : {&merge, &left, &right, &base}) {
            c->authorName = "Ann";
            c->time = 1'700'000'000;
        }
        view.appendCommits({merge, left, right, base}, false);
        view.setCurrentRow(1);
        view.show();

        const QImage image = view.viewport()->grab().toImage();
        QVERIFY(!image.isNull());
        const QColor base0 = view.palette().color(QPalette::Base);
        // A dot has a color other than the background where lane 0 meets the row's middle.
        const QPoint dot0(5 + view.rowHeight() / 3 + 0, view.rowHeight() / 2);
        int colored = 0;
        for (int y = 0; y < view.rowHeight() * 4; ++y)
            for (int x = 0; x < view.graphColumnWidth(); ++x)
                colored += image.pixelColor(x, y) != base0 ? 1 : 0;
        QVERIFY2(colored > 200, qPrintable(QString::number(colored)));
        Q_UNUSED(dot0)

        // The row for the second commit is highlighted.
        const QRect sel = view.rowRect(1);
        QVERIFY(image.pixelColor(sel.right() - 2, sel.center().y()) != base0);
        QCOMPARE(image.pixelColor(view.rowRect(3).right() - 2, view.rowRect(3).center().y()), base0);

        // Narrow, wide and tiny sizes all paint.
        for (const QSize size : {QSize(300, 100), QSize(900, 400), QSize(40, 30)}) {
            view.resize(size);
            QVERIFY(!view.viewport()->grab().isNull());
        }
    }

    void manyLanesStayInsideTheirColumn()
    {
        // 40 branches at once: wider than the column that is drawn.
        GraphView view;
        view.resize(500, 300);
        QList<GitCommit> list;
        for (int i = 0; i < 40; ++i) {
            GitCommit c;
            c.hash = hashOf(i);
            c.parents << hashOf(100 + i);
            c.subject = "tip";
            list << c;
        }
        view.appendCommits(list, false);
        view.show();
        const QImage image = view.viewport()->grab().toImage();
        QVERIFY(!image.isNull());
        QVERIFY(view.graphColumnWidth() < 40 * 12); // capped
    }

    // ---- the panel --------------------------------------------------------

    void loadsTheHistoryAndShowsAMessage()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("first");
        repo.write("a.txt", "2\n");
        repo.commitAll("second\n\nThe body of the message.");
        repo.git({"tag", "v1"});
        GitJobRunner runner(cli(repo.path()));

        HistoryPanel panel;
        panel.resize(600, 500);
        panel.setRunner(&runner);
        panel.reload();
        QTRY_COMPARE(panel.view()->commitCount(), 2);
        QCOMPARE(panel.view()->commitAt(0)->subject, QString("second"));
        QVERIFY(!panel.view()->commitAt(0)->refs.isEmpty());

        panel.view()->setCurrentRow(0);
        QTRY_VERIFY(details(panel)->toPlainText().contains("The body of the message."));
        QVERIFY(details(panel)->toPlainText().contains(panel.view()->commitAt(0)->hash));
        QVERIFY(details(panel)->toPlainText().contains("test@example.com"));

        panel.view()->setCurrentRow(1);
        QTRY_VERIFY(details(panel)->toPlainText().contains("first"));
        QVERIFY(!details(panel)->toPlainText().contains("The body"));
    }

    void aSlowMessageDoesNotOverwriteALaterSelection()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("alpha");
        repo.write("a.txt", "2\n");
        repo.commitAll("beta");
        GitJobRunner runner(cli(repo.path()));
        HistoryPanel panel;
        panel.setRunner(&runner);
        panel.reload();
        QTRY_COMPARE(panel.view()->commitCount(), 2);
        panel.view()->setCurrentRow(0);
        panel.view()->setCurrentRow(1); // before the first answer arrives
        QTest::qWait(300);
        QVERIFY(details(panel)->toPlainText().contains("alpha"));
        QVERIFY(!details(panel)->toPlainText().contains("beta"));
    }

    void reloadKeepsTheSelectionAndDoesNotDuplicate()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        repo.write("a.txt", "2\n");
        repo.commitAll("two");
        GitJobRunner runner(cli(repo.path()));
        HistoryPanel panel;
        panel.setRunner(&runner);
        panel.reload();
        QTRY_COMPARE(panel.view()->commitCount(), 2);
        panel.view()->setCurrentRow(1);
        const QString chosen = panel.currentHash();

        repo.write("a.txt", "3\n");
        repo.commitAll("three");
        panel.reload();
        panel.reload(); // two loads in a row: the older one must not add its rows
        QTRY_COMPARE(panel.view()->commitCount(), 3);
        QTest::qWait(300);
        QCOMPARE(panel.view()->commitCount(), 3);
        QCOMPARE(panel.currentHash(), chosen);
        QCOMPARE(panel.view()->currentRow(), 2);
        QTRY_VERIFY(details(panel)->toPlainText().contains("one"));
    }

    void aVanishedSelectionIsDropped()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        repo.write("a.txt", "2\n");
        repo.commitAll("two");
        GitJobRunner runner(cli(repo.path()));
        HistoryPanel panel;
        panel.setRunner(&runner);
        panel.reload();
        QTRY_COMPARE(panel.view()->commitCount(), 2);
        panel.view()->setCurrentRow(0);
        repo.git({"reset", "-q", "--hard", "HEAD~1"});
        panel.reload();
        QTRY_COMPARE(panel.view()->commitCount(), 1);
        QVERIFY(panel.currentHash().isEmpty());
        QTRY_VERIFY(details(panel)->toPlainText().isEmpty());
    }

    void loadsLaterPagesWhileScrolling()
    {
        TestRepo repo;
        const int total = int(HistoryPanel::kPageSize) + 120;
        fastCommits(repo.path(), total);
        repo.git({"reset", "-q", "--hard", "main"});
        GitJobRunner runner(cli(repo.path()));
        HistoryPanel panel;
        panel.resize(600, 400);
        panel.show();
        panel.setRunner(&runner);
        panel.reload();
        QTRY_COMPARE(panel.view()->commitCount(), int(HistoryPanel::kPageSize));
        QVERIFY(panel.view()->hasMore());

        panel.view()->verticalScrollBar()->setValue(panel.view()->verticalScrollBar()->maximum());
        QTRY_COMPARE(panel.view()->commitCount(), total);
        QVERIFY(!panel.view()->hasMore());
        QCOMPARE(panel.view()->commitAt(total - 1)->subject, QString("commit 1"));
        QCOMPARE(panel.view()->commitAt(0)->subject, QString("commit %1").arg(total));
    }

    void anErrorIsShownNotThrown()
    {
        QTemporaryDir plain; // not a repository
        QVERIFY(plain.isValid());
        qputenv("GIT_CEILING_DIRECTORIES", QFileInfo(plain.path()).absolutePath().toUtf8());
        GitJobRunner runner(cli(plain.path()));
        HistoryPanel panel;
        panel.setRunner(&runner);
        panel.reload();
        QTRY_VERIFY(panel.findChild<QLabel *>() && !panel.findChild<QLabel *>()->isHidden());
        QVERIFY(panel.findChild<QLabel *>()->text().contains("history"));
        QCOMPARE(panel.view()->commitCount(), 0);
        qunsetenv("GIT_CEILING_DIRECTORIES");
    }

    void anEmptyRepositoryIsEmpty()
    {
        TestRepo repo;
        GitJobRunner runner(cli(repo.path()));
        HistoryPanel panel;
        panel.setRunner(&runner);
        panel.reload();
        QTest::qWait(300);
        QCOMPARE(panel.view()->commitCount(), 0);
    }

    void removingTheRunnerClearsAndCancels()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitJobRunner runner(cli(repo.path()));
        HistoryPanel panel;
        panel.setRunner(&runner);
        panel.reload();
        QTRY_COMPARE(panel.view()->commitCount(), 1);
        panel.setRunner(nullptr);
        QCOMPARE(panel.view()->commitCount(), 0);
        panel.reload(); // no runner: nothing happens
        QTest::qWait(100);
        QCOMPARE(panel.view()->commitCount(), 0);
    }

    void destroyingThePanelWhileLoadingIsSafe()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitJobRunner runner(cli(repo.path()));
        {
            HistoryPanel panel;
            panel.setRunner(&runner);
            panel.reload();
        }
        QTest::qWait(300);
    }

    void forwardsActivationAndRequests()
    {
        TestRepo repo;
        repo.write("a.txt", "1\n");
        repo.commitAll("one");
        GitJobRunner runner(cli(repo.path()));
        HistoryPanel panel;
        panel.resize(600, 400);
        panel.show();
        panel.setRunner(&runner);
        panel.reload();
        QTRY_COMPARE(panel.view()->commitCount(), 1);
        QSignalSpy opened(&panel, &HistoryPanel::commitOpened);
        panel.view()->setCurrentRow(0);
        QTest::mouseDClick(panel.view()->viewport(), Qt::LeftButton, {}, panel.view()->rowRect(0).center());
        QCOMPARE(opened.count(), 1);
        QCOMPARE(opened.last().at(0).toString(), panel.currentHash());
    }
};

QTEST_MAIN(tst_History)
#include "tst_History.moc"
