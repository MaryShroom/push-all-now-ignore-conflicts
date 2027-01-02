// The window's glue: docks, menus, opening files from the terminal and from Find in
// Files, and moving terminals between the terminal panel and the editor tabs.
#include "Editor.h"
#include "DragEvents.h"
#include "Recovery.h"
#include "FileTreeView.h"
#include "FindBar.h"
#include "FindInFilesPanel.h"
#include "MainWindow.h"
#include "SessionState.h"
#include "TerminalPanel.h"
#include "TerminalView.h"
#include "CommitPanel.h"
#include "DiffView.h"
#include "TestRepo.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QPlainTextEdit>
#include <QToolButton>
#include <QTimer>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QFileSystemModel>
#include <QGuiApplication>
#include <QClipboard>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QtTest>

#include <functional>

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

// Answers the modal boxes the window opens (they block, so a timer finds them): `pick` is
// given each open QMessageBox and returns whether it dealt with it. Polls for a while, so
// a box that opens later (after a deferred check) is found too.
class Answerer
{
public:
    explicit Answerer(std::function<bool(QMessageBox *)> pick)
        : m_pick(std::move(pick))
    {
        m_timer.setInterval(10);
        QObject::connect(&m_timer, &QTimer::timeout, [this] {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *box = qobject_cast<QMessageBox *>(widget);
                if (box && box->isVisible() && m_pick(box)) {
                    ++m_answered;
                    return;
                }
            }
            if (m_dialogCloser) {
                for (QWidget *widget : QApplication::topLevelWidgets()) {
                    if (auto *dialog = qobject_cast<QFileDialog *>(widget); dialog && dialog->isVisible()) {
                        ++m_dialogs;
                        dialog->reject();
                    }
                }
            }
        });
        m_timer.start();
    }
    // Also refuse any file dialog that opens (as if the user pressed Cancel).
    void cancelFileDialogs() { m_dialogCloser = true; }
    int answered() const { return m_answered; }
    int dialogs() const { return m_dialogs; }

private:
    std::function<bool(QMessageBox *)> m_pick;
    QTimer m_timer;
    int m_answered = 0;
    int m_dialogs = 0;
    bool m_dialogCloser = false;
};

// Clicks the button with this object name in the window's question about a changed or deleted file.
std::function<bool(QMessageBox *)> clickNamed(const char *name)
{
    return [name](QMessageBox *box) {
        if (box->objectName() != "externalChangeBox")
            return false;
        auto *button = box->findChild<QPushButton *>(name);
        if (!button)
            return false;
        button->click();
        return true;
    };
}

// Clicks a standard button of any question (Save / Discard / Cancel).
std::function<bool(QMessageBox *)> clickStandard(QMessageBox::StandardButton which)
{
    return [which](QMessageBox *box) {
        QAbstractButton *button = box->button(which);
        if (!button)
            return false;
        button->click();
        return true;
    };
}

// Reads and closes the window that shows the differences (it blocks, so a timer does it).
class CompareWatcher
{
public:
    CompareWatcher()
    {
        m_timer.setInterval(10);
        QObject::connect(&m_timer, &QTimer::timeout, [this] {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *dialog = qobject_cast<QDialog *>(widget);
                if (!dialog || !dialog->isVisible() || dialog->objectName() != "compareDialog")
                    continue;
                m_text = dialog->findChild<QPlainTextEdit *>("compareText")->toPlainText();
                m_summary = dialog->findChild<QLabel *>("compareSummary")->text();
                ++m_seen;
                dialog->accept();
            }
        });
        m_timer.start();
    }
    int seen() const { return m_seen; }
    QString text() const { return m_text; }
    QString summary() const { return m_summary; }

private:
    QTimer m_timer;
    int m_seen = 0;
    QString m_text, m_summary;
};

QString recoveryDir() { return recovery::Store::defaultDir(); }

QByteArray sixtyLines(bool changed)
{
    QByteArray text;
    for (int i = 0; i < 60; ++i)
        text += (changed && (i == 5 || i == 50) ? "CHANGED " : "line ") + QByteArray::number(i) + "\n";
    return text;
}

// A repository whose a.txt is unchanged, and the patch that changes it in two places,
// as a file outside the repository.
struct PatchRepo {
    TestRepo repo;
    QTemporaryDir dir;
    QString patchPath;
    QByteArray patch;
    PatchRepo()
    {
        repo.write("a.txt", sixtyLines(false));
        repo.commitAll("c");
        repo.write("a.txt", sixtyLines(true));
        patch = repo.git({"diff"});
        repo.git({"checkout", "--", "."});
        patchPath = QFileInfo(dir.path()).canonicalFilePath() + "/fix.patch";
        QFile f(patchPath);
        if (f.open(QIODevice::WriteOnly))
            f.write(patch);
    }
};

} // namespace

