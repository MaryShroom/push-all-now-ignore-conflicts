#include "Shells.h"
#include "TerminalPanel.h"
#include "TerminalView.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QMenu>
#include <QSettings>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QElapsedTimer>
#include <QUrl>
#include <QtTest>

using term::ShellInfo;

namespace {
QByteArray key(int k, Qt::KeyboardModifiers m = {}, const QString &text = {}, bool app = false, bool keypad = false)
{
    return TerminalView::encodeKey(k, m, text, app, keypad);
}
QString canon(const QString &p)
{
    QString q = p;
    q.replace("/usr/bin/", "/bin/");
    return q;
}
bool all(const QString &) { return true; }
// Starts a shell in `dir` and waits until it is really there and has drawn its prompt, so
// that neither a late chdir nor late prompt output disturbs what a test feeds the screen.
bool startAndSettle(TerminalView &v, const QString &dir)
{
    if (!v.start("/bin/sh", dir))
        return false;
    const QString want = QFileInfo(dir).canonicalFilePath();
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 10000) {
        const bool there = QFileInfo(v.currentDirectory()).canonicalFilePath() == want;
        const bool prompt = v.screen().cell(0, 0).ch != U' ';
        if (there && prompt)
            return true;
        QTest::qWait(10);
    }
    return false;
}

// Records what the viewport is asked to paint.
class PaintSpy : public QObject
{
public:
    QRegion painted;
    bool eventFilter(QObject *, QEvent *e) override
    {
        if (e->type() == QEvent::Paint)
            painted += static_cast<QPaintEvent *>(e)->region();
        return false;
    }
};

QString everything(TerminalView &v)
{
    v.selectAll();
    return v.selectedText();
}
} // namespace

class tst_Terminal : public QObject
{
    Q_OBJECT

    QTemporaryDir m_config;

private slots:
    void initTestCase()
    {
        QVERIFY(m_config.isValid());
        qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
        qputenv("XDG_DATA_HOME", m_config.path().toUtf8());
    }
    void init() { QSettings("PANIC", "panic").remove("terminal"); }

    // ---- keys
    void plainKeys()
    {
        QCOMPARE(key(Qt::Key_A, {}, "a"), QByteArray("a"));
        QCOMPARE(key(Qt::Key_Return), QByteArray("\r"));
        QCOMPARE(key(Qt::Key_Enter, Qt::KeypadModifier), QByteArray("\r"));
        QCOMPARE(key(Qt::Key_Tab), QByteArray("\t"));
        QCOMPARE(key(Qt::Key_Backtab, Qt::ShiftModifier), QByteArray("\x1b[Z"));
        QCOMPARE(key(Qt::Key_Backspace), QByteArray("\x7f"));
        QCOMPARE(key(Qt::Key_Escape), QByteArray("\x1b"));
        QCOMPARE(key(0x20ac, {}, QString(QChar(0x20ac))), QByteArray("\xe2\x82\xac"));
    }
    void arrowsAndNavigation()
    {
        QCOMPARE(key(Qt::Key_Up), QByteArray("\x1b[A"));
        QCOMPARE(key(Qt::Key_Up, {}, {}, true), QByteArray("\x1bOA"));
        QCOMPARE(key(Qt::Key_Left, Qt::ControlModifier), QByteArray("\x1b[1;5D"));
        QCOMPARE(key(Qt::Key_Right, Qt::ShiftModifier | Qt::AltModifier), QByteArray("\x1b[1;4C"));
        QCOMPARE(key(Qt::Key_Home), QByteArray("\x1b[H"));
        QCOMPARE(key(Qt::Key_End), QByteArray("\x1b[F"));
        QCOMPARE(key(Qt::Key_Delete), QByteArray("\x1b[3~"));
        QCOMPARE(key(Qt::Key_Insert), QByteArray("\x1b[2~"));
        QCOMPARE(key(Qt::Key_PageUp), QByteArray("\x1b[5~"));
        QCOMPARE(key(Qt::Key_PageDown, Qt::ControlModifier), QByteArray("\x1b[6;5~"));
    }
    void functionKeys()
    {
        QCOMPARE(key(Qt::Key_F1), QByteArray("\x1bOP"));
        QCOMPARE(key(Qt::Key_F5), QByteArray("\x1b[15~"));
        QCOMPARE(key(Qt::Key_F12), QByteArray("\x1b[24~"));
    }
    void controlAndAlt()
    {
        QCOMPARE(key(Qt::Key_C, Qt::ControlModifier, "\x03"), QByteArray("\x03"));
        QCOMPARE(key(Qt::Key_D, Qt::ControlModifier, "\x04"), QByteArray("\x04"));
        QCOMPARE(key(Qt::Key_Space, Qt::ControlModifier, " "), QByteArray(1, '\0'));
        QCOMPARE(key(Qt::Key_BracketLeft, Qt::ControlModifier, "\x1b"), QByteArray("\x1b"));
        QCOMPARE(key(Qt::Key_B, Qt::AltModifier, "b"), QByteArray("\x1b" "b"));
        QCOMPARE(key(Qt::Key_Backspace, Qt::ControlModifier), QByteArray("\x08"));
    }

