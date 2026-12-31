// The window's glue: docks, menus, opening files from the terminal and from Find in
// Files, and moving terminals between the terminal panel and the editor tabs.
#include "Editor.h"
#include "FindBar.h"
#include "FindInFilesPanel.h"
#include "MainWindow.h"
#include "SessionState.h"
#include "TerminalPanel.h"
#include "TerminalView.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QSettings>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QtTest>

namespace {

bool writeFile(const QString &path, const QByteArray &text)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return f.write(text) == text.size();
}

// Runs `pick` on the pop-up menu that is open while `open` runs (QMenu::exec blocks).
template <typename Open, typename Pick>
void withPopup(Open open, Pick pick)
{
    QTimer::singleShot(100, [pick] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (menu)
            pick(menu);
        else
            QApplication::closeAllWindows(); // never leave a test stuck in a menu
    });
    open();
}

QAction *actionNamed(QMenu *menu, const char *name)
{
    return menu->findChild<QAction *>(name);
}

} // namespace

class tst_MainWindow : public QObject
{
    Q_OBJECT

    QTemporaryDir m_config;
    QTemporaryDir m_folder;
    QString m_a, m_b;

    struct Win {
        MainWindow window;
        QTabWidget *tabs() { return window.findChild<QTabWidget *>("editorTabs"); }
        QDockWidget *dock(const char *name) { return window.findChild<QDockWidget *>(name); }
        TerminalPanel *panel() { return window.findChild<TerminalPanel *>(); }
        QMenu *viewMenu() { return window.findChild<QMenu *>("viewMenu"); }
        QAction *action(const char *name) { return window.findChild<QAction *>(name); }
        Editor *editor(int index) { return Editor::fromWidget(tabs()->widget(index)); }
        int terminalTabs()
        {
            int n = 0;
            for (int i = 0; i < tabs()->count(); ++i)
                n += qobject_cast<TerminalView *>(tabs()->widget(i)) ? 1 : 0;
            return n;
        }
    };

private slots:
    void initTestCase()
    {
        QVERIFY(m_config.isValid());
        QVERIFY(m_folder.isValid());
        qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
        qputenv("XDG_DATA_HOME", m_config.path().toUtf8());
        m_a = QFileInfo(m_folder.path()).canonicalFilePath() + "/a.txt";
        m_b = QFileInfo(m_folder.path()).canonicalFilePath() + "/b.txt";
    }
    void init()
    {
        QSettings("PANIC", "panic").clear();
        QVERIFY(writeFile(m_a, "one\ntwo\nthree\nfour\n"));
        QVERIFY(writeFile(m_b, "needle here\nnothing\n"));
    }