namespace {
struct Folder {
    QTemporaryDir dir;
    QString root;
    Folder()
    {
        root = QFileInfo(dir.path()).canonicalFilePath();
        QDir().mkpath(root + "/sub");
        QDir().mkpath(root + "/other");
        for (const char *name : {"/a.txt", "/b.txt", "/sub/in.txt"}) {
            QFile f(root + name);
            if (f.open(QIODevice::WriteOnly))
                f.write(name);
        }
    }
};
QByteArray slurp(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<none>");
}

// Closes the error box the window opens (it is modal, so it is found from a timer).
void closeTransferErrorBox(QString *detail)
{
    QTimer::singleShot(0, qApp, [detail] {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (auto *box = qobject_cast<QMessageBox *>(widget); box && box->objectName() == "transferErrorBox") {
                *detail = box->detailedText();
                box->close();
            }
        }
    });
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
        TestRepo::setUpEnvironment();
        qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
        qputenv("XDG_DATA_HOME", m_config.path().toUtf8());
        m_a = QFileInfo(m_folder.path()).canonicalFilePath() + "/a.txt";
        m_b = QFileInfo(m_folder.path()).canonicalFilePath() + "/b.txt";
    }
    void init()
    {
        QSettings("PANIC", "panic").clear();
        QDir(recoveryDir()).removeRecursively(); // what an earlier test left unsaved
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

    // ---- patch files
    static DiffView *patchViewIn(Win &w)
    {
        for (int i = 0; i < w.tabs()->count(); ++i) {
            if (auto *view = qobject_cast<DiffView *>(w.tabs()->widget(i)); view && view->isPatchFile())
                return view;
        }
        return nullptr;
    }
    static QPushButton *patchButton(DiffView *view, const char *name) { return view->findChild<QPushButton *>(name); }

    void patchFilesOpenInTheViewerNotTheEditor()
    {
        PatchRepo fx;
        Win w;
        w.window.show();
        w.window.openFile(fx.patchPath);
        QCOMPARE(w.tabs()->count(), 1);
        DiffView *view = patchViewIn(w);
        QVERIFY(view);
        QVERIFY(view->showsDiff());
        QCOMPARE(w.tabs()->tabText(0), QString("Patch: fix.patch"));
        QCOMPARE(w.tabs()->currentWidget(), view);
        QVERIFY(!w.editor(0));
        // the same file again is the same tab
        w.window.openFile(fx.patchPath);
        QCOMPARE(w.tabs()->count(), 1);
        // .diff, in any case, is a patch too
        const QString other = QFileInfo(fx.patchPath).path() + "/other.DIFF";
        QVERIFY(writeFile(other, fx.patch));
        w.window.openFile(other);
        QCOMPARE(w.tabs()->count(), 2);
        QVERIFY(qobject_cast<DiffView *>(w.tabs()->currentWidget()));
    }
    void aPatchCanStillBeOpenedAsText()
    {
        PatchRepo fx;
        Win w;
        w.window.show();
        w.window.openTextFile(fx.patchPath);
        QCOMPARE(w.tabs()->count(), 1);
        QVERIFY(w.editor(0));
        QVERIFY(w.editor(0)->text().startsWith("diff --git"));
        w.window.openFile(fx.patchPath); // and the viewer is a second tab on the same file
        QCOMPARE(w.tabs()->count(), 2);
        QVERIFY(patchViewIn(w));
    }
    void editAsTextOpensTheEditor()
    {
        PatchRepo fx;
        Win w;
        w.window.show();
        w.window.openFile(fx.patchPath);
        patchButton(patchViewIn(w), "patchEdit")->click();
        QCOMPARE(w.tabs()->count(), 2);
        Editor *editor = Editor::fromWidget(w.tabs()->currentWidget());
        QVERIFY(editor);
        QVERIFY(editor->text().contains("CHANGED 50"));
    }
    void closingThePatchTabClosesTheViewer()
    {
        PatchRepo fx;
        Win w;
        w.window.show();
        w.window.openFile(fx.patchPath);
        QPointer<DiffView> view = patchViewIn(w);
        w.tabs()->tabBar()->tabCloseRequested(0);
        QCOMPARE(w.tabs()->count(), 0);
        QVERIFY(view.isNull());
        w.window.openFile(fx.patchPath); // and it can be opened again
        QCOMPARE(w.tabs()->count(), 1);
        QVERIFY(patchViewIn(w)->showsDiff());
    }
    void aChangedPatchFileIsReadWhenItsTabIsShownAgain()
    {
        PatchRepo fx;
        Win w;
        w.window.show();
        w.window.openFile(fx.patchPath);
        w.window.openFile(fx.repo.file("a.txt")); // another tab on top
        DiffView *view = patchViewIn(w);
        QVERIFY(view);
        QVERIFY(writeFile(fx.patchPath, "no longer a diff\n"));
        w.tabs()->setCurrentWidget(view);
        QVERIFY(!view->showsDiff());
        QVERIFY(view->messageText().contains("No diff"));
    }
    void patchButtonsNeedAnOpenedFolder()
    {
        PatchRepo fx;
        Win w;
        w.window.show();
        w.window.openFile(fx.patchPath);
        DiffView *view = patchViewIn(w);
        QVERIFY(!patchButton(view, "patchApply")->isEnabled());
        w.window.openFolder(fx.repo.path());
        QVERIFY(patchButton(view, "patchApply")->isEnabled());
        QVERIFY(patchButton(view, "patchCheck")->isEnabled());
    }
    void applyingARealPatchChangesTheFilesAndReloadsTheirTabs()
    {
        PatchRepo fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.repo.path());
        w.window.openFile(fx.repo.file("a.txt"));
        Editor *editor = w.editor(0);
        QVERIFY(editor && !editor->text().contains("CHANGED"));
        w.window.openFile(fx.patchPath);
        DiffView *view = patchViewIn(w);

        patchButton(view, "patchCheck")->click();
        QTRY_VERIFY2(w.window.statusBar()->currentMessage().contains("applies cleanly"),
                     qPrintable(w.window.statusBar()->currentMessage()));
        QCOMPARE(fx.repo.read("a.txt"), sixtyLines(false)); // a check changes nothing

        patchButton(view, "patchApply")->click();
        QTRY_COMPARE(fx.repo.read("a.txt"), sixtyLines(true));
        QTRY_VERIFY(w.window.statusBar()->currentMessage().contains("Applied fix.patch"));
        QTRY_VERIFY(editor->text().contains("CHANGED 50")); // the open tab shows it
        QVERIFY(!editor->isModified());
        QVERIFY(fx.repo.git({"diff", "--cached"}).isEmpty()); // not staged

        patchButton(view, "patchRevert")->click();
        QTRY_COMPARE(fx.repo.read("a.txt"), sixtyLines(false));
        QTRY_VERIFY(!editor->text().contains("CHANGED"));
        QVERIFY(w.window.statusBar()->currentMessage().contains("Reverted"));

        patchButton(view, "patchApplyStage")->click();
        QTRY_COMPARE(fx.repo.read("a.txt"), sixtyLines(true));
        QTRY_VERIFY(!fx.repo.git({"diff", "--cached"}).isEmpty()); // staged as well
        QVERIFY(fx.repo.git({"diff"}).isEmpty());
    }
    void aPatchThatDoesNotFitSaysWhichFileAndChangesNothing()
    {
        PatchRepo fx;
        fx.repo.write("a.txt", "something else entirely\n");
        Win w;
        w.window.show();
        w.window.openFolder(fx.repo.path());
        w.window.openFile(fx.patchPath);
        patchButton(patchViewIn(w), "patchApply")->click();
        QMessageBox *box = nullptr;
        QTRY_VERIFY((box = w.window.findChild<QMessageBox *>("patchErrorBox")) != nullptr);
        QVERIFY(box->text().contains("apply fix.patch"));
        QVERIFY2(box->detailedText().contains("a.txt"), qPrintable(box->detailedText()));
        QCOMPARE(fx.repo.read("a.txt"), QByteArray("something else entirely\n"));
        box->close();
        patchButton(patchViewIn(w), "patchCheck")->click();
        QTRY_VERIFY(w.window.findChild<QMessageBox *>("patchErrorBox") != nullptr);
        w.window.findChild<QMessageBox *>("patchErrorBox")->close();
    }
    void aSingleHunkOfAPatchCanBeApplied()
    {
        PatchRepo fx;
        Win w;
        w.window.resize(1000, 600);
        w.window.show();
        w.window.openFolder(fx.repo.path());
        w.window.openFile(fx.repo.file("a.txt"));
        Editor *editor = w.editor(0);
        QVERIFY(editor);
        w.window.openFile(fx.patchPath);
        DiffView *view = patchViewIn(w);
        QVERIFY(view->showsDiff());
        // the second "@@" line
        const Rope &rope = view->textView()->rope();
        QList<size_t> hunks;
        for (size_t l = 0; l < rope.lineCount(); ++l) {
            if (rope.lineEnd(l) - rope.lineStart(l) >= 2 && rope.substr(rope.lineStart(l), 2) == "@@")
                hunks << l;
        }
        QCOMPARE(hunks.size(), 2);
        view->textView()->grab();
        const QRect apply = view->textView()->actionRect(hunks[1], 0);
        QVERIFY(apply.isValid());
        QTest::mouseClick(view->textView()->viewport(), Qt::LeftButton, {}, apply.center());
        QTRY_VERIFY(fx.repo.read("a.txt").contains("CHANGED 50"));
        QVERIFY(!fx.repo.read("a.txt").contains("CHANGED 5\n"));
        QTRY_VERIFY(editor->text().contains("CHANGED 50")); // the tab that has the file open follows
        const QRect stage = view->textView()->actionRect(hunks[0], 1);
        QTest::mouseClick(view->textView()->viewport(), Qt::LeftButton, {}, stage.center());
        QTRY_VERIFY(fx.repo.git({"diff", "--cached"}).contains("+CHANGED 5\n"));
        QVERIFY(!fx.repo.read("a.txt").contains("CHANGED 5\n")); // staged, not in the file
    }
    void aMatchInsideAPatchFileOpensAsText()
    {
        PatchRepo fx;
        Win w;
        w.window.show();
        w.window.openFolder(QFileInfo(fx.patchPath).path());
        auto *search = w.window.findChild<FindInFilesPanel *>();
        Editor::FindOptions options;
        emit search->openRequested(fx.patchPath, 8, 0, "CHANGED", options);
        QCOMPARE(w.tabs()->count(), 1);
        QVERIFY(w.editor(0)); // an editor, so the line number means something
        QVERIFY(!patchViewIn(w));
    }
    void aPatchOpenedAsTextComesBackAsText()
    {
        PatchRepo fx;
        {
            Win w;
            w.window.show();
            w.window.openFolder(fx.repo.path());
            w.window.openTextFile(fx.patchPath);
            w.window.close();
        }
        Win again;
        again.window.show();
        again.window.restoreSession();
        QCOMPARE(again.tabs()->count(), 1);
        QVERIFY(again.editor(0));
        QVERIFY(!patchViewIn(again));
    }
    void aTerminalLinkToALineInAPatchOpensAsText()
    {
        PatchRepo fx;
        Win w;
        w.window.show();
        w.action("newTerminalAction")->trigger();
        emit w.panel()->fileRequested(fx.patchPath, 3, 0);
        QCOMPARE(w.tabs()->count(), 1);
        QVERIFY(w.editor(0));
        QCOMPARE(w.editor(0)->cursorPosition().line, 3);
    }
    void patchViewerTabsAreNotInTheSavedSession()
    {
        PatchRepo fx;
        {
            Win w;
            w.window.show();
            w.window.openFolder(fx.repo.path());
            w.window.openFile(fx.repo.file("a.txt"));
            w.window.openFile(fx.patchPath);
            QCOMPARE(w.tabs()->count(), 2);
            w.window.close();
        }
        QSettings settings("PANIC", "panic");
        const session::State state = session::load(settings);
        QCOMPARE(state.files, QStringList{fx.repo.file("a.txt")});
    }

    void committingDoesNotResizeTheWindow()
    {
        TestRepo repo;
        repo.write("a.txt", "one\n");
        repo.commitAll("first");
        repo.write("a.txt", "two\n");
        repo.write("b.txt", "new\n");
        repo.git({"add", "-A"});
        Win w;
        w.window.resize(780, 480);
        w.window.show();
        w.window.openFolder(repo.path());
        auto *panel = w.window.findChild<CommitPanel *>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->isVisible());
        QTest::qWait(300);
        const QSize size = w.window.size();
        const QSize minimum = w.window.minimumSizeHint();
        const int panelMinimum = panel->minimumSizeHint().height();
        panel->findChild<QPlainTextEdit *>()->setPlainText("A commit message");
        for (auto *b : panel->findChildren<QPushButton *>())
            if (b->text() == "Commit")
                b->click();
        QTRY_VERIFY(panel->resultVisible());
        QTest::qWait(200);
        // Showing the result must not raise the smallest size the window can
        // have, or a short screen grows (and maximizes) the window on commit.
        QVERIFY(panel->minimumSizeHint().height() <= panelMinimum + 64);
        QVERIFY(w.window.minimumSizeHint().height() <= minimum.height() + 64);
        QCOMPARE(w.window.size(), size);
        QVERIFY(!w.window.isMaximized());
    }

    void theLanguageCanBeChosenInTheStatusBar()
    {
        Win w;
        w.window.show();
        w.window.openFolder(m_folder.path());
        auto *button = w.window.findChild<QToolButton *>("languageButton");
        QVERIFY(button);
        QVERIFY(!button->isVisibleTo(&w.window)); // no editor yet
        w.window.openFile(m_a); // a.txt
        QVERIFY(button->isVisibleTo(&w.window));
        QCOMPARE(button->text(), QString("Plain Text"));
        auto choose = [&](const char *name) {
            Q_EMIT button->menu()->aboutToShow();
            auto *action = button->menu()->findChild<QAction *>(name);
            QVERIFY(action);
            action->trigger();
        };
        choose("language_cpp");
        QCOMPARE(button->text(), QString("C++"));
        // it is per file: another tab is plain
        w.window.openFile(m_b);
        QCOMPARE(button->text(), QString("Plain Text"));
        w.tabs()->setCurrentIndex(0);
        QCOMPARE(button->text(), QString("C++"));
        // the menu marks the choice and offers going back
        Q_EMIT button->menu()->aboutToShow();
        QVERIFY(button->menu()->findChild<QAction *>("language_cpp")->isChecked());
        QVERIFY(button->menu()->findChild<QAction *>("languageAuto")->text().contains("Plain Text"));
        choose("languageAuto");
        QCOMPARE(button->text(), QString("Plain Text"));
        choose("language_python");
        QCOMPARE(button->text(), QString("Python"));
        choose("languagePlain");
        QCOMPARE(button->text(), QString("Plain Text"));
    }

    void theLanguageChoiceComesBackWithTheFile()
    {
        auto choose = [&](Win &w, const char *name) {
            auto *button = w.window.findChild<QToolButton *>("languageButton");
            Q_EMIT button->menu()->aboutToShow();
            auto *action = button->menu()->findChild<QAction *>(name);
            QVERIFY(action);
            action->trigger();
        };
        {
            Win w;
            w.window.show();
            w.window.openFolder(m_folder.path());
            w.window.openFile(m_a);
            choose(w, "language_cpp");
            w.window.openFile(m_b);
            w.window.close();
        }
        Win again; // a new start: a.txt is C++, b.txt is not
        again.window.show();
        again.window.openFolder(m_folder.path());
        auto *button = again.window.findChild<QToolButton *>("languageButton");
        again.window.openFile(m_b);
        QCOMPARE(button->text(), QString("Plain Text"));
        again.window.openFile(m_a);
        QCOMPARE(button->text(), QString("C++"));
        // going back to Auto Detect forgets it
        choose(again, "languageAuto");
        QCOMPARE(button->text(), QString("Plain Text"));
        Win third;
        third.window.show();
        third.window.openFolder(m_folder.path());
        third.window.openFile(m_a);
        QCOMPARE(third.window.findChild<QToolButton *>("languageButton")->text(), QString("Plain Text"));
    }
    void aChosenLanguageThatIsGoneFromTheListIsIgnored()
    {
        {
            QSettings settings("PANIC", "panic");
            session::setLanguageFor(settings, m_a, "klingon");
        }
        Win w;
        w.window.show();
        w.window.openFolder(m_folder.path());
        w.window.openFile(m_a);
        QCOMPARE(w.window.findChild<QToolButton *>("languageButton")->text(), QString("Plain Text"));
        Editor *editor = Editor::fromWidget(w.tabs()->currentWidget());
        QVERIFY(editor);
        QCOMPARE(editor->languageOverride(), QString()); // not applied at all
    }

    // ---- moving and copying files in the tree (dropping, Copy / Cut / Paste)
    void droppingAFileOnAFolderMovesItAndOpenTabsFollow()
    {
        Folder fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        w.window.openFile(fx.root + "/a.txt");
        QCOMPARE(w.tabs()->count(), 1);
        emit w.window.findChild<FileTreeView *>("fileTree")->pathsDropped({fx.root + "/a.txt"}, fx.root + "/sub", true);
        QVERIFY(!QFileInfo::exists(fx.root + "/a.txt"));
        QCOMPARE(slurp(fx.root + "/sub/a.txt"), QByteArray("/a.txt"));
        QCOMPARE(w.tabs()->tabToolTip(0), fx.root + "/sub/a.txt");
        QCOMPARE(w.tabs()->count(), 1);
    }
    void movingAFolderRetargetsTheFilesOpenInsideIt()
    {
        Folder fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        w.window.openFile(fx.root + "/sub/in.txt");
        emit w.window.findChild<FileTreeView *>("fileTree")->pathsDropped({fx.root + "/sub"}, fx.root + "/other", true);
        QCOMPARE(w.tabs()->tabToolTip(0), fx.root + "/other/sub/in.txt");
        QCOMPARE(slurp(fx.root + "/other/sub/in.txt"), QByteArray("/sub/in.txt"));
    }
    void aMovedFileKeepsItsChosenLanguage()
    {
        Folder fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        w.window.openFile(fx.root + "/a.txt");
        auto *button = w.window.findChild<QToolButton *>("languageButton");
        Q_EMIT button->menu()->aboutToShow();
        button->menu()->findChild<QAction *>("language_cpp")->trigger();
        emit w.window.findChild<FileTreeView *>("fileTree")->pathsDropped({fx.root + "/a.txt"}, fx.root + "/sub", true);
        QCOMPARE(button->text(), QString("C++"));
        w.tabs()->removeTab(0);
        w.window.openFile(fx.root + "/sub/a.txt"); // a later session finds it under the new path
        QCOMPARE(button->text(), QString("C++"));
    }
    void movingIntoTheFolderItIsInSaysNothingWasMoved()
    {
        Folder fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        w.window.statusBar()->showMessage("before");
        emit w.window.findChild<FileTreeView *>("fileTree")->pathsDropped({fx.root + "/a.txt"}, fx.root, true);
        QCOMPARE(w.window.statusBar()->currentMessage(), QString("before"));
        QCOMPARE(slurp(fx.root + "/a.txt"), QByteArray("/a.txt"));
    }
    void copyingLeavesTheOriginalAndItsTab()
    {
        Folder fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        w.window.openFile(fx.root + "/a.txt");
        emit w.window.findChild<FileTreeView *>("fileTree")->pathsDropped({fx.root + "/a.txt", fx.root + "/sub"}, fx.root + "/other", false);
        QCOMPARE(slurp(fx.root + "/a.txt"), QByteArray("/a.txt"));
        QCOMPARE(slurp(fx.root + "/other/a.txt"), QByteArray("/a.txt"));
        QCOMPARE(slurp(fx.root + "/other/sub/in.txt"), QByteArray("/sub/in.txt"));
        QCOMPARE(w.tabs()->tabToolTip(0), fx.root + "/a.txt");
    }
    void aClashIsReportedAndNothingIsReplaced()
    {
        Folder fx;
        {
            QFile f(fx.root + "/sub/a.txt");
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("theirs");
        }
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        QString detail;
        closeTransferErrorBox(&detail);
        // a.txt clashes; b.txt goes through
        emit w.window.findChild<FileTreeView *>("fileTree")->pathsDropped({fx.root + "/a.txt", fx.root + "/b.txt"}, fx.root + "/sub", true);
        QVERIFY2(detail.contains("a.txt") && detail.contains("already exists"), qPrintable(detail));
        QCOMPARE(slurp(fx.root + "/sub/a.txt"), QByteArray("theirs"));
        QCOMPARE(slurp(fx.root + "/a.txt"), QByteArray("/a.txt"));
        QCOMPARE(slurp(fx.root + "/sub/b.txt"), QByteArray("/b.txt"));
    }
    void pasteCopiesAndCutMoves()
    {
        Folder fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        FileTreeView *tree = w.window.findChild<FileTreeView *>("fileTree");
        auto *model = qobject_cast<QFileSystemModel *>(tree->model());
        QVERIFY(model);
        QTRY_VERIFY(model->index(fx.root + "/sub").isValid() && model->rowCount(model->index(fx.root)) == 4);
        tree->setCurrentIndex(model->index(fx.root + "/sub"));
        // copy: the clipboard another program would have filled
        QGuiApplication::clipboard()->setMimeData(FileTreeView::clipboardData({fx.root + "/a.txt"}, false));
        w.window.findChild<QAction *>("treePasteAction")->trigger();
        QCOMPARE(slurp(fx.root + "/sub/a.txt"), QByteArray("/a.txt"));
        QCOMPARE(slurp(fx.root + "/a.txt"), QByteArray("/a.txt"));
        QVERIFY(FileTreeView::pathsFrom(QGuiApplication::clipboard()->mimeData()).size() == 1); // a copy stays on offer
        // cut: moved, and the clipboard is empty afterwards
        QGuiApplication::clipboard()->setMimeData(FileTreeView::clipboardData({fx.root + "/b.txt"}, true));
        tree->setCurrentIndex(model->index(fx.root + "/other"));
        w.window.findChild<QAction *>("treePasteAction")->trigger();
        QCOMPARE(slurp(fx.root + "/other/b.txt"), QByteArray("/b.txt"));
        QVERIFY(!QFileInfo::exists(fx.root + "/b.txt"));
        QVERIFY(FileTreeView::pathsFrom(QGuiApplication::clipboard()->mimeData()).isEmpty());
    }
    void copyAndCutInTheTreePutFilesOnTheClipboard()
    {
        Folder fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        FileTreeView *tree = w.window.findChild<FileTreeView *>("fileTree");
        auto *model = qobject_cast<QFileSystemModel *>(tree->model());
        QTRY_VERIFY(model->rowCount(model->index(fx.root)) == 4);
        tree->setCurrentIndex(model->index(fx.root + "/a.txt"));
        tree->selectionModel()->select(model->index(fx.root + "/a.txt"), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        w.window.findChild<QAction *>("treeCopyAction")->trigger();
        bool cut = true;
        QCOMPARE(FileTreeView::pathsFrom(QGuiApplication::clipboard()->mimeData(), &cut), QStringList{fx.root + "/a.txt"});
        QVERIFY(!cut);
        w.window.findChild<QAction *>("treeCutAction")->trigger();
        FileTreeView::pathsFrom(QGuiApplication::clipboard()->mimeData(), &cut);
        QVERIFY(cut);
        QVERIFY(QFileInfo::exists(fx.root + "/a.txt")); // cutting takes nothing away until it is pasted
    }

    // ---- files dropped on the window, and files handed over by another `panic`
    // Sends a drop of `paths` to the editor area of the window; true when it was taken.
    static bool dropOnEditor(QMainWindow &window, QTabWidget *tabs, const QStringList &paths)
    {
        QMimeData mime;
        QList<QUrl> urls;
        for (const QString &path : paths)
            urls << QUrl::fromLocalFile(path);
        mime.setUrls(urls);
        const QPoint pos = tabs->mapTo(&window, tabs->rect().center());
        auto enter = makeDragEvent<QDragEnterEvent>(pos, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &enter);
        if (!enter.isAccepted())
            return false;
        QDropEvent drop(QPointF(pos), Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &drop);
        return drop.isAccepted();
    }
    void droppingFilesOnTheEditorOpensThem()
    {
        Folder fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        QVERIFY(dropOnEditor(w.window, w.tabs(), {fx.root + "/a.txt", fx.root + "/b.txt"}));
        QCOMPARE(w.tabs()->count(), 2);
        QCOMPARE(w.tabs()->tabToolTip(0), fx.root + "/a.txt");
        QCOMPARE(w.tabs()->tabToolTip(1), fx.root + "/b.txt");
        // a file that is open is switched to, not opened twice
        QVERIFY(dropOnEditor(w.window, w.tabs(), {fx.root + "/a.txt"}));
        QCOMPARE(w.tabs()->count(), 2);
        QCOMPARE(w.tabs()->currentIndex(), 0);
    }
    void aDroppedFileFromOutsideTheFolderIsOpenedAndTheFolderStays()
    {
        Folder project;
        Folder elsewhere;
        Win w;
        w.window.show();
        w.window.openFolder(project.root);
        auto *model = qobject_cast<QFileSystemModel *>(w.window.findChild<FileTreeView *>("fileTree")->model());
        QVERIFY(model);
        QVERIFY(dropOnEditor(w.window, w.tabs(), {elsewhere.root + "/a.txt"}));
        QCOMPARE(w.tabs()->count(), 1);
        QCOMPARE(w.tabs()->tabToolTip(0), elsewhere.root + "/a.txt");
        QCOMPARE(QDir(model->rootPath()).canonicalPath(), project.root);
    }
    void foldersAndNonsenseAreNotTakenByTheEditor()
    {
        Folder fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        QVERIFY(!dropOnEditor(w.window, w.tabs(), {fx.root + "/sub"}));
        QVERIFY(!dropOnEditor(w.window, w.tabs(), {fx.root + "/missing.txt"}));
        QCOMPARE(w.tabs()->count(), 0);
        // the files among a mix are opened
        QVERIFY(dropOnEditor(w.window, w.tabs(), {fx.root + "/sub", fx.root + "/b.txt"}));
        QCOMPARE(w.tabs()->count(), 1);
    }
    void filesFromAnotherRunOpenInTheRunningWindow()
    {
        Folder fx;
        Win w;
        w.window.show();
        w.window.openFolder(fx.root);
        w.window.openExternalFiles({fx.root + "/a.txt", fx.root + "/sub/in.txt", fx.root + "/gone.txt"});
        QCOMPARE(w.tabs()->count(), 2); // the one that is not there is reported, not opened
        QCOMPARE(w.tabs()->tabToolTip(1), fx.root + "/sub/in.txt");
        QCOMPARE(w.window.statusBar()->currentMessage(), QString("Not a file: %1").arg(fx.root + "/gone.txt"));
    }
    void aWindowWithAFolderKeepsItForHandedFiles()
    {
        TestRepo repo;
        repo.write("f.txt", "x\n");
        repo.commitAll("init");
        Folder project;
        Win w;
        w.window.show();
        w.window.openFolder(project.root);
        w.window.openExternalFiles({repo.path() + "/f.txt"});
        auto *model = qobject_cast<QFileSystemModel *>(w.window.findChild<FileTreeView *>("fileTree")->model());
        QCOMPARE(QDir(model->rootPath()).canonicalPath(), project.root); // opened as it is, the folder stays
        QCOMPARE(w.tabs()->count(), 1);
    }
    void aWindowWithNoFolderOpensTheFirstHandedFileInItsRepository()
    {
        TestRepo repo;
        repo.write("dir/f.txt", "x\n");
        repo.commitAll("init");
        Folder other;
        Win w;
        w.window.show();
        w.window.openExternalFiles({repo.path() + "/dir/f.txt", other.root + "/a.txt"});
        auto *model = qobject_cast<QFileSystemModel *>(w.window.findChild<FileTreeView *>("fileTree")->model());
        QCOMPARE(QDir(model->rootPath()).canonicalPath(), QFileInfo(repo.path()).canonicalFilePath()); // its repository, for the first
        QCOMPARE(w.tabs()->count(), 2);                                                                // the second as it is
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

    // ---- files changed or deleted outside PANIC
    void aTabWithoutEditsReadsAChangedFileAgain()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        QVERIFY(writeFile(m_a, "brand new text, longer than before\n"));
        Answerer answer(clickNamed("reloadButton"));
        w.window.checkExternalChanges();
        QCOMPARE(answer.answered(), 1); // a saved tab is asked about too
        QCOMPARE(w.editor(0)->text(), QString("brand new text, longer than before\n"));
        QVERIFY(!w.editor(0)->isModified());
        QVERIFY(w.window.statusBar()->currentMessage().contains("read again"));
    }
    void keepingTheTextOfASavedTabMakesItUnsavedAndIsNotAskedAgain()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        QTest::qWait(50);
        Editor *editor = w.editor(0);
        const QString shown = editor->text();
        QVERIFY(writeFile(m_a, "changed by someone else, and longer\n"));
        Answerer answer(clickNamed("keepButton"));
        w.window.checkExternalChanges();
        QCOMPARE(answer.answered(), 1);
        QCOMPARE(editor->text(), shown);
        QVERIFY(editor->isModified()); // it no longer matches the file
        w.window.checkExternalChanges();
        QCOMPARE(answer.answered(), 1);
        editor->setModified(false);
    }
    void anUnchangedFileIsLeftAlone()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        Editor *editor = w.editor(0);
        editor->setCursorPosition({2, 1});
        w.window.checkExternalChanges();
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{2, 1}));
        QVERIFY(!w.window.statusBar()->currentMessage().contains("read again"));
    }
    void editsAndAChangedFileAskAndKeepMineKeepsThem()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        Editor *editor = w.editor(0);
        editor->widget()->setFocus();
        QTest::keyClick(editor->widget(), Qt::Key_X);
        const QString mine = editor->text();
        QVERIFY(writeFile(m_a, "someone else wrote this\n"));
        Answerer answer(clickNamed("keepButton"));
        w.window.checkExternalChanges();
        QCOMPARE(answer.answered(), 1);
        QCOMPARE(editor->text(), mine);
        QVERIFY(editor->isModified());
        w.window.checkExternalChanges(); // the same change is not asked about again
        QCOMPARE(answer.answered(), 1);
        editor->setModified(false);
    }
    void compareShowsWhatDiffersAndThenTheQuestionComesBack()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        QTest::qWait(50);
        Editor *editor = w.editor(0);
        editor->widget()->setFocus();
        QTest::keyClick(editor->widget(), Qt::Key_X);
        QVERIFY(writeFile(m_a, "one\nTWO\nthree\nfour\n"));
        CompareWatcher watcher;
        int step = 0;
        QList<int> buttonCounts;
        Answerer answer([&step, &buttonCounts](QMessageBox *box) {
            if (box->objectName() != "externalChangeBox")
                return false;
            buttonCounts << box->buttons().size();
            box->findChild<QPushButton *>(step++ == 0 ? "compareButton" : "keepButton")->click();
            return true;
        });
        w.window.checkExternalChanges();
        QCOMPARE(watcher.seen(), 1);
        QCOMPARE(answer.answered(), 2); // compare, then the question again, then keep
        QCOMPARE(buttonCounts, (QList<int>{3, 3})); // the second question has no extra buttons
        QVERIFY(watcher.text().contains("-one\n-TWO\n+xone\n+two\n")); // the disk lines, then yours
        QVERIFY(watcher.text().startsWith("--- On disk\n+++ Your version"));
        QVERIFY(watcher.summary().contains("only on disk"));
        QVERIFY(editor->isModified()); // nothing was decided by looking
        editor->setModified(false);
    }
    void editsAndAChangedFileAskAndReloadTakesTheDisk()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        Editor *editor = w.editor(0);
        editor->widget()->setFocus();
        QTest::keyClick(editor->widget(), Qt::Key_X);
        QVERIFY(writeFile(m_a, "someone else wrote this\n"));
        Answerer answer(clickNamed("reloadButton"));
        w.window.checkExternalChanges();
        QCOMPARE(answer.answered(), 1);
        QCOMPARE(editor->text(), QString("someone else wrote this\n"));
        QVERIFY(!editor->isModified());
    }
    void savingOverANewerFileStillAsksAfterKeepMine()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        Editor *editor = w.editor(0);
        editor->widget()->setFocus();
        QTest::keyClick(editor->widget(), Qt::Key_X);
        QVERIFY(writeFile(m_a, "someone else wrote this\n"));
        {
            Answerer keep(clickNamed("keepButton"));
            w.window.checkExternalChanges();
            QCOMPARE(keep.answered(), 1);
        }
        Answerer cancel(clickStandard(QMessageBox::Cancel));
        w.action("saveAction")->trigger();
        QCOMPARE(cancel.answered(), 1);
        QCOMPARE(slurp(m_a), QByteArray("someone else wrote this\n")); // not overwritten
        editor->setModified(false);
    }
    void aDeletedFileIsFlaggedAndSavingDoesNotBringItBack()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        QVERIFY(QFile::remove(m_a));
        {
            Answerer answer(clickNamed("keepButton"));
            w.window.checkExternalChanges();
            QCOMPARE(answer.answered(), 1);
        }
        QVERIFY(w.tabs()->tabText(0).contains("(deleted)"));
        QCOMPARE(w.editor(0)->text(), QString("one\ntwo\nthree\nfour\n")); // still there
        Answerer answer(clickNamed("keepButton"));
        w.window.checkExternalChanges();
        QCOMPARE(answer.answered(), 0); // asked once
        Answerer cancel(clickStandard(QMessageBox::Cancel));
        cancel.cancelFileDialogs(); // Save offers Save As; the user cancels it
        w.action("saveAction")->trigger();
        QVERIFY(cancel.dialogs() >= 1);
        QVERIFY(!QFileInfo::exists(m_a));
        QVERIFY(w.tabs()->tabText(0).contains("(deleted)"));
    }
    void aDeletedFileCanBeSavedAsAndThenBelongsToTheNewName()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        QVERIFY(QFile::remove(m_a));
        Answerer answer(clickNamed("keepButton"));
        w.window.checkExternalChanges();
        const QString other = QFileInfo(m_a).absolutePath() + "/kept.txt";
        QVERIFY(w.window.saveCurrentAs(other));
        QCOMPARE(slurp(other), QByteArray("one\ntwo\nthree\nfour\n"));
        QVERIFY(!QFileInfo::exists(m_a));
        QCOMPARE(w.tabs()->tabText(0), QString("kept.txt"));
        QVERIFY(QFile::remove(other));
    }
    void closeTabInTheDeletedQuestionGivesTheTextUp()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        QVERIFY(QFile::remove(m_a));
        Answerer answer(clickNamed("closeButton"));
        w.window.checkExternalChanges();
        QCOMPARE(w.tabs()->count(), 0);
    }
    void aDeletedThenRestoredFileIsComparedAgain()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        const QByteArray old = slurp(m_a);
        QVERIFY(QFile::remove(m_a));
        {
            Answerer answer(clickNamed("keepButton"));
            w.window.checkExternalChanges();
        }
        QVERIFY(writeFile(m_a, old + "and a line more\n"));
        Answerer answer(clickNamed("reloadButton"));
        w.window.checkExternalChanges();
        QCOMPARE(answer.answered(), 1);
        QVERIFY(!w.tabs()->tabText(0).contains("(deleted)"));
        QCOMPARE(w.editor(0)->text(), QString::fromUtf8(old + "and a line more\n"));
    }
    void aTabComingToTheFrontChecksItsFile()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        w.window.openFile(m_b);
        QVERIFY(writeFile(m_a, "changed while in the background\n"));
        Answerer answer(clickNamed("reloadButton"));
        w.tabs()->setCurrentIndex(0);
        QTRY_COMPARE(w.editor(0)->text(), QString("changed while in the background\n"));
    }

    void onlyTheTabInFrontAsksTheOthersWaitForTheirTurn()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        w.window.openFile(m_b);
        w.editor(1)->widget()->setFocus();
        QTest::keyClick(w.editor(1)->widget(), Qt::Key_X);
        w.tabs()->setCurrentIndex(0);
        w.editor(0)->widget()->setFocus();
        QTest::keyClick(w.editor(0)->widget(), Qt::Key_X);
        QVERIFY(writeFile(m_a, "a was changed elsewhere\n"));
        QVERIFY(writeFile(m_b, "b was changed elsewhere\n"));
        Answerer answer(clickNamed("keepButton"));
        w.window.checkExternalChanges();
        QCOMPARE(answer.answered(), 1); // a, which is in front
        w.tabs()->setCurrentIndex(1);
        QTRY_COMPARE(answer.answered(), 2); // b asks when it comes to the front
        w.editor(0)->setModified(false);
        w.editor(1)->setModified(false);
    }
    void twoCopiesOfOneFileLeaveOneTabAndTheNewerWins()
    {
        {
            recovery::Store store(recoveryDir());
            QVERIFY(store.lock());
            recovery::Entry older, newer;
            older.id = recovery::Store::newId();
            newer.id = recovery::Store::newId();
            older.path = newer.path = m_a;
            older.text = "old copy\n";
            newer.text = "new copy\n";
            QVERIFY(store.write(older));
            QVERIFY(store.write(newer));
            QFile f(recoveryDir() + "/" + older.id + ".txt");
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(QDateTime::currentDateTime().addSecs(-60), QFileDevice::FileModificationTime));
        }
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        w.window.restoreUnsaved();
        QCOMPARE(w.tabs()->count(), 1);
        QCOMPARE(w.editor(0)->text(), QString("new copy\n"));
        QCOMPARE(recovery::Store(recoveryDir()).readAll().size(), 1);
        w.editor(0)->setModified(false);
    }
    void aCheckoutOutsidePanicIsNoticedWhenGitReports()
    {
        TestRepo repo;
        repo.write("f.txt", "on main\n");
        repo.commitAll("init");
        repo.git({"checkout", "-q", "-b", "other"});
        repo.write("f.txt", "on the other branch, and longer\n");
        repo.commitAll("other");
        repo.git({"checkout", "-q", "main"});
        Win w;
        w.window.show();
        w.window.openFolder(repo.path());
        w.window.openFile(repo.file("f.txt"));
        QCOMPARE(w.editor(0)->text(), QString("on main\n"));
        QTest::qWait(600); // the checks the window makes by itself on opening (and the first git status) are over
        Answerer answer(clickNamed("reloadButton"));
        repo.git({"checkout", "-q", "other"}); // from a terminal, say
        QTRY_COMPARE_WITH_TIMEOUT(w.editor(0)->text(), QString("on the other branch, and longer\n"), 8000);
    }

    void aDeletedFileThatComesBackWhileItHasEditsIsNoLongerMarkedDeleted()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        w.editor(0)->widget()->setFocus();
        QTest::keyClick(w.editor(0)->widget(), Qt::Key_X);
        QVERIFY(QFile::remove(m_a));
        {
            Answerer answer(clickNamed("keepButton"));
            w.window.checkExternalChanges();
            QCOMPARE(answer.answered(), 1);
        }
        QVERIFY(w.tabs()->tabText(0).contains("(deleted)"));
        QVERIFY(writeFile(m_a, "it is back, and different\n"));
        Answerer answer(clickNamed("keepButton")); // the edits and a changed file: asked
        w.window.checkExternalChanges();
        QCOMPARE(answer.answered(), 1);
        QVERIFY(!w.tabs()->tabText(0).contains("(deleted)"));
        w.editor(0)->setModified(false);
    }
    void aFileThatChangedOnlyInSizeIsStillAChange()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        QTest::qWait(50); // the check a new tab makes by itself is over
        const QDateTime before = QFileInfo(m_a).lastModified();
        w.editor(0)->widget()->setFocus();
        QTest::keyClick(w.editor(0)->widget(), Qt::Key_X);
        QVERIFY(writeFile(m_a, "other text, other size\n"));
        {
            QFile f(m_a);
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(before, QFileDevice::FileModificationTime)); // the same time as when it was read
        }
        Answerer cancel(clickStandard(QMessageBox::Cancel));
        w.action("saveAction")->trigger();
        QCOMPARE(cancel.answered(), 1); // the overwrite question
        QCOMPARE(slurp(m_a), QByteArray("other text, other size\n"));
        w.editor(0)->setModified(false);
    }

    // ---- untitled buffers and Save As
    void anUntitledBufferIsNumberedAndHasNoFile()
    {
        Win w;
        w.window.show();
        w.action("newUntitledAction")->trigger();
        w.action("newUntitledAction")->trigger();
        QCOMPARE(w.tabs()->count(), 2);
        QCOMPARE(w.tabs()->tabText(0), QString("Untitled-1"));
        QCOMPARE(w.tabs()->tabText(1), QString("Untitled-2"));
        QVERIFY(!w.editor(1)->isModified());
    }
    void closingAnEmptyUntitledBufferDoesNotAsk()
    {
        Win w;
        w.window.show();
        w.action("newUntitledAction")->trigger();
        emit w.tabs()->tabCloseRequested(0);
        QCOMPARE(w.tabs()->count(), 0);
    }
    void closingAnUntitledBufferThatWasEmptiedAgainDoesNotAsk()
    {
        Win w;
        w.window.show();
        w.action("newUntitledAction")->trigger();
        w.editor(0)->widget()->setFocus();
        QTest::keyClicks(w.editor(0)->widget(), "ab");
        QTest::keyClick(w.editor(0)->widget(), Qt::Key_Backspace);
        QTest::keyClick(w.editor(0)->widget(), Qt::Key_Backspace);
        QVERIFY(w.editor(0)->text().isEmpty());
        QVERIFY(w.editor(0)->isModified()); // edited, though the text is the same again
        Answerer answer(clickStandard(QMessageBox::Cancel)); // would be used if it asked
        emit w.tabs()->tabCloseRequested(0);
        QCOMPARE(answer.answered(), 0);
        QCOMPARE(w.tabs()->count(), 0);
    }
    void closingAnUntitledBufferWithTextAsksAndDiscardDropsIt()
    {
        Win w;
        w.window.show();
        w.action("newUntitledAction")->trigger();
        w.editor(0)->widget()->setFocus();
        QTest::keyClicks(w.editor(0)->widget(), "notes");
        QVERIFY(w.tabs()->tabText(0).contains("Untitled-1"));
        QVERIFY(w.tabs()->tabText(0).endsWith(QChar(0x25CF)));
        Answerer answer(clickStandard(QMessageBox::Discard));
        emit w.tabs()->tabCloseRequested(0);
        QCOMPARE(answer.answered(), 1);
        QCOMPARE(w.tabs()->count(), 0);
    }
    void saveAsNamesAnUntitledBuffer()
    {
        Win w;
        w.window.show();
        w.action("newUntitledAction")->trigger();
        w.editor(0)->widget()->setFocus();
        QTest::keyClicks(w.editor(0)->widget(), "int x;");
        const QString target = QFileInfo(m_a).absolutePath() + "/fresh.cpp";
        QVERIFY(w.window.saveCurrentAs(target));
        QCOMPARE(slurp(target), QByteArray("int x;"));
        QCOMPARE(w.tabs()->tabText(0), QString("fresh.cpp"));
        QCOMPARE(w.tabs()->tabToolTip(0), target);
        QVERIFY(!w.editor(0)->isModified());
        QCOMPARE(w.editor(0)->language(), QString("cpp")); // the language follows the new name
        // It is a file tab now: closing it does not ask, and it is in the session.
        w.window.close();
        QVERIFY(QFile::remove(target));
    }
    void saveAsRefusesAFileThatIsOpenInAnotherTab()
    {
        Win w;
        w.window.show();
        w.window.openFile(m_a);
        w.action("newUntitledAction")->trigger();
        w.editor(1)->widget()->setFocus();
        QTest::keyClicks(w.editor(1)->widget(), "mine");
        Answerer answer([](QMessageBox *box) {
            if (box->windowTitle() != "Save As")
                return false;
            box->button(QMessageBox::Ok)->click();
            return true;
        });
        QVERIFY(!w.window.saveCurrentAs(m_a));
        QCOMPARE(answer.answered(), 1);
        QCOMPARE(slurp(m_a), QByteArray("one\ntwo\nthree\nfour\n"));
        w.editor(1)->setModified(false);
    }
    void saveAsIntoAFolderThatIsNotThereIsRefused()
    {
        Win w;
        w.window.show();
        w.action("newUntitledAction")->trigger();
        w.editor(0)->widget()->setFocus();
        QTest::keyClicks(w.editor(0)->widget(), "mine");
        Answerer answer([](QMessageBox *box) {
            if (box->windowTitle() != "Save As")
                return false;
            box->button(QMessageBox::Ok)->click();
            return true;
        });
        QVERIFY(!w.window.saveCurrentAs(QFileInfo(m_a).absolutePath() + "/no/such/dir/x.txt"));
        QCOMPARE(answer.answered(), 1);
        w.editor(0)->setModified(false);
    }
    void saveAsKeepsTheLineEndingsAndBomOfAFile()
    {
        Win w;
        w.window.show();
        QVERIFY(writeFile(m_a, "\xEF\xBB\xBF" "a\r\nb\r\n"));
        w.window.openFile(m_a);
        const QString copy = QFileInfo(m_a).absolutePath() + "/crlf-copy.txt";
        QVERIFY(w.window.saveCurrentAs(copy));
        QCOMPARE(slurp(copy), QByteArray("\xEF\xBB\xBF" "a\r\nb\r\n"));
        QVERIFY(QFile::remove(copy));
    }

    // ---- unsaved text is kept and comes back
    void closingTheWindowKeepsUnsavedTextWithoutAsking()
    {
        {
            Win w;
            w.window.show();
            w.window.openFolder(m_folder.path());
            w.window.openFile(m_a);
            w.action("newUntitledAction")->trigger();
            w.editor(0)->widget()->setFocus();
            QTest::keyClick(w.editor(0)->widget(), Qt::Key_X);
            w.editor(1)->widget()->setFocus();
            QTest::keyClicks(w.editor(1)->widget(), "scratch notes");
            Answerer none(clickStandard(QMessageBox::Cancel)); // would be used if it asked
            w.window.close();
            QCOMPARE(none.answered(), 0);
            QCOMPARE(slurp(m_a), QByteArray("one\ntwo\nthree\nfour\n")); // nothing was written to the file
        }
        Win again;
        again.window.show();
        again.window.restoreSession();
        again.window.restoreUnsaved();
        QCOMPARE(again.tabs()->count(), 2);
        QString untitled, edited;
        for (int i = 0; i < 2; ++i) {
            QVERIFY(again.editor(i)->isModified());
            (again.tabs()->tabText(i).contains("Untitled") ? untitled : edited) = again.editor(i)->text();
        }
        QCOMPARE(untitled, QString("scratch notes"));
        QVERIFY(edited.contains('x')); // the edit to a.txt is back
        QVERIFY(edited.contains("one"));
        for (int i = 0; i < 2; ++i)
            again.editor(i)->setModified(false);
    }
    void editsToAFileThatIsGoneComeBackAsADeletedTab()
    {
        {
            Win w;
            w.window.show();
            w.window.openFolder(m_folder.path());
            w.window.openFile(m_a);
            w.editor(0)->widget()->setFocus();
            QTest::keyClicks(w.editor(0)->widget(), "precious ");
            w.window.close();
        }
        QVERIFY(QFile::remove(m_a));
        Win again;
        again.window.show();
        again.window.restoreSession(); // the file is gone: the session skips it
        QCOMPARE(again.tabs()->count(), 0);
        Answerer answer(clickNamed("keepButton"));
        again.window.restoreUnsaved();
        QTRY_COMPARE(again.tabs()->count(), 1);
        QVERIFY(again.editor(0)->text().startsWith("precious "));
        QTRY_VERIFY(again.tabs()->tabText(0).contains("(deleted)"));
        again.editor(0)->setModified(false);
    }
    void theTextOfAnUneditedDeletedFileIsKeptToo()
    {
        {
            Win w;
            w.window.show();
            w.window.openFolder(m_folder.path());
            w.window.openFile(m_a);
            QVERIFY(QFile::remove(m_a));
            Answerer answer(clickNamed("keepButton"));
            w.window.checkExternalChanges();
            QCOMPARE(answer.answered(), 1);
            QVERIFY(!w.editor(0)->isModified());
            w.window.close(); // no edits, but the text exists nowhere else
        }
        Win again;
        again.window.show();
        again.window.restoreSession();
        Answerer answer(clickNamed("keepButton"));
        again.window.restoreUnsaved();
        QTRY_COMPARE(again.tabs()->count(), 1);
        QCOMPARE(again.editor(0)->text(), QString("one\ntwo\nthree\nfour\n"));
        QTRY_VERIFY(again.tabs()->tabText(0).contains("(deleted)"));
        again.editor(0)->setModified(false);
    }
    void aFileChangedBetweenRunsIsNoticedWhenItsEditsComeBack()
    {
        {
            Win w;
            w.window.show();
            w.window.openFolder(m_folder.path());
            w.window.openFile(m_a);
            w.editor(0)->widget()->setFocus();
            QTest::keyClicks(w.editor(0)->widget(), "mine ");
            w.window.close();
        }
        QVERIFY(writeFile(m_a, "written by someone else meanwhile\n"));
        Win again;
        again.window.show();
        again.window.restoreSession();
        Answerer answer(clickNamed("keepButton"));
        again.window.restoreUnsaved();
        QTRY_COMPARE(answer.answered(), 1); // it asks before anything can overwrite the newer file
        QVERIFY(again.editor(0)->text().startsWith("mine "));
        again.editor(0)->setModified(false);
    }
    void savingClearsTheRecoveryCopy()
    {
        {
            Win w;
            w.window.show();
            w.window.openFolder(m_folder.path());
            w.window.openFile(m_a);
            w.editor(0)->widget()->setFocus();
            QTest::keyClick(w.editor(0)->widget(), Qt::Key_X);
            w.window.close(); // the copy is written here
        }
        recovery::Store store(recoveryDir());
        QCOMPARE(store.readAll().size(), 1);
        Win other; // the first window is gone, so this one owns the folder
        other.window.show();
        other.window.openFolder(m_folder.path());
        other.window.openFile(m_a);
        other.window.restoreUnsaved();
        QVERIFY(other.editor(0)->isModified());
        other.action("saveAction")->trigger();
        QVERIFY(!other.editor(0)->isModified());
        QCOMPARE(store.readAll().size(), 0);
        QVERIFY(slurp(m_a).contains('x'));
    }
    void closingATabWithDiscardRemovesItsCopy()
    {
        {
            Win w;
            w.window.show();
            w.action("newUntitledAction")->trigger();
            w.editor(0)->widget()->setFocus();
            QTest::keyClicks(w.editor(0)->widget(), "abc");
            w.window.close();
        }
        recovery::Store store(recoveryDir());
        QCOMPARE(store.readAll().size(), 1);
        Win again;
        again.window.show();
        again.window.restoreUnsaved();
        QCOMPARE(again.tabs()->count(), 1);
        Answerer answer(clickStandard(QMessageBox::Discard));
        emit again.tabs()->tabCloseRequested(0);
        QCOMPARE(answer.answered(), 1);
        QCOMPARE(store.readAll().size(), 0);
    }
    void withKeepingTurnedOffClosingAsksAndNothingIsKept()
    {
        Win w;
        w.window.show();
        w.action("keepUnsavedAction")->setChecked(false);
        w.action("newUntitledAction")->trigger();
        w.editor(0)->widget()->setFocus();
        QTest::keyClicks(w.editor(0)->widget(), "abc");
        Answerer answer(clickStandard(QMessageBox::Discard));
        w.window.close();
        QCOMPARE(answer.answered(), 1);
        recovery::Store store(recoveryDir());
        QCOMPARE(store.readAll().size(), 0);
        w.action("keepUnsavedAction")->setChecked(true);
    }
    void cancellingTheQuestionKeepsTheWindowOpen()
    {
        Win w;
        w.window.show();
        w.action("keepUnsavedAction")->setChecked(false);
        w.action("newUntitledAction")->trigger();
        w.editor(0)->widget()->setFocus();
        QTest::keyClicks(w.editor(0)->widget(), "abc");
        {
            Answerer answer(clickStandard(QMessageBox::Cancel));
            QVERIFY(!w.window.close());
            QCOMPARE(answer.answered(), 1);
        }
        QVERIFY(w.window.isVisible());
        w.action("keepUnsavedAction")->setChecked(true);
        w.editor(0)->setModified(false);
    }
    void unsavedTextIsWrittenAfterAFewSecondsWithoutClosing()
    {
        Win w;
        w.window.show();
        w.action("newUntitledAction")->trigger();
        w.editor(0)->widget()->setFocus();
        QTest::keyClicks(w.editor(0)->widget(), "not closed yet");
        recovery::Store store(recoveryDir());
        QVERIFY(store.readAll().isEmpty()); // not at once
        QTRY_COMPARE_WITH_TIMEOUT(store.readAll().size(), 1, 6000);
        QCOMPARE(store.readAll().first().text, QString("not closed yet"));
        // Undoing everything makes the copy go away again.
        w.editor(0)->setModified(false);
        QTRY_COMPARE_WITH_TIMEOUT(store.readAll().size(), 0, 6000);
    }
    void aSecondWindowDoesNotTouchWhatTheFirstOneKeeps()
    {
        recovery::Store store(recoveryDir());
        {
            Win first;
            first.window.show();
            first.action("newUntitledAction")->trigger();
            first.editor(0)->widget()->setFocus();
            QTest::keyClicks(first.editor(0)->widget(), "mine");
            first.window.close();
        }
        Win owner;
        owner.window.show();
        Win second; // the owner holds the folder
        second.window.show();
        second.window.restoreUnsaved();
        QCOMPARE(second.tabs()->count(), 0);
        owner.window.restoreUnsaved();
        QCOMPARE(owner.tabs()->count(), 1);
        owner.editor(0)->setModified(false);
    }
};

QTEST_MAIN(tst_MainWindow)
#include "tst_MainWindow.moc"