    // ---- mouse
    void mouseReports()
    {
        QCOMPARE(TerminalView::encodeMouse(0, false, false, {}, 0, 0, true), QByteArray("\x1b[<0;1;1M"));
        QCOMPARE(TerminalView::encodeMouse(0, true, false, {}, 9, 4, true), QByteArray("\x1b[<0;10;5m"));
        QCOMPARE(TerminalView::encodeMouse(64, false, false, {}, 2, 3, true), QByteArray("\x1b[<64;3;4M"));
        QCOMPARE(TerminalView::encodeMouse(0, false, true, Qt::ShiftModifier, 1, 1, true), QByteArray("\x1b[<36;2;2M"));
        QCOMPARE(TerminalView::encodeMouse(0, false, false, {}, 0, 0, false), QByteArray("\x1b[M !!"));
        QCOMPARE(TerminalView::encodeMouse(0, true, false, {}, 0, 0, false), QByteArray("\x1b[M#!!"));
        QVERIFY(TerminalView::encodeMouse(0, false, false, {}, 300, 1, false).isEmpty()); // out of the X10 range
    }

    // ---- shells
    void parseShellsSkipsNonShells()
    {
        const QString text = "# comment\n/bin/sh\n/bin/bash\n/usr/bin/bash\nrelative\n/usr/sbin/nologin\n/bin/false\n"
                             "/usr/bin/tmux\n/usr/bin/systemd-home-fallback-shell\n\n/usr/bin/fish\n/missing/zsh\n";
        const auto shells = term::parseShells(
            text, [](const QString &p) { return !p.contains("missing"); }, canon);
        QStringList names;
        for (const auto &s : shells)
            names << s.name;
        QCOMPARE(names, QStringList({"sh", "bash", "fish"}));
        QCOMPARE(shells[1].path, QString("/bin/bash"));
    }
    void parseShellsDisambiguates()
    {
        const auto shells = term::parseShells("/bin/bash\n/usr/local/bin/bash\n", all, [](const QString &p) { return p; });
        QCOMPARE(shells.size(), 2);
        QVERIFY(shells[0].name.contains("/bin/bash"));
        QVERIFY(shells[1].name.contains("/usr/local/bin/bash"));
        QVERIFY(shells[0].name != shells[1].name);
    }
    void chooseShellOrder()
    {
        const QList<ShellInfo> shells{{"/bin/sh", "sh"}, {"/bin/bash", "bash"}, {"/usr/bin/fish", "fish"}};
        auto id = [](const QString &p) { return p; };
        QCOMPARE(term::chooseShell(shells, "/usr/bin/fish", "/bin/bash", id), QString("/usr/bin/fish"));
        QCOMPARE(term::chooseShell(shells, "/gone/zsh", "/bin/bash", id), QString("/bin/bash"));
        QCOMPARE(term::chooseShell(shells, "", "/gone/zsh", id), QString("/bin/sh"));
        QCOMPARE(term::chooseShell({}, "", "", id), QString("/bin/sh"));
    }
    void installedShellsAreReal()
    {
        const auto shells = term::installedShells();
        QVERIFY(!shells.isEmpty());
        for (const auto &s : shells)
            QVERIFY2(QFileInfo(s.path).isExecutable(), qPrintable(s.path));
    }