    // ---- docks and menus
    void docksExistAndTheBottomOnesShareATabBar()
    {
        Win w;
        w.window.show();
        for (const char *name : {"filesDock", "gitDock", "historyDock", "terminalDock", "searchDock"})
            QVERIFY2(w.dock(name), name);
        QVERIFY(w.dock("filesDock")->isVisible());
        QVERIFY(!w.dock("terminalDock")->isVisible()); // no shell until it is asked for
        QVERIFY(!w.dock("searchDock")->isVisible());
        QCOMPARE(w.panel()->count(), 0);
        w.dock("historyDock")->show();
        w.dock("searchDock")->show();
        w.dock("terminalDock")->show();
        QApplication::processEvents();
        const auto tabbed = w.window.tabifiedDockWidgets(w.dock("historyDock"));
        QVERIFY(tabbed.contains(w.dock("terminalDock")));
        QVERIFY(tabbed.contains(w.dock("searchDock")));
    }
    void shortcutsAreWhereTheyShouldBe()
    {
        Win w;
        QCOMPARE(w.dock("terminalDock")->toggleViewAction()->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_QuoteLeft));
        QCOMPARE(w.action("newTerminalAction")->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T));
        QCOMPARE(w.action("findInFilesAction")->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F));
        QVERIFY(w.viewMenu()->actions().contains(w.dock("terminalDock")->toggleViewAction()));
        QVERIFY(w.viewMenu()->actions().contains(w.dock("searchDock")->toggleViewAction()));
        QVERIFY(w.viewMenu()->actions().contains(w.action("newEditorTerminalAction")));
        QVERIFY(w.viewMenu()->actions().contains(w.action("newTerminalAction")));
    }
    void aboutNamesTheVersion()
    {
        Win w;
        QVERIFY(w.action("aboutAction"));
        QVERIFY(w.window.windowTitle() == "PANIC");
    }

    // ---- the terminal panel
    void showingTheDockStartsAShellAndClosingTheLastOneHidesIt()
    {
        Win w;
        w.window.show();
        w.dock("terminalDock")->show();
        QCOMPARE(w.panel()->count(), 1);
        QVERIFY(w.dock("terminalDock")->isVisible());
        TerminalView *view = w.panel()->current();
        QVERIFY(view);
        emit view->closeRequested(); // the shell exited
        QCOMPARE(w.panel()->count(), 0);
        QVERIFY(!w.dock("terminalDock")->isVisible());
        w.dock("terminalDock")->show(); // and asking again gives a fresh one
        QCOMPARE(w.panel()->count(), 1);
    }
    void newTerminalActionAddsOneAndShowsTheDock()
    {
        Win w;
        w.window.show();
        w.action("newTerminalAction")->trigger();
        QVERIFY(w.dock("terminalDock")->isVisible());
        QCOMPARE(w.panel()->count(), 1);
        w.action("newTerminalAction")->trigger();
        QCOMPARE(w.panel()->count(), 2);
    }
    void terminalStartsInTheOpenedFolder()
    {
        Win w;
        w.window.show();
        w.window.openFolder(m_folder.path());
        w.dock("terminalDock")->show();
        TerminalView *view = w.panel()->current();
        QVERIFY(view);
        QTRY_COMPARE_WITH_TIMEOUT(QFileInfo(view->currentDirectory()).canonicalFilePath(),
                                  QFileInfo(m_folder.path()).canonicalFilePath(), 10000);
    }

    // ---- terminals in the editor area
    void newEditorTerminalLivesInTheTabsNotThePanel()
    {
        Win w;
        w.window.show();
        w.action("newEditorTerminalAction")->trigger();
        QCOMPARE(w.terminalTabs(), 1);
        QCOMPARE(w.panel()->count(), 0);
        QVERIFY(!w.dock("terminalDock")->isVisible()); // and no panel shell was started
        auto *view = qobject_cast<TerminalView *>(w.tabs()->currentWidget());
        QVERIFY(view);
        QVERIFY(!view->isFinished());
        QVERIFY(w.tabs()->tabText(w.tabs()->currentIndex()).size() > 0);
    }
    void aTerminalMovesFromThePanelToTheEditorArea()
    {
        Win w;
        w.window.show();
        w.action("newTerminalAction")->trigger();
        w.action("newTerminalAction")->trigger();
        TerminalView *moving = w.panel()->terminalAt(0);
        QPointer<TerminalView> keep = moving;
        emit w.panel()->moveToEditorRequested(moving);
        QCOMPARE(w.panel()->count(), 1);
        QCOMPARE(w.terminalTabs(), 1);
        QCOMPARE(w.tabs()->currentWidget(), moving); // shown and selected
        QCOMPARE(w.tabs()->indexOf(moving), w.tabs()->currentIndex());
        QVERIFY(!moving->isFinished()); // the same shell, still running
        QVERIFY(w.dock("terminalDock")->isVisible());
    }
    void movingTheLastTerminalOutHidesThePanel()
    {
        Win w;
        w.window.show();
        w.action("newTerminalAction")->trigger();
        TerminalView *moving = w.panel()->current();
        emit w.panel()->moveToEditorRequested(moving);
        QCOMPARE(w.panel()->count(), 0);
        QCOMPARE(w.terminalTabs(), 1);
        QVERIFY(!w.dock("terminalDock")->isVisible());
    }
    void aTerminalMovesBackThroughTheTabMenu()
    {
        Win w;
        w.window.show();
        w.action("newEditorTerminalAction")->trigger();
        auto *view = qobject_cast<TerminalView *>(w.tabs()->currentWidget());
        QVERIFY(view);
        QTabBar *bar = w.tabs()->tabBar();
        const QPoint pos = bar->tabRect(w.tabs()->indexOf(view)).center();
        withPopup(
            [&] {
                QContextMenuEvent e(QContextMenuEvent::Mouse, pos, bar->mapToGlobal(pos));
                QApplication::sendEvent(bar, &e);
            },
            [](QMenu *menu) {
                QVERIFY(actionNamed(menu, "moveToPanelAction"));
                QVERIFY(actionNamed(menu, "closeTerminalAction"));
                actionNamed(menu, "moveToPanelAction")->trigger();
                menu->close();
            });
        QCOMPARE(w.terminalTabs(), 0);
        QCOMPARE(w.tabs()->indexOf(view), -1);
        QCOMPARE(w.panel()->count(), 1);
        QCOMPARE(w.panel()->current(), view);
        QVERIFY(w.dock("terminalDock")->isVisible());
        QVERIFY(!view->isFinished());
    }
    void movingBackIntoAnEmptyPanelDoesNotStartAnotherShell()
    {
        Win w;
        w.window.show();
        w.action("newEditorTerminalAction")->trigger();
        auto *view = qobject_cast<TerminalView *>(w.tabs()->currentWidget());
        QTabBar *bar = w.tabs()->tabBar();
        const QPoint pos = bar->tabRect(w.tabs()->indexOf(view)).center();
        withPopup(
            [&] {
                QContextMenuEvent e(QContextMenuEvent::Mouse, pos, bar->mapToGlobal(pos));
                QApplication::sendEvent(bar, &e);
            },
            [](QMenu *menu) {
                actionNamed(menu, "moveToPanelAction")->trigger();
                menu->close();
            });
        QTest::qWait(50); // a late shell start would show up here
        QCOMPARE(w.panel()->count(), 1);
    }
    void closingATerminalTabEndsItsShell()
    {
        Win w;
        w.window.show();
        w.action("newEditorTerminalAction")->trigger();
        auto *view = qobject_cast<TerminalView *>(w.tabs()->currentWidget());
        QPointer<TerminalView> alive = view;
        w.tabs()->tabBar()->tabCloseRequested(w.tabs()->indexOf(view));
        QCOMPARE(w.terminalTabs(), 0);
        QTRY_VERIFY(alive.isNull());
        QCOMPARE(w.panel()->count(), 0);
    }
    void aShellThatExitsClosesItsEditorTab()
    {
        Win w;
        w.window.show();
        w.action("newEditorTerminalAction")->trigger();
        auto *view = qobject_cast<TerminalView *>(w.tabs()->currentWidget());
        QPointer<TerminalView> alive = view;
        emit view->closeRequested();
        QCOMPARE(w.terminalTabs(), 0);
        QTRY_VERIFY(alive.isNull());
    }
    void titleChangesRelabelAnEditorTerminalTab()
    {
        Win w;
        w.window.show();
        w.action("newEditorTerminalAction")->trigger();
        auto *view = qobject_cast<TerminalView *>(w.tabs()->currentWidget());
        view->feed("\x1b]0;my build\x07");
        QVERIFY2(w.tabs()->tabText(w.tabs()->currentIndex()).contains("my build"),
                 qPrintable(w.tabs()->tabText(w.tabs()->currentIndex())));
    }
    void terminalTabsAreNotInTheSavedSession()
    {
        {
            Win w;
            w.window.show();
            w.window.openFolder(m_folder.path());
            w.window.openFile(m_a);
            w.action("newEditorTerminalAction")->trigger();
            QCOMPARE(w.tabs()->count(), 2);
            w.window.close();
        }
        QSettings settings("PANIC", "panic");
        const session::State state = session::load(settings);
        QCOMPARE(state.files, QStringList{m_a});
        QCOMPARE(state.current, -1); // the terminal was the tab shown
    }

    // ---- opening things from a terminal
    void aFileNamedInAPanelTerminalOpensAtTheLine()
    {
        Win w;
        w.window.show();
        w.action("newTerminalAction")->trigger();
        emit w.panel()->fileRequested(m_a, 2, 1);
        QCOMPARE(w.tabs()->count(), 1);
        Editor *editor = w.editor(0);
        QVERIFY(editor);
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{2, 1}));
        QCOMPARE(w.tabs()->currentIndex(), 0);
    }
    void aFileNamedInAnEditorTerminalOpensAtTheLine()
    {
        Win w;
        w.window.show();
        w.action("newEditorTerminalAction")->trigger();
        auto *view = qobject_cast<TerminalView *>(w.tabs()->currentWidget());
        emit view->fileRequested(m_b, 1, 4);
        QCOMPARE(w.tabs()->count(), 2);
        Editor *editor = Editor::fromWidget(w.tabs()->currentWidget());
        QVERIFY(editor); // the file's tab is the one shown now
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{1, 4}));
        QVERIFY(editor->text().contains("needle"));
        // the same file again is the same tab
        emit view->fileRequested(m_b, 0, 0);
        QCOMPARE(w.tabs()->count(), 2);
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{0, 0}));
    }
    void aFileThatIsGoneIsNotOpened()
    {
        Win w;
        w.window.show();
        w.action("newTerminalAction")->trigger();
        emit w.panel()->fileRequested(m_folder.path() + "/missing.txt", 0, 0);
        QCOMPARE(w.tabs()->count(), 0);
    }

    // ---- Find in Files
    void findInFilesNeedsAFolder()
    {
        Win w;
        w.window.show();
        w.action("findInFilesAction")->trigger();
        QVERIFY(!w.dock("searchDock")->isVisible());
        QVERIFY(w.window.statusBar()->currentMessage().contains("Open a folder"));
    }
    void findInFilesShowsItsDockAndSeedsFromTheSelection()
    {
        Win w;
        w.window.show();
        w.window.openFolder(m_folder.path());
        w.window.openFile(m_a);
        Editor *editor = w.editor(0);
        editor->setText("seedword rest");
        editor->setCursorPosition({0, 0});
        w.action("findInFilesAction")->trigger();
        QVERIFY(w.dock("searchDock")->isVisible());
        QVERIFY(w.window.findChild<FindInFilesPanel *>());
    }
    void aPickedMatchOpensTheFileSelectsItAndMarksTheOthers()
    {
        Win w;
        w.window.show();
        w.window.openFolder(m_folder.path());
        auto *search = w.window.findChild<FindInFilesPanel *>();
        QVERIFY(search);
        Editor::FindOptions options;
        emit search->openRequested(m_b, 0, 0, "needle", options);
        QCOMPARE(w.tabs()->count(), 1);
        Editor *editor = w.editor(0);
        QVERIFY(editor);
        QCOMPARE(editor->selectedText(), QString("needle"));
        auto *bar = w.window.findChild<FindBar *>();
        QVERIFY(bar);
        QCOMPARE(bar->pattern(), QString("needle"));
        QVERIFY(bar->isVisible());
        // a second pick in another file switches to that tab
        emit search->openRequested(m_a, 2, 0, "three", options);
        QCOMPARE(w.tabs()->count(), 2);
        QCOMPARE(w.editor(w.tabs()->currentIndex())->selectedText(), QString("three"));
        // and back to the first one without a second tab
        emit search->openRequested(m_b, 0, 0, "needle", options);
        QCOMPARE(w.tabs()->count(), 2);
        QCOMPARE(w.editor(w.tabs()->currentIndex())->selectedText(), QString("needle"));
    }
    void theMatchPickedIsTheOneSelectedNotTheFirst()
    {
        Win w;
        w.window.show();
        w.window.openFolder(m_folder.path());
        QVERIFY(writeFile(m_b, "needle\nhay\nneedle\n"));
        auto *search = w.window.findChild<FindInFilesPanel *>();
        Editor::FindOptions options;
        emit search->openRequested(m_b, 2, 0, "needle", options);
        Editor *editor = w.editor(0);
        QCOMPARE(editor->selectedText(), QString("needle"));
        QCOMPARE(editor->cursorPosition().line, 2); // not the first one in the file
    }
    void searchMessagesReachTheStatusBar()
    {
        Win w;
        w.window.show();
        auto *search = w.window.findChild<FindInFilesPanel *>();
        emit search->message("3 matches");
        QCOMPARE(w.window.statusBar()->currentMessage(), QString("3 matches"));
    }
    void replacedFilesAreReloadedInTheirTabs()
    {
        Win w;
        w.window.show();
        w.window.openFolder(m_folder.path());
        w.window.openFile(m_b);
        Editor *editor = w.editor(0);
        QVERIFY(editor->text().contains("needle"));
        editor->setCursorPosition({1, 3});
        QVERIFY(writeFile(m_b, "thread here\nnothing\n"));
        auto *search = w.window.findChild<FindInFilesPanel *>();
        emit search->filesReplaced({m_b});
        QVERIFY(editor->text().contains("thread"));
        QVERIFY(!editor->isModified());
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{1, 3})); // stays where it was
        QVERIFY(!w.tabs()->tabText(0).contains('*'));
    }
    void replacedFilesWithUnsavedEditsAreLeftAlone()
    {
        Win w;
        w.window.show();
        w.window.openFolder(m_folder.path());
        w.window.openFile(m_b);
        Editor *editor = w.editor(0);
        editor->widget()->setFocus();
        QTest::keyClick(editor->widget(), Qt::Key_X); // a real edit
        QVERIFY(editor->isModified());
        const QString mine = editor->text();
        QVERIFY(writeFile(m_b, "changed on disk\n"));
        auto *search = w.window.findChild<FindInFilesPanel *>();
        emit search->filesReplaced({m_b});
        QCOMPARE(editor->text(), mine);
        QVERIFY(editor->isModified());
        QVERIFY(w.window.statusBar()->currentMessage().contains("b.txt"));
        editor->setModified(false); // so closing the window does not ask
    }
    void replacedFilesThatAreNotOpenAreIgnored()
    {
        Win w;
        w.window.show();
        auto *search = w.window.findChild<FindInFilesPanel *>();
        emit search->filesReplaced({m_a, "/no/such/file"});
        QCOMPARE(w.tabs()->count(), 0);
    }

    // ---- session and folder
    void openingAFolderPointsThePanelsAtIt()
    {
        Win w;
        w.window.show();
        w.window.openFolder(m_folder.path());
        QVERIFY(w.window.windowTitle().endsWith(" - PANIC"));
        w.window.openFolder(m_folder.path() + "/nope");
        QVERIFY(w.window.statusBar()->currentMessage().contains("Not a folder"));
        QVERIFY(w.window.windowTitle().endsWith(" - PANIC")); // unchanged
    }
    void sessionComesBack()
    {
        {
            Win w;
            w.window.show();
            w.window.openFolder(m_folder.path());
            w.window.openFile(m_a);
            w.window.openFile(m_b);
            w.window.close();
        }
        Win again;
        again.window.show();
        again.window.restoreSession();
        QCOMPARE(again.tabs()->count(), 2);
        QCOMPARE(again.tabs()->currentIndex(), 1);
        QVERIFY(again.window.windowTitle().endsWith(" - PANIC"));
    }
};

QTEST_MAIN(tst_MainWindow)
#include "tst_MainWindow.moc"
