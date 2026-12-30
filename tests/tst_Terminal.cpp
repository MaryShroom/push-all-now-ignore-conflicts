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
        QVERIFY2(text.contains(" 1\n2\n3\n4\n"), qPrintable(text.left(200)));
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