    // ---- the view, with a real shell
    void viewRunsAShell()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        QString err;
        QVERIFY2(v.start("/bin/sh", QDir::tempPath(), &err), qPrintable(err));
        v.sendText("echo marker$((20+22))\n");
        QTRY_VERIFY2_WITH_TIMEOUT(everything(v).contains("marker42"), qPrintable(everything(v)), 10000);
    }
    void exitShowsNoticeAndEnterCloses()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        QVERIFY(v.start("/bin/sh", QDir::tempPath()));
        QSignalSpy closed(&v, &TerminalView::closeRequested);
        QSignalSpy finished(&v, &TerminalView::finished);
        v.sendText("exit 7\n");
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QCOMPARE(finished.first().first().toInt(), 7);
        QVERIFY(v.isFinished());
        v.selectAll();
        QVERIFY(v.selectedText().contains("exited with code 7"));
        QTest::keyClick(&v, Qt::Key_Enter);
        QCOMPARE(closed.count(), 1);
    }
    void typingGoesToTheShell()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        QVERIFY(v.start("/bin/sh", QDir::tempPath()));
        v.setFocus();
        QTest::keyClicks(&v, "echo r$((6*7))");
        QTest::keyClick(&v, Qt::Key_Return);
        QTRY_VERIFY2_WITH_TIMEOUT(everything(v).contains("r42"), qPrintable(everything(v)), 10000);
    }
    void scrollbackAndScrollBar()
    {
        TerminalView v;
        v.resize(640, 200);
        v.show();
        QVERIFY(v.start("/bin/sh", QDir::tempPath()));
        v.sendText("seq 1 300\n");
        QTRY_VERIFY_WITH_TIMEOUT(v.screen().scrollbackSize() > 200, 10000);
        QVERIFY(v.verticalScrollBar()->maximum() > 200);
        QCOMPARE(v.verticalScrollBar()->value(), v.verticalScrollBar()->maximum()); // follows the output
        v.verticalScrollBar()->setValue(0);
        v.selectAll();
        const QString text = v.selectedText();
        QVERIFY2(text.contains("\n1\n2\n3\n4\n") || text.contains(" 1\n2\n3\n4\n"), qPrintable(text.left(200)));
        QVERIFY(text.contains("\n300\n"));
        v.clearScrollback();
        QCOMPARE(v.screen().scrollbackSize(), size_t(0));
    }
    void selectionText()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        v.feed("hello world\r\nsecond   \r\n");
        const size_t top = v.screen().scrollbackSize();
        v.setSelection(top, 6, top, 10);
        QCOMPARE(v.selectedText(), QString("world"));
        v.setSelection(top, 0, top + 1, 5);
        QCOMPARE(v.selectedText(), QString("hello world\nsecond"));
        v.clearSelection();
        QVERIFY(!v.hasSelection());
    }
    void copyAndPaste()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        v.feed("copyme");
        v.setSelection(v.screen().scrollbackSize(), 0, v.screen().scrollbackSize(), 5);
        v.copy();
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("copyme"));
    }
    void pasteIsBracketedOnlyWhenAsked()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        QVERIFY(v.start("/bin/sh", QDir::tempPath()));
        // a program that reports what it receives: cat with echo of control chars shows them as ^[
        v.sendText("stty -echo -icanon; cat -v\n");
        QTest::qWait(300);
        v.feed("\x1b[?2004h");
        v.sendText("a\nb", true); // Enter is a CR, which the tty turns into a line feed
        QTRY_VERIFY2_WITH_TIMEOUT(everything(v).contains("^[[200~a\nb^[[201~"), qPrintable(everything(v)), 10000);
        v.feed("\x1b[?2004l");
        v.sendText("c\nd", true);
        QTRY_VERIFY2_WITH_TIMEOUT(everything(v).contains("c\nd"), qPrintable(everything(v)), 10000);
    }
    void pasteCannotEndTheBracketEarly()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        QVERIFY(v.start("/bin/sh", QDir::tempPath()));
        v.sendText("stty -echo -icanon; cat -v\n");
        QTest::qWait(300);
        v.feed("\x1b[?2004h");
        v.sendText(QString("x\x1b[201~rm -rf y"), true);
        QTRY_VERIFY2_WITH_TIMEOUT(everything(v).contains("^[[200~xrm -rf y^[[201~"), qPrintable(everything(v)), 10000);
    }
    void movingTheCursorRepaintsOnlyWhatChanged()
    {
        TerminalView v;
        v.resize(600, 400);
        v.setCursorBlink(false);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        QByteArray text = "\x1b[2J\x1b[H";
        for (int i = 0; i < 10; ++i)
            text += "some line of text number " + QByteArray::number(i) + "\r\n";
        text += "prompt$ abc";
        v.feed(text);
        QTest::qWait(50); // painted once in full
        PaintSpy spy;
        v.viewport()->installEventFilter(&spy);
        v.feed("\x1b[D");
        QTRY_VERIFY(!spy.painted.isEmpty());
        QTest::qWait(50);
        const int cellH = v.cellSize().height();
        QVERIFY2(spy.painted.boundingRect().height() <= cellH, qPrintable(QString::number(spy.painted.boundingRect().height())));
        QVERIFY(spy.painted.boundingRect().width() <= 3 * v.cellSize().width());
        // and the picture is what a full paint would give
        TerminalView fresh;
        fresh.resize(600, 400);
        fresh.setCursorBlink(false);
        fresh.show();
        QVERIFY(QTest::qWaitForWindowExposed(&fresh));
        fresh.feed(text + "\x1b[D");
        QTest::qWait(50);
        QCOMPARE(v.viewport()->grab().toImage(), fresh.viewport()->grab().toImage());
        // a change in a row repaints that row
        spy.painted = QRegion();
        v.feed("X");
        QTest::qWait(50);
        QVERIFY(!spy.painted.isEmpty());
        QVERIFY(spy.painted.boundingRect().height() <= 2 * cellH);
        fresh.feed("X");
        QTest::qWait(50);
        QCOMPARE(v.viewport()->grab().toImage(), fresh.viewport()->grab().toImage());
    }
    void coloursArePainted()
    {
        TerminalView v;
        v.resize(400, 200);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        v.feed("\x1b[2J\x1b[H\x1b[48;2;255;0;0m \x1b[0m");
        const QPoint p = v.pointForCell(0, 0);
        QTRY_VERIFY(([&] {
            const QImage img = v.viewport()->grab().toImage();
            const QPoint q = p + QPoint(1, v.cellSize().height() / 2);
            return img.pixelColor(q) == QColor(255, 0, 0);
        })());
    }
    void titleSignal()
    {
        TerminalView v;
        QSignalSpy spy(&v, &TerminalView::titleChanged);
        v.feed("\x1b]0;my title\x07");
        QCOMPARE(v.title(), QString("my title"));
        QVERIFY(spy.count() >= 1);
    }
    void startFailureReportsAnError()
    {
        TerminalView v;
        QString err;
        const bool ok = v.start("/nonexistent/shell", QDir::tempPath(), &err);
        if (!ok)
            QVERIFY(!err.isEmpty());
    }

    // ---- links
    void urlsAreFoundAndTrimmed()
    {
        TerminalView v;
        v.screen().resize(60, 4);
        v.feed("see https://example.com/a?b=1, or (https://x.org/p_(q)). Done.");
        auto at = [&](int col) { return v.linkAt(v.screen().scrollbackSize(), col); };
        QVERIFY(!at(0).valid); // "see"
        const auto first = at(10);
        QVERIFY(first.valid);
        QCOMPARE(first.target, QString("https://example.com/a?b=1")); // the comma is not part of it
        QCOMPARE(first.startCol, 4);
        QCOMPARE(first.endCol, 28);
        QVERIFY(!first.isFile);
        const auto second = at(40);
        QVERIFY(second.valid);
        QCOMPARE(second.target, QString("https://x.org/p_(q)")); // the balanced bracket stays, the unbalanced one goes
        QVERIFY(!at(58).valid);
    }
    void urlsWrappedOverRowsAreOneLink()
    {
        TerminalView v;
        v.screen().resize(20, 4);
        v.feed("go https://example.com/a/very/long/path now");
        const size_t top = v.screen().scrollbackSize();
        const auto l = v.linkAt(top + 1, 3);
        QVERIFY(l.valid);
        QCOMPARE(l.target, QString("https://example.com/a/very/long/path"));
        QCOMPARE(l.startLine, top);
        QCOMPARE(l.endLine, top + 1); // the link ends on the second row
        QCOMPARE(v.linkAt(top, 4), l); // the same from the first row
    }
    void otherSchemesAreNotLinks()
    {
        TerminalView v;
        v.screen().resize(60, 2);
        v.feed("javascript:alert(1) data:text/html,x ssh://host/x");
        const size_t top = v.screen().scrollbackSize();
        for (int c : {0, 10, 30, 40})
            QVERIFY(!v.linkAt(top, c).valid);
    }
    void hyperlinksFromProgramsAreFound()
    {
        TerminalView v;
        v.screen().resize(40, 2);
        v.feed("\x1b]8;;https://example.com/docs\x07the docs\x1b]8;;\x07 and more");
        const size_t top = v.screen().scrollbackSize();
        const auto l = v.linkAt(top, 5);
        QVERIFY(l.valid);
        QCOMPARE(l.target, QString("https://example.com/docs"));
        QCOMPARE(l.startCol, 0);
        QCOMPARE(l.endCol, 7);
        QVERIFY(!v.linkAt(top, 10).valid);
        v.feed("\r\n\x1b]8;;javascript:alert(1)\x07" "bad\x1b]8;;\x07");
        QVERIFY(!v.linkAt(top + 1, 1).valid);
        v.feed("\r\n\x1b]8;;file:///nonexistent/file.txt\x07gone\x1b]8;;\x07");
        QVERIFY(!v.linkAt(top + 2, 1).valid);
    }
    void filesWithLineAndColumnAreFound()
    {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.path() + "/src"));
        { QFile f(dir.path() + "/src/a.cpp"); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        { QFile f(dir.path() + "/README.md"); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        TerminalView v;
        v.resize(800, 300);
        v.show();
        QVERIFY(startAndSettle(v, dir.path()));
        v.screen().resize(80, 6);
        v.feed("\x1b[2J\x1b[Hsrc/a.cpp:12:5: error: x\r\nsee README.md and nothere.cpp:3 and main\r\n");
        const size_t top = v.screen().scrollbackSize();
        const auto a = v.linkAt(top, 3);
        QVERIFY(a.valid);
        QVERIFY(a.isFile);
        QCOMPARE(QFileInfo(a.target).canonicalFilePath(), QFileInfo(dir.path() + "/src/a.cpp").canonicalFilePath());
        QCOMPARE(a.line, 11);
        QCOMPARE(a.column, 4);
        QCOMPARE(a.endCol, 13); // "src/a.cpp:12:5" is 14 cells
        const auto readme = v.linkAt(top + 1, 6);
        QVERIFY(readme.valid);
        QCOMPARE(readme.line, 0);
        QVERIFY(!v.linkAt(top + 1, 21).valid); // a file that does not exist
        QVERIFY(!v.linkAt(top + 1, 40).valid); // "main": a word
    }
    void relativeFilesFollowTheShellsDirectory()
    {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.path() + "/sub"));
        { QFile f(dir.path() + "/sub/b.txt"); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        TerminalView v;
        v.resize(800, 300);
        v.show();
        QVERIFY(startAndSettle(v, dir.path()));
        v.sendText("cd sub\n");
        QTRY_VERIFY_WITH_TIMEOUT(v.currentDirectory().endsWith("/sub"), 10000);
        v.screen().resize(80, 6);
        v.feed("\x1b[2J\x1b[Hb.txt");
        const auto l = v.linkAt(v.screen().scrollbackSize(), 1);
        QVERIFY(l.valid);
        QVERIFY(l.target.endsWith("/sub/b.txt"));
    }
    void ctrlClickOpensAndPlainClickDoesNot()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        v.feed("go https://example.com/x now");
        QSignalSpy urls(&v, &TerminalView::urlRequested);
        const QPoint inside = v.pointForCell(0, 8) + QPoint(2, 2);
        const QPoint outside = v.pointForCell(0, 1) + QPoint(2, 2);
        QTest::mouseClick(v.viewport(), Qt::LeftButton, Qt::NoModifier, inside);
        QCOMPARE(urls.count(), 0);
        QTest::mouseClick(v.viewport(), Qt::LeftButton, Qt::ControlModifier, outside);
        QCOMPARE(urls.count(), 0);
        QTest::mouseClick(v.viewport(), Qt::LeftButton, Qt::ControlModifier, inside);
        QCOMPARE(urls.count(), 1);
        QCOMPARE(urls.first().first().toUrl(), QUrl("https://example.com/x"));
        // pressed on it, released somewhere else: not a click on the link
        QTest::mousePress(v.viewport(), Qt::LeftButton, Qt::ControlModifier, inside);
        QTest::mouseRelease(v.viewport(), Qt::LeftButton, Qt::ControlModifier, outside);
        QCOMPARE(urls.count(), 1);
    }
    void ctrlClickOnAFileSaysWhere()
    {
        QTemporaryDir dir;
        { QFile f(dir.path() + "/a.cpp"); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }
        TerminalView v;
        v.resize(640, 300);
        v.show();
        QVERIFY(startAndSettle(v, dir.path()));
        v.feed("\x1b[2J\x1b[Ha.cpp:7:3");
        QSignalSpy files(&v, &TerminalView::fileRequested);
        QTest::mouseClick(v.viewport(), Qt::LeftButton, Qt::ControlModifier, v.pointForCell(0, 2) + QPoint(2, 2));
        QCOMPARE(files.count(), 1);
        QVERIFY(files.first().at(0).toString().endsWith("/a.cpp"));
        QCOMPARE(files.first().at(1).toInt(), 6);
        QCOMPARE(files.first().at(2).toInt(), 2);
    }
    void programsUsingTheMouseKeepCtrlClick()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        v.feed("go https://example.com/x now\x1b[?1000h");
        QSignalSpy urls(&v, &TerminalView::urlRequested);
        const QPoint inside = v.pointForCell(0, 8) + QPoint(2, 2);
        QTest::mouseClick(v.viewport(), Qt::LeftButton, Qt::ControlModifier, inside);
        QCOMPARE(urls.count(), 0); // reported to the program
        QTest::mouseClick(v.viewport(), Qt::LeftButton, Qt::ControlModifier | Qt::ShiftModifier, inside);
        QCOMPARE(urls.count(), 1); // Shift gives the mouse back
    }
    void hoverWithCtrlShowsAHand()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        v.feed("go https://example.com/x now");
        const QPoint inside = v.pointForCell(0, 8) + QPoint(2, 2);
        auto move = [&](const QPoint &p, Qt::KeyboardModifiers m) {
            QMouseEvent e(QEvent::MouseMove, p, v.viewport()->mapToGlobal(p), Qt::NoButton, Qt::NoButton, m);
            QApplication::sendEvent(v.viewport(), &e);
        };
        move(inside, Qt::NoModifier);
        QCOMPARE(int(v.viewport()->cursor().shape()), int(Qt::IBeamCursor));
        move(inside, Qt::ControlModifier);
        QCOMPARE(int(v.viewport()->cursor().shape()), int(Qt::PointingHandCursor));
        QVERIFY(v.viewport()->toolTip().contains("https://example.com/x"));
        move(v.pointForCell(0, 1), Qt::ControlModifier);
        QCOMPARE(int(v.viewport()->cursor().shape()), int(Qt::IBeamCursor));
        QVERIFY(v.viewport()->toolTip().isEmpty());
    }
    void noHandWhileAProgramOwnsTheMouse()
    {
        TerminalView v;
        v.resize(640, 300);
        v.show();
        v.feed("go https://example.com/x now\x1b[?1000h");
        const QPoint inside = v.pointForCell(0, 8) + QPoint(2, 2);
        QMouseEvent e(QEvent::MouseMove, inside, v.viewport()->mapToGlobal(inside), Qt::NoButton, Qt::NoButton,
                      Qt::ControlModifier);
        QApplication::sendEvent(v.viewport(), &e);
        QVERIFY(int(v.viewport()->cursor().shape()) != int(Qt::PointingHandCursor));
        QVERIFY(v.viewport()->toolTip().isEmpty());
    }
    void hoveredLinkIsUnderlinedInTheLinkColour()
    {
        TerminalView v;
        v.resize(400, 120);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        v.feed("\x1b[2J\x1b[Hhttps://example.com/x");
        const QPoint cell = v.pointForCell(0, 3);
        const QPoint underline = cell + QPoint(v.cellSize().width() / 2, v.cellSize().height() - 2);
        QCOMPARE(v.viewport()->grab().toImage().pixelColor(underline), v.palette().color(QPalette::Base));
        QMouseEvent e(QEvent::MouseMove, cell + QPoint(2, 2), v.viewport()->mapToGlobal(cell + QPoint(2, 2)), Qt::NoButton,
                      Qt::NoButton, Qt::ControlModifier);
        QApplication::sendEvent(v.viewport(), &e);
        QCOMPARE(v.viewport()->grab().toImage().pixelColor(underline), v.palette().color(QPalette::Link));
    }

    // ---- OSC 52
    void programsCanSetTheClipboard()
    {
        TerminalView v;
        QGuiApplication::clipboard()->setText("before");
        v.feed("\x1b]52;c;aGVsbG8=\x07");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("hello"));
        v.feed("\x1b]52;c;aMOpbGxv\x07");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString::fromUtf8("h\xc3\xa9llo"));
        v.feed("\x1b]52;;aGk=\x07"); // no target named: the clipboard
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("hi"));
        v.feed("\x1b]52;c;aMOpbGxv\x07");
        if (QGuiApplication::clipboard()->supportsSelection()) {
            v.feed("\x1b]52;p;cGFzdGU=\x07"); // the selection only
            QCOMPARE(QGuiApplication::clipboard()->text(QClipboard::Selection), QString("paste"));
            QCOMPARE(QGuiApplication::clipboard()->text(), QString::fromUtf8("h\xc3\xa9llo"));
        }
    }
    void clipboardWritesCanBeRefused()
    {
        {
            TerminalView v;
            QVERIFY(v.allowClipboardWrite());
            v.setAllowClipboardWrite(false);
            QGuiApplication::clipboard()->setText("mine");
            v.feed("\x1b]52;c;aGVsbG8=\x07");
            QCOMPARE(QGuiApplication::clipboard()->text(), QString("mine"));
        }
        TerminalView other; // the choice is shared and kept
        QVERIFY(!other.allowClipboardWrite());
        other.setAllowClipboardWrite(true);
        other.feed("\x1b]52;c;aGVsbG8=\x07");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("hello"));
    }

    // ---- cursor blink
    void blinkRunsWhileFocusedAndStopsByItself()
    {
        TerminalView v;
        v.resize(400, 200);
        v.show();
        QVERIFY(QTest::qWaitForWindowActive(&v));
        v.setBlinkTiming(15, 6);
        v.setCursorBlink(true);
        v.setFocus();
        QTRY_VERIFY(v.hasFocus());
        QTRY_VERIFY(v.isBlinking());
        bool sawOff = false;
        for (int i = 0; i < 200 && v.isBlinking(); ++i) {
            sawOff = sawOff || !v.cursorShown();
            QTest::qWait(3);
        }
        QVERIFY(sawOff);
        QTRY_VERIFY(!v.isBlinking()); // no key, no output: it settles
        QVERIFY(v.cursorShown());     // and settles solid
    }
    void keysAndOutputStartTheBlinkAgain()
    {
        TerminalView v;
        v.resize(400, 200);
        v.show();
        QVERIFY(QTest::qWaitForWindowActive(&v));
        v.setBlinkTiming(10, 2);
        v.setCursorBlink(true);
        v.setFocus();
        QTRY_VERIFY(v.hasFocus());
        QTRY_VERIFY(!v.isBlinking());
        v.feed("x");
        QVERIFY(v.isBlinking());
        QTRY_VERIFY(!v.isBlinking());
        QTest::keyClick(&v, Qt::Key_Shift);
        QVERIFY(v.isBlinking());
    }
    void blinkCanBeTurnedOffAndStaysOff()
    {
        {
            TerminalView v;
            v.resize(400, 200);
            v.show();
            QVERIFY(QTest::qWaitForWindowActive(&v));
            v.setFocus();
            QTRY_VERIFY(v.hasFocus());
            v.setCursorBlink(false);
            QVERIFY(!v.isBlinking());
            QVERIFY(v.cursorShown());
            v.feed("x");
            QVERIFY(!v.isBlinking());
        }
        TerminalView other; // the choice is shared
        QVERIFY(!other.cursorBlink());
    }
    void unfocusedCursorDoesNotBlink()
    {
        TerminalView v;
        v.resize(400, 200);
        v.show();
        QVERIFY(QTest::qWaitForWindowActive(&v));
        v.setCursorBlink(true);
        v.feed("x");
        v.clearFocus();
        QVERIFY(!v.hasFocus());
        QVERIFY(!v.isBlinking());
        QVERIFY(v.cursorShown());
    }

    // ---- the panel
    void panelTabsAndShellMenu()
    {
        TerminalPanel panel;
        panel.resize(640, 300);
        panel.show();
        panel.setWorkingDirectory(QDir::tempPath());
        QCOMPARE(panel.count(), 0);
        QSignalSpy allClosed(&panel, &TerminalPanel::allClosed);

        TerminalView *a = panel.newTerminal("/bin/sh");
        QVERIFY(a);
        TerminalView *b = panel.newTerminal("/bin/sh");
        QVERIFY(b);
        QCOMPARE(panel.count(), 2);
        QCOMPARE(panel.current(), b);

        auto *tabs = panel.findChild<QTabWidget *>("terminalTabs");
        QVERIFY(tabs);
        QCOMPARE(tabs->count(), 2);
        QVERIFY(tabs->tabText(0).startsWith("sh"));

        b->feed("\x1b]0;hello\x07");
        QVERIFY(tabs->tabText(1).contains("hello"));

        auto *button = panel.findChild<QToolButton *>("newTerminalButton");
        QVERIFY(button);
        QVERIFY(button->menu());
        emit button->menu()->aboutToShow();
        const auto shells = term::installedShells();
        for (const auto &shell : shells) {
            QVERIFY(button->menu()->findChild<QAction *>("newShell:" + shell.path));
            QVERIFY(button->menu()->findChild<QAction *>("defaultShell:" + shell.path));
        }
        QAction *choose = button->menu()->findChild<QAction *>("defaultShell:" + shells.last().path);
        choose->trigger();
        QCOMPARE(panel.defaultShell(), shells.last().path);
        QAction *open = button->menu()->findChild<QAction *>("newShell:" + shells.first().path);
        open->trigger();
        QCOMPARE(panel.count(), 3);
        panel.closeTerminal(2);

        panel.closeTerminal(0);
        QCOMPARE(panel.count(), 1);
        QCOMPARE(allClosed.count(), 0);
        panel.closeTerminal(0);
        QCOMPARE(panel.count(), 0);
        QCOMPARE(allClosed.count(), 1);
    }
    void panelClosesWhenShellExitsAndEnterPressed()
    {
        TerminalPanel panel;
        panel.resize(640, 300);
        panel.show();
        panel.setWorkingDirectory(QDir::tempPath());
        QSignalSpy allClosed(&panel, &TerminalPanel::allClosed);
        TerminalView *v = panel.newTerminal("/bin/sh");
        QVERIFY(v);
        v->sendText("exit\n");
        QTRY_VERIFY_WITH_TIMEOUT(v->isFinished(), 10000);
        QCOMPARE(panel.count(), 1); // stays, with its note
        QTest::keyClick(v, Qt::Key_Return);
        QTRY_COMPARE(panel.count(), 0);
        QCOMPARE(allClosed.count(), 1);
    }
    void terminalsCanLeaveAndComeBack()
    {
        TerminalPanel panel;
        panel.resize(640, 300);
        panel.show();
        panel.setWorkingDirectory(QDir::tempPath());
        QSignalSpy allClosed(&panel, &TerminalPanel::allClosed);
        TerminalView *a = panel.newTerminal("/bin/sh");
        TerminalView *b = panel.newTerminal("/bin/sh");
        QVERIFY(a && b);
        QVERIFY(panel.release(a));
        QCOMPARE(panel.count(), 1);
        QVERIFY(!panel.release(a)); // not in it any more
        QVERIFY(!a->isFinished());   // and still running
        QCOMPARE(allClosed.count(), 0);
        QVERIFY(panel.release(b));
        QCOMPARE(allClosed.count(), 1);
        QCOMPARE(panel.count(), 0);
        panel.adopt(a);
        QCOMPARE(panel.count(), 1);
        QCOMPARE(panel.current(), a);
        a->sendText("echo back$((1+1))\n");
        QTRY_VERIFY_WITH_TIMEOUT(everything(*a).contains("back2"), 10000);
        delete b; // released terminals belong to whoever took them
        QCOMPARE(TerminalPanel::label(a).left(2), QString("sh"));
    }
    void panelPassesCtrlClicksOn()
    {
        TerminalPanel panel;
        panel.setWorkingDirectory(QDir::tempPath());
        TerminalView *v = panel.newTerminal("/bin/sh");
        QVERIFY(v);
        QSignalSpy urls(&panel, &TerminalPanel::urlRequested);
        QSignalSpy files(&panel, &TerminalPanel::fileRequested);
        emit v->urlRequested(QUrl("https://example.com"));
        emit v->fileRequested("/x", 1, 2);
        QCOMPARE(urls.count(), 1);
        QCOMPARE(files.count(), 1);
        QVERIFY(panel.release(v));
        emit v->urlRequested(QUrl("https://example.com")); // no longer the panel's
        QCOMPARE(urls.count(), 1);
        delete v;
    }
    void defaultShellIsSavedAndChosen()
    {
        TerminalPanel panel;
        panel.setWorkingDirectory(QDir::tempPath());
        const auto shells = term::installedShells();
        QVERIFY(!shells.isEmpty());
        panel.setDefaultShell(shells.last().path);
        QCOMPARE(panel.defaultShell(), shells.last().path);
        QCOMPARE(QSettings("PANIC", "panic").value("terminal/shell").toString(), shells.last().path);
        TerminalPanel other;
        QCOMPARE(other.defaultShell(), shells.last().path);
        QSettings("PANIC", "panic").setValue("terminal/shell", "/gone/zsh");
        TerminalPanel third;
        QVERIFY(QFileInfo(third.defaultShell()).isExecutable()); // a vanished choice falls back
    }
    void passThroughShortcutsAreNotTyped()
    {
        TerminalView v;
        v.setPassThroughShortcuts({QKeySequence(Qt::CTRL | Qt::Key_QuoteLeft)});
        QKeyEvent ev(QEvent::ShortcutOverride, Qt::Key_QuoteLeft, Qt::ControlModifier, "`");
        ev.ignore();
        QApplication::sendEvent(&v, &ev);
        QVERIFY(!ev.isAccepted());
        QKeyEvent other(QEvent::ShortcutOverride, Qt::Key_A, Qt::ControlModifier, "\x01");
        other.ignore();
        QApplication::sendEvent(&v, &other);
        QVERIFY(other.isAccepted());
    }
};

QTEST_MAIN(tst_Terminal)
#include "tst_Terminal.moc"
