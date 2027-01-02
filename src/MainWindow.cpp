#include "MainWindow.h"
#include "Version.h"

#include "Askpass.h"
#include "BranchDialog.h"
#include "Editor.h"
#include "CommitPanel.h"
#include "ConflictView.h"
#include "DiffView.h"
#include "FileTreeView.h"
#include "FindBar.h"
#include "FindInFilesPanel.h"
#include "GitPanel.h"
#include "HistoryPanel.h"
#include "TerminalPanel.h"
#include "TerminalView.h"
#include "RebaseDialog.h"
#include "RemoteDialogs.h"
#include "Recovery.h"
#include "SessionState.h"
#include "UnifiedDiff.h"
#include "WindowLayout.h"
#include "FileOps.h"
#include "git/PushToRemotes.h"
#include "git/GitCli.h"
#include "git/RepoSession.h"
#include "highlight/Languages.h"

#include <QActionGroup>
#include <QApplication>
#include <QToolButton>
#include <algorithm>
#include <QTimer>
#include <QAction>
#include <QSettings>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QDateTime>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QDialogButtonBox>
#include <QClipboard>
#include <QGuiApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QFileSystemModel>
#include <QFormLayout>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QDesktopServices>
#include <QMenu>
#include <QTabBar>
#include <QUrl>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QTextBlock>
#include <QPlainTextEdit>
#include <QFontDatabase>
#include <QSet>
#include <QStatusBar>
#include <QStringDecoder>
#include <QTabWidget>
#include <QTreeView>
#include <QVBoxLayout>

namespace {
constexpr qint64 kMaxFileBytes = 128 * 1024 * 1024;
constexpr int kBinarySniffBytes = 8192;
const QByteArray kUtf8Bom("\xEF\xBB\xBF", 3);

// Most common line ending in the text ("\n" when there are none). `mixed` is
// set when more than one style is present.
QString detectEol(QStringView text, bool *mixed)
{
    int lf = 0;
    int crlf = 0;
    int cr = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('\r')) {
            if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('\n')) {
                ++crlf;
                ++i;
            } else {
                ++cr;
            }
        } else if (c == QLatin1Char('\n')) {
            ++lf;
        }
    }

    *mixed = (lf > 0) + (crlf > 0) + (cr > 0) > 1;
    if (crlf > 0 && crlf >= lf && crlf >= cr)
        return QStringLiteral("\r\n");
    if (cr > lf && cr > crlf)
        return QStringLiteral("\r");
    return QStringLiteral("\n");
}

QString normalizeEol(QString text)
{
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text;
}

// How a highlight language is named in the status bar.
QString languageTitle(const QString &name)
{
    static const QHash<QString, QString> titles = {{"c", "C"},           {"cpp", "C++"},        {"cmake", "CMake"},
                                                   {"markdown", "Markdown"}, {"python", "Python"}, {"json", "JSON"}};
    return titles.value(name, name);
}

QString eolLabel(const QString &eol)
{
    if (eol == QStringLiteral("\r\n"))
        return QStringLiteral("CRLF");
    if (eol == QStringLiteral("\r"))
        return QStringLiteral("CR");
    return QStringLiteral("LF");
}
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("PANIC");

    m_fileMenu = menuBar()->addMenu("&File");
    QAction *openFolderAction = m_fileMenu->addAction("&Open Folder...");
    QAction *newFileAction = new QAction("&New File...", this);
    newFileAction->setObjectName("newFileAction");
    newFileAction->setShortcut(QKeySequence::New);
    m_fileMenu->insertAction(openFolderAction, newFileAction);
    connect(newFileAction, &QAction::triggered, this, &MainWindow::newFileInDialog);

    QAction *newUntitledAction = new QAction("New &Untitled", this);
    newUntitledAction->setObjectName("newUntitledAction");
    newUntitledAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
    m_fileMenu->insertAction(openFolderAction, newUntitledAction);
    connect(newUntitledAction, &QAction::triggered, this, &MainWindow::newUntitled);
    QAction *openFileAction = new QAction("Open &File...", this);
    openFileAction->setObjectName("openFileAction");
    openFileAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    m_fileMenu->insertAction(openFolderAction, openFileAction);
    connect(openFileAction, &QAction::triggered, this, &MainWindow::chooseFile);
    openFolderAction->setShortcut(QKeySequence::Open);
    connect(openFolderAction, &QAction::triggered, this, &MainWindow::chooseFolder);

    QMenu *editMenu = menuBar()->addMenu("&Edit");
    auto addEditAction = [&](const QString &text, const QString &name, QKeySequence::StandardKey key, auto slot) {
        QAction *action = editMenu->addAction(text);
        action->setObjectName(name);
        action->setShortcut(key);
        connect(action, &QAction::triggered, this, slot);
    };
    addEditAction("&Find...", "findAction", QKeySequence::Find, [this] { showFind(false); });
    addEditAction("Find &Next", "findNextAction", QKeySequence::FindNext, [this] { m_findBar->findNext(); });
    addEditAction("Find &Previous", "findPreviousAction", QKeySequence::FindPrevious, [this] { m_findBar->findPrevious(); });
    addEditAction("&Replace...", "replaceAction", QKeySequence::Replace, [this] { showFind(true); });
    {
        QAction *inFiles = editMenu->addAction("Find in &Files...");
        inFiles->setObjectName("findInFilesAction");
        inFiles->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F));
        connect(inFiles, &QAction::triggered, this, [this] { showFindInFiles(); });
    }

    m_viewMenu = menuBar()->addMenu("&View");
    m_viewMenu->setObjectName("viewMenu");

    createEditorTabs();

    m_recovery = std::make_unique<recovery::Store>(recovery::Store::defaultDir());
    if (!m_recovery->lock())
        m_recovery.reset(); // another PANIC keeps the unsaved text; this one does not touch it
    m_recoveryTimer.setSingleShot(true);
    m_recoveryTimer.setInterval(3000);
    connect(&m_recoveryTimer, &QTimer::timeout, this, &MainWindow::flushRecovery);
    // Back in front: files may have changed while another program was.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive)
            QTimer::singleShot(0, this, [this] { checkAllExternal(true); });
    });
    createFileTree();
    createGitPanel();
    createHistoryDock();
    createTerminalDock();
    createSearchDock();
    createTabActions();

    QMenu *helpMenu = menuBar()->addMenu("&Help");
    QAction *aboutAction = helpMenu->addAction("&About PANIC");
    aboutAction->setObjectName("aboutAction");
    connect(aboutAction, &QAction::triggered, this, [this] {
        QMessageBox::about(this, "About PANIC",
                           QStringLiteral("<b>PANIC</b> %1<br>Push All Now, Ignore Conflicts<br><br>"
                                          "A small, CPU-light IDE with a graphical git UI.")
                               .arg(QStringLiteral(PANIC_VERSION_FULL)));
    });

    resizeDocks({m_filesDock, m_gitDock}, {240, 300}, Qt::Horizontal);

    // Window place, size and docks as they were left; a first start fits the screen.
    QSettings settings(QStringLiteral("PANIC"), QStringLiteral("panic"));
    if (windowlayout::restore(this, settings))
        windowlayout::keepOnScreen(this);
    else
        windowlayout::applyDefault(this);

    statusBar()->showMessage("Open a folder with Ctrl+O");
}

void MainWindow::chooseFolder()
{
    const QString start = m_rootPath.isEmpty() ? QDir::homePath() : m_rootPath;
    const QString dir = QFileDialog::getExistingDirectory(this, "Open Folder", start);
    if (!dir.isEmpty())
        openFolder(dir);
}

void MainWindow::chooseFile()
{
    QString start = m_rootPath;
    if (const Editor *editor = currentEditor()) {
        const QString path = m_files.value(editor).path;
        if (!path.isEmpty())
            start = QFileInfo(path).absolutePath();
    }
    if (start.isEmpty())
        start = QDir::homePath();
    const QString file = QFileDialog::getOpenFileName(this, "Open File", start);
    if (!file.isEmpty())
        openFileInRepo(file);
}

void MainWindow::openFileInRepo(const QString &path)
{
    const QFileInfo info(path);
    if (!info.isFile()) {
        statusBar()->showMessage(QString("Not a file: %1").arg(path), 5000);
        return;
    }
    const QString filePath = info.canonicalFilePath();
    bool switched = false;
    if (m_rootPath.isEmpty() || !fileops::isInside(filePath, m_rootPath)) {
        const QString root = fileops::findRepoRoot(filePath);
        if (!root.isEmpty() && root != m_rootPath) {
            openFolder(root);
            switched = true;
        }
    }
    openFile(filePath);
    if (switched)
        statusBar()->showMessage(QString("Opened repository %1").arg(m_rootPath), 8000);
}

MainWindow::~MainWindow() = default;

void MainWindow::restoreSession()
{
    QSettings settings(QStringLiteral("PANIC"), QStringLiteral("panic"));
    const session::State state = session::load(settings);
    if (!state.folder.isEmpty())
        openFolder(state.folder);
    for (const QString &path : state.files)
        openTextFile(path); // what the session holds were editor tabs
    if (state.current >= 0) {
        const int index = tabIndexForPath(state.files.at(state.current));
        if (index >= 0)
            m_tabs->setCurrentIndex(index);
    }
}

void MainWindow::openFolder(const QString &path)
{
    const QFileInfo info(path);
    if (!info.isDir()) {
        statusBar()->showMessage(QString("Not a folder: %1").arg(path), 5000);
        return;
    }

    m_rootPath = info.canonicalFilePath();
    if (m_terminal)
        m_terminal->setWorkingDirectory(m_rootPath);
    if (m_findInFiles)
        m_findInFiles->setRoot(m_rootPath);
    m_tree->setRootIndex(m_fsModel->setRootPath(m_rootPath));
    m_tree->setDropRoot(m_rootPath);

    const QString name = QFileInfo(m_rootPath).fileName();
    setWindowTitle(QString("%1 - PANIC").arg(name.isEmpty() ? m_rootPath : name));
    statusBar()->showMessage(m_rootPath);

    startRepoSession();
}

void MainWindow::startRepoSession()
{
    closeDiffTab(); // it reads through the old session's runner
    closeSettledConflictTabs(nullptr);
    if (m_history)
        m_history->setRunner(nullptr); // likewise
    // Dropping the old session cancels its running git command and stops watching.
    delete m_session;
    m_baseOid.reset();
    auto cli = std::make_unique<GitCli>(m_rootPath);
    startAskpass();
    if (m_askpass && m_askpass->socketPath().size() > 0) {
        const QString helper = QCoreApplication::applicationDirPath() + QStringLiteral("/panic-askpass");
        if (QFileInfo(helper).isExecutable())
            cli->setAskpass(helper, m_askpass->socketPath());
    }
    m_session = new RepoSession(std::move(cli), this);
    updatePatchViews();
    m_history->setRunner(m_session->runner());
    m_historyStale = true; // the first status load reads it

    connect(m_session, &RepoSession::notARepository, this, [this] {
        m_gitPanel->showMessage("Not a git repository");
        m_commitPanel->hide();
    });
    connect(m_session, &RepoSession::statusReady, this, [this](const GitStatus &status) {
        m_lastStatus = status;
        if (!m_baseOid || *m_baseOid != status.branch.oid) {
            m_baseOid = status.branch.oid; // a commit, checkout or pull: HEAD moved
            refreshChangeBases();
            historyChanged();
        }
        closeSettledConflictTabs(&status);
        checkAllExternal(true); // a checkout, pull or stash may have rewritten open files
        m_gitPanel->showStatus(status);
        updateCommitPanel(status);
        if (m_diffView)
            m_diffView->reload();
    });
    connect(m_session, &RepoSession::failed, this, [this](const GitError &error) {
        m_gitPanel->showMessage(error.message);
        m_commitPanel->hide();
        statusBar()->showMessage(error.message, 8000);
    });
    connect(m_session, &RepoSession::watchLimitReached, this, [this] {
        statusBar()->showMessage(
            "Too many folders to watch, so git status may be out of date. "
            "Refresh with F5 or raise fs.inotify.max_user_watches.",
            8000);
    });

    m_gitPanel->showMessage("Looking for a git repository...");
    m_commitPanel->hide();
    m_commitPanel->hideResult();
    m_commitPanel->setBusy(false);
    loadRememberedRemotes();
    m_session->start();
}

void MainWindow::createEditorTabs()
{
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName("editorTabs");
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setDocumentMode(true);

    connect(m_tabs, &QTabWidget::tabCloseRequested, this, [this](int index) {
        closeTab(index);
    });
    // A tab that comes to the front is checked against the disk (after this signal is over).
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int) {
        QTimer::singleShot(0, this, [this] {
            if (Editor *editor = currentEditor())
                checkExternalChange(editor, true);
        });
    });

    m_cursorLabel = new QLabel(this);
    statusBar()->addPermanentWidget(m_cursorLabel);
    // The language of the text: what the file name gives, or one chosen here.
    m_languageButton = new QToolButton(this);
    m_languageButton->setObjectName("languageButton");
    m_languageButton->setAutoRaise(true);
    m_languageButton->setPopupMode(QToolButton::InstantPopup);
    m_languageButton->setToolTip("Language Mode");
    m_languageMenu = new QMenu(m_languageButton);
    m_languageButton->setMenu(m_languageMenu);
    connect(m_languageMenu, &QMenu::aboutToShow, this, [this] {
        m_languageMenu->clear();
        Editor *editor = currentEditor();
        if (!editor || !editor->canChooseLanguage())
            return;
        auto *group = new QActionGroup(m_languageMenu);
        auto add = [&](const QString &text, const QString &name, const QString &id) {
            QAction *action = m_languageMenu->addAction(text);
            action->setObjectName(id);
            action->setCheckable(true);
            action->setActionGroup(group);
            action->setChecked(editor->languageOverride() == name);
            connect(action, &QAction::triggered, this, [this, editor, name] {
                editor->setLanguageOverride(name);
                QSettings settings(QStringLiteral("PANIC"), QStringLiteral("panic"));
                if (!m_files.value(editor).path.isEmpty()) // an untitled buffer is remembered once it has a name
                    session::setLanguageFor(settings, m_files.value(editor).path, name); // remembered for next time
                updateLanguageButton();
            });
        };
        const QString detected = editor->detectedLanguage();
        add(QStringLiteral("Auto Detect (%1)").arg(detected.isEmpty() ? QStringLiteral("Plain Text") : languageTitle(detected)),
            QString(), "languageAuto");
        m_languageMenu->addSeparator();
        add("Plain Text", Editor::plainTextLanguage(), "languagePlain");
        for (const std::string &name : highlight::languageNames())
            add(languageTitle(QString::fromStdString(name)), QString::fromStdString(name),
                "language_" + QString::fromStdString(name));
    });
    statusBar()->addPermanentWidget(m_languageButton);
    m_languageButton->hide(); // until there is an editor
    m_encodingLabel = new QLabel(this);
    statusBar()->addPermanentWidget(m_encodingLabel);

    m_tabs->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tabs->tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        auto *view = qobject_cast<TerminalView *>(m_tabs->widget(m_tabs->tabBar()->tabAt(pos)));
        if (!view)
            return;
        QMenu menu(this);
        QAction *move = menu.addAction("Move to Terminal Panel");
        move->setObjectName("moveToPanelAction");
        connect(move, &QAction::triggered, this, [this, view] { moveTerminalToPanel(view); });
        QAction *close = menu.addAction("Close");
        close->setObjectName("closeTerminalAction");
        connect(close, &QAction::triggered, this, [this, view] { closeTab(m_tabs->indexOf(view)); });
        menu.exec(m_tabs->tabBar()->mapToGlobal(pos));
    });
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) {
        if (auto *terminal = qobject_cast<TerminalView *>(m_tabs->widget(index)))
            QTimer::singleShot(0, terminal, [terminal] { terminal->setFocus(); });
    });
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) {
        if (auto *view = qobject_cast<DiffView *>(m_tabs->widget(index)); view && view->isPatchFile())
            view->reload(); // the file may have been changed or replaced meanwhile
    });
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) {
        if (const Editor *editor = editorAt(index))
            statusBar()->showMessage(m_files.value(editor).path);
        else
            statusBar()->showMessage(m_rootPath);
        updateEncodingLabel();
        updateCursorLabel();
        updateLanguageButton();
    });

    m_findBar = new FindBar(this);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) { m_findBar->setEditor(editorAt(index)); });
    auto *center = new QWidget(this);
    auto *centerLayout = new QVBoxLayout(center);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(0);
    centerLayout->addWidget(m_tabs, 1);
    centerLayout->addWidget(m_findBar);
    setCentralWidget(center);
}

Editor *MainWindow::editorAt(int index) const
{
    return index >= 0 ? Editor::fromWidget(m_tabs->widget(index)) : nullptr;
}

Editor *MainWindow::currentEditor() const
{
    return editorAt(m_tabs->currentIndex());
}

void MainWindow::updateEncodingLabel()
{
    const Editor *editor = currentEditor();
    if (!editor) {
        m_encodingLabel->clear();
        return;
    }

    const OpenFile file = m_files.value(editor);
    QString text = file.bom ? QStringLiteral("UTF-8 BOM  ") : QStringLiteral("UTF-8  ");
    text += eolLabel(file.eol);
    if (editor->isReadOnly())
        text += QStringLiteral("  read-only");
    m_encodingLabel->setText(text);
}

void MainWindow::updateLanguageButton()
{
    const Editor *editor = currentEditor();
    const bool shown = editor && editor->canChooseLanguage() && !highlight::languageNames().empty();
    m_languageButton->setVisible(shown);
    if (!shown)
        return;
    const QString language = editor->language();
    m_languageButton->setText(language.isEmpty() ? QStringLiteral("Plain Text") : languageTitle(language));
}

void MainWindow::updateCursorLabel()
{
    const Editor *editor = currentEditor();
    if (!editor) {
        m_cursorLabel->clear();
        return;
    }
    const Editor::CursorPosition position = editor->cursorPosition();
    m_cursorLabel->setText(QStringLiteral("Ln %1, Col %2").arg(position.line + 1).arg(position.column + 1));
}

void MainWindow::showFind(bool replace)
{
    Editor *editor = currentEditor();
    if (!editor) {
        statusBar()->showMessage("Open a file to search in it", 5000);
        return;
    }
    m_findBar->setEditor(editor);
    const QString seed = editor->selectedText();
    if (replace)
        m_findBar->openReplace(seed);
    else
        m_findBar->openFind(seed);
}

void MainWindow::createTabActions()
{
    QAction *saveAction = m_fileMenu->addAction("&Save");
    saveAction->setObjectName("saveAction");
    saveAction->setShortcut(QKeySequence::Save);
    connect(saveAction, &QAction::triggered, this, [this] {
        if (Editor *editor = currentEditor())
            saveEditor(editor);
    });

    QAction *saveAsAction = m_fileMenu->addAction("Save &As...");
    saveAsAction->setObjectName("saveAsAction");
    saveAsAction->setShortcut(QKeySequence::SaveAs);
    connect(saveAsAction, &QAction::triggered, this, [this] {
        if (Editor *editor = currentEditor())
            saveEditorAs(editor);
    });

    QAction *keepUnsaved = m_fileMenu->addAction("Keep Unsaved Changes on E&xit");
    keepUnsaved->setObjectName("keepUnsavedAction");
    keepUnsaved->setCheckable(true);
    m_hotExit = QSettings(QStringLiteral("PANIC"), QStringLiteral("panic")).value(QStringLiteral("editor/keepUnsaved"), true).toBool();
    keepUnsaved->setChecked(m_hotExit);
    keepUnsaved->setToolTip("Closing the window keeps unsaved text and brings it back at the next start, instead of asking");
    connect(keepUnsaved, &QAction::toggled, this, [this](bool on) {
        m_hotExit = on;
        QSettings(QStringLiteral("PANIC"), QStringLiteral("panic")).setValue(QStringLiteral("editor/keepUnsaved"), on);
    });

    QAction *closeAction = m_fileMenu->addAction("&Close Tab");
    closeAction->setShortcut(QKeySequence::Close);
    connect(closeAction, &QAction::triggered, this, [this] {
        closeTab(m_tabs->currentIndex());
    });

    m_viewMenu->addSeparator();

    QAction *wrapAction = m_viewMenu->addAction("&Word Wrap");
    wrapAction->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Z));
    wrapAction->setCheckable(true);
    m_wordWrap = QSettings(QStringLiteral("PANIC"), QStringLiteral("panic")).value(QStringLiteral("editor/wordWrap"), false).toBool();
    wrapAction->setChecked(m_wordWrap);
    connect(wrapAction, &QAction::toggled, this, [this](bool on) {
        m_wordWrap = on;
        QSettings(QStringLiteral("PANIC"), QStringLiteral("panic")).setValue(QStringLiteral("editor/wordWrap"), on);
        for (int i = 0; i < m_tabs->count(); ++i) {
            Editor *editor = editorAt(i);
            if (editor && editor->setWordWrap(on) != on && on)
                statusBar()->showMessage(
                    QStringLiteral("%1 is too large to wrap").arg(QFileInfo(m_files.value(editor).path).fileName()), 5000);
        }
    });

    QAction *nextAction = m_viewMenu->addAction("&Next Tab");
    QList<QKeySequence> nextKeys = QKeySequence::keyBindings(QKeySequence::NextChild);
    nextKeys.append(QKeySequence(Qt::CTRL | Qt::Key_PageDown));
    nextAction->setShortcuts(nextKeys);
    connect(nextAction, &QAction::triggered, this, [this] { cycleTab(1); });

    QAction *prevAction = m_viewMenu->addAction("&Previous Tab");
    QList<QKeySequence> prevKeys = QKeySequence::keyBindings(QKeySequence::PreviousChild);
    prevKeys.append(QKeySequence(Qt::CTRL | Qt::Key_PageUp));
    prevAction->setShortcuts(prevKeys);
    connect(prevAction, &QAction::triggered, this, [this] { cycleTab(-1); });
}

int MainWindow::tabIndexForPath(const QString &path) const
{
    if (path.isEmpty())
        return -1; // untitled buffers have no path to match
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (m_files.value(editorAt(i)).path == path)
            return i;
    }
    return -1;
}

void MainWindow::updateTabTitle(Editor *editor)
{
    const int index = m_tabs->indexOf(editor->widget());
    if (index < 0)
        return;

    const OpenFile &file = m_files.value(editor);
    QString title = file.path.isEmpty() ? file.untitled : QFileInfo(file.path).fileName();
    if (file.gone)
        title += QStringLiteral(" (deleted)");
    if (editor->isModified())
        title += QStringLiteral(" \u25CF");
    m_tabs->setTabText(index, title);
}

void MainWindow::refreshChangeBases()
{
    for (auto it = m_files.keyBegin(); it != m_files.keyEnd(); ++it)
        refreshChangeBase(const_cast<Editor *>(*it));
}

// Fetches the file as committed at HEAD and gives it to the editor, which marks
// the lines that differ. A file outside the repository, a new one or one that
// is not valid UTF-8 gets no marks.
void MainWindow::refreshChangeBase(Editor *editor)
{
    if (!editor || !m_session || !m_session->runner())
        return;
    const QString path = m_files.value(editor).path;
    const QString relative = QDir(m_session->root()).relativeFilePath(path);
    if (path.isEmpty() || relative.startsWith(QStringLiteral("../")) || QDir::isAbsolutePath(relative)) {
        editor->setChangeBase(std::nullopt);
        return;
    }
    const QPointer<Editor> guard(editor);
    const std::optional<QString> oid = m_baseOid;
    m_session->runner()->submit(
        [relative](GitBackend &git, std::stop_token stop) { return git.fileAtHead(relative, stop); }, this,
        [this, guard, oid](GitResult<std::optional<QByteArray>> result) {
            if (!guard || !m_files.contains(guard.data()))
                return;
            if (oid != m_baseOid && m_baseOid) // HEAD moved again: a newer fetch is coming
                return;
            std::optional<QString> base;
            if (result && result.value().has_value()) {
                QByteArray bytes = *result.value();
                if (bytes.startsWith(kUtf8Bom))
                    bytes.remove(0, kUtf8Bom.size());
                QStringDecoder decoder(QStringConverter::Utf8);
                const QString text = decoder(bytes);
                if (!decoder.hasError())
                    base = normalizeEol(text);
            }
            guard->setChangeBase(base);
        });
}

static bool isPatchPath(const QString &path)
{
    return path.endsWith(QLatin1String(".patch"), Qt::CaseInsensitive) || path.endsWith(QLatin1String(".diff"), Qt::CaseInsensitive);
}

void MainWindow::openFile(const QString &path)
{
    if (isPatchPath(path) && QFileInfo(path).isFile())
        showPatchFile(path);
    else
        openTextFile(path);
}

void MainWindow::openExternalFiles(const QStringList &paths)
{
    bool first = true;
    for (const QString &path : paths) {
        if (!QFileInfo(path).isFile()) {
            statusBar()->showMessage(QString("Not a file: %1").arg(path), 5000);
            continue;
        }
        if (first && m_rootPath.isEmpty())
            openFileInRepo(path);
        else
            openFile(path);
        first = false;
    }
    raiseAndActivate();
}

void MainWindow::raiseAndActivate()
{
    setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
    // Some desktops (Wayland especially) refuse to let a program take the focus;
    // then the taskbar entry lights up instead.
    QApplication::alert(this, 3000);
}

namespace {
// The files (not folders) a drag carries, as local paths.
QStringList droppedFiles(const QMimeData *mime)
{
    QStringList files;
    for (const QUrl &url : mime->urls()) {
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile() && !files.contains(url.toLocalFile()))
            files << url.toLocalFile();
    }
    return files;
}
} // namespace

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (!droppedFiles(event->mimeData()).isEmpty())
        event->acceptProposedAction();
    else
        QMainWindow::dragEnterEvent(event);
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QStringList files = droppedFiles(event->mimeData());
    if (files.isEmpty()) {
        QMainWindow::dropEvent(event);
        return;
    }
    event->setDropAction(Qt::CopyAction); // nothing is taken from where it was
    event->accept();
    // Wherever it lives, it is opened as it is: the opened folder does not change.
    for (const QString &file : files)
        openFile(file);
}

void MainWindow::openTextFile(const QString &path)
{
    const QFileInfo info(path);
    const QString filePath = info.canonicalFilePath();
    if (filePath.isEmpty() || !info.isFile()) {
        statusBar()->showMessage(QString("Not a file: %1").arg(path), 5000);
        return;
    }

    const int existing = tabIndexForPath(filePath);
    if (existing >= 0) {
        m_tabs->setCurrentIndex(existing);
        return;
    }

    if (info.size() > kMaxFileBytes) {
        statusBar()->showMessage(QString("File too large (over 128 MB): %1").arg(info.fileName()), 5000);
        return;
    }

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        statusBar()->showMessage(QString("Cannot open %1: %2").arg(info.fileName(), file.errorString()), 5000);
        return;
    }
    QByteArray bytes = file.readAll();

    // Keep a UTF-8 BOM out of the editor text, but remember it so saving
    // writes it back.
    const bool hasBom = bytes.startsWith(kUtf8Bom);
    if (hasBom)
        bytes.remove(0, kUtf8Bom.size());

    if (bytes.left(kBinarySniffBytes).contains('\0')) {
        statusBar()->showMessage(QString("Binary file, not opened: %1").arg(info.fileName()), 5000);
        return;
    }

    QStringDecoder decoder(QStringConverter::Utf8);
    const QString text = decoder(bytes);
    if (decoder.hasError()) {
        statusBar()->showMessage(QString("Not valid UTF-8, not opened: %1").arg(info.fileName()), 5000);
        return;
    }

    bool mixedEol = false;
    const QString eol = detectEol(text, &mixedEol);
    const QString normalized = normalizeEol(text);

    OpenFile state;
    state.path = filePath;
    state.eol = eol;
    state.bom = hasBom;
    state.noteDisk(info);
    Editor *editor = addEditor(state, normalized, info.fileName(), true);
    const bool faithful = !editor->isReadOnly();

    if (!faithful) {
        statusBar()->showMessage(
            QString("%1 opened read-only: it has characters the editor cannot save back exactly")
                .arg(info.fileName()), 8000);
    } else if (mixedEol) {
        statusBar()->showMessage(
            QString("%1 has mixed line endings; they will be saved as %2")
                .arg(info.fileName(), eolLabel(eol)), 8000);
    }
}

Editor *MainWindow::addEditor(const OpenFile &file, const QString &text, const QString &tabName, bool focus)
{
    Editor *editor = createEditor();
    editor->setText(text);
    if (!file.path.isEmpty()) {
        editor->setFileName(QFileInfo(file.path).fileName());
        if (editor->canChooseLanguage()) { // the language this file was given by hand last time
            QSettings settings(QStringLiteral("PANIC"), QStringLiteral("panic"));
            const QString chosen = session::languageFor(settings, file.path);
            const std::vector<std::string> known = highlight::languageNames();
            if (chosen == Editor::plainTextLanguage() ||
                std::find(known.begin(), known.end(), chosen.toStdString()) != known.end())
                editor->setLanguageOverride(chosen);
        }
    }
    if (m_wordWrap)
        editor->setWordWrap(true);
    m_files.insert(editor, file);

    // If the editor can't hand the text back unchanged, saving would corrupt
    // the file, so open it read-only instead.
    const bool faithful = editor->text() == text;
    editor->setReadOnly(!faithful);

    connect(editor, &Editor::modifiedChanged, this, [this, editor](bool) {
        updateTabTitle(editor);
        scheduleRecovery(editor);
    });
    connect(editor, &Editor::textChanged, this, [this, editor] { scheduleRecovery(editor); });
    connect(editor, &Editor::cursorPositionChanged, this, [this, editor] {
        if (editor == currentEditor())
            updateCursorLabel();
    });

    refreshChangeBase(editor);

    const int index = m_tabs->addTab(editor->widget(), tabName);
    if (file.path.isEmpty())
        m_tabs->setTabToolTip(index, QStringLiteral("Not saved yet"));
    else
        m_tabs->setTabToolTip(index, faithful ? file.path : file.path + QStringLiteral(" (read-only)"));
    m_tabs->setCurrentIndex(index);
    if (focus)
        editor->widget()->setFocus();
    return editor;
}

bool MainWindow::saveEditor(Editor *editor)
{
    // A copy: the dialogs below run an event loop, and the hash must not be held across it.
    const OpenFile openFile = m_files.value(editor);
    if (openFile.path.isEmpty())
        return saveEditorAs(editor); // never saved: there is no file to write to yet
    const QString path = openFile.path;
    const QFileInfo info(path);

    if (editor->isReadOnly()) {
        statusBar()->showMessage(QString("%1 is read-only").arg(info.fileName()), 5000);
        return false;
    }

    if (!info.exists()) {
        // Deleted outside PANIC. Saving must not quietly bring it back: the choice of
        // where to write goes through Save As (the old name is what it suggests).
        m_files[editor].gone = true;
        updateTabTitle(editor);
        scheduleRecovery(editor);
        statusBar()->showMessage(QString("%1 was deleted from disk").arg(info.fileName()), 8000);
        return saveEditorAs(editor, path);
    }

    if (info.lastModified().toMSecsSinceEpoch() != openFile.mtime || info.size() != openFile.size) {
        const QMessageBox::StandardButton answer = QMessageBox::warning(
            this, "File changed on disk",
            QString("\"%1\" was modified outside PANIC.\n\nOverwrite it with your version?")
                .arg(info.fileName()),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes)
            return false;
    }
    return writeEditorTo(editor, path);
}

bool MainWindow::saveEditorAs(Editor *editor, const QString &suggested)
{
    const OpenFile file = m_files.value(editor);
    QString start = suggested;
    if (start.isEmpty()) {
        QString dir = file.path.isEmpty() ? m_rootPath : QFileInfo(file.path).absolutePath();
        if (dir.isEmpty())
            dir = QDir::homePath();
        start = dir + QLatin1Char('/') + (file.path.isEmpty() ? file.untitled : QFileInfo(file.path).fileName());
    }
    const QString chosen = QFileDialog::getSaveFileName(this, "Save As", start); // asks before replacing a file
    if (chosen.isEmpty())
        return false;
    return writeEditorTo(editor, chosen);
}

bool MainWindow::saveCurrentAs(const QString &path)
{
    Editor *editor = currentEditor();
    return editor && writeEditorTo(editor, path);
}

bool MainWindow::writeEditorTo(Editor *editor, const QString &chosen)
{
    if (editor->isReadOnly()) {
        statusBar()->showMessage(QStringLiteral("This tab is read-only"), 5000);
        return false;
    }
    const QFileInfo target(chosen);
    const QString fileName = target.fileName();
    if (fileName.isEmpty() || target.isDir()) {
        QMessageBox::warning(this, "Save As", QString("\"%1\" is a folder.").arg(QDir::toNativeSeparators(chosen)));
        return false;
    }
    const QString folder = QFileInfo(target.absolutePath()).canonicalFilePath();
    if (folder.isEmpty()) {
        QMessageBox::warning(this, "Save As",
                             QString("The folder \"%1\" does not exist.").arg(QDir::toNativeSeparators(target.absolutePath())));
        return false;
    }
    const QString path = target.exists() ? target.canonicalFilePath() : folder + QLatin1Char('/') + fileName;
    const int other = tabIndexForPath(path);
    if (other >= 0 && editorAt(other) != editor) {
        QMessageBox::warning(this, "Save As", QString("\"%1\" is open in another tab. Close that tab first.").arg(fileName));
        return false;
    }

    const OpenFile openFile = m_files.value(editor);
    QString text = editor->text();
    if (openFile.eol != QStringLiteral("\n"))
        text.replace(QLatin1Char('\n'), openFile.eol);
    QByteArray bytes = text.toUtf8();
    if (openFile.bom)
        bytes.prepend(kUtf8Bom);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        QMessageBox::critical(this, "Save failed",
                              QString("Could not save \"%1\":\n%2").arg(fileName, file.errorString()));
        return false;
    }

    OpenFile &state = m_files[editor];
    const QString oldPath = state.path;
    state.path = path;
    state.untitled.clear();
    state.noteDisk(QFileInfo(path));
    if (oldPath != path) { // named for the first time, or under another name
        QSettings settings(QStringLiteral("PANIC"), QStringLiteral("panic"));
        if (!oldPath.isEmpty())
            session::moveLanguage(settings, oldPath, path);
        else if (editor->canChooseLanguage() && !editor->languageOverride().isEmpty())
            session::setLanguageFor(settings, path, editor->languageOverride());
        editor->setFileName(fileName); // the language follows the new extension
        const int index = m_tabs->indexOf(editor->widget());
        if (index >= 0)
            m_tabs->setTabToolTip(index, path);
        if (editor == currentEditor())
            updateLanguageButton();
        refreshChangeBase(editor);
    }
    editor->setModified(false);
    forgetRecovery(editor);
    updateTabTitle(editor);
    statusBar()->showMessage(QString("Saved %1").arg(path), 3000);
    return true;
}

bool MainWindow::maybeSave(Editor *editor)
{
    const OpenFile file = m_files.value(editor);
    if (!editor->isModified() && !file.gone)
        return true;
    if (file.path.isEmpty() && editor->text().isEmpty())
        return true; // an untitled buffer with nothing in it

    const QString name = file.path.isEmpty() ? file.untitled : QFileInfo(file.path).fileName();
    const QString what = (file.gone && !editor->isModified())
        ? QString("\"%1\" was deleted from disk, and its text is only here.").arg(name)
        : QString("\"%1\" has unsaved changes.").arg(name);
    const QMessageBox::StandardButton answer = QMessageBox::warning(
        this, "Unsaved changes", what,
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);

    if (answer == QMessageBox::Save)
        return saveEditor(editor);
    return answer == QMessageBox::Discard;
}

void MainWindow::showDiff(const GitDiffTarget &target)
{
    if (!m_session || !m_session->runner())
        return;
    if (!m_diffView) {
        m_diffView = new DiffView;
        connect(m_diffView, &QObject::destroyed, this, [this] { m_diffView = nullptr; });
        connect(m_diffView, &DiffView::patchRequested, this,
                [this](DiffView::PatchAction action, const QByteArray &patch, const QString &what) {
                    applyPatchFromDiff(int(action), patch, what);
                });
    }
    int index = m_tabs->indexOf(m_diffView);
    if (index < 0)
        index = m_tabs->addTab(m_diffView, QString());
    if (!m_diffView->hasTarget() || !(m_diffView->target() == target))
        m_diffView->load(m_session->runner(), target);

    if (target.side == GitDiffSide::Commit) {
        m_tabs->setTabText(index, QStringLiteral("Commit %1").arg(target.revision.left(7)));
        m_tabs->setTabToolTip(index, target.revision);
    } else {
        const QString name = QFileInfo(target.path).fileName();
        const bool staged = target.side == GitDiffSide::Staged;
        m_tabs->setTabText(index, QStringLiteral("Diff: %1%2").arg(name, staged ? " (staged)" : ""));
        m_tabs->setTabToolTip(index, target.path);
    }
    m_tabs->setCurrentIndex(index);
}

void MainWindow::runGit(const QString &failure,
                        std::function<GitResult<GitOutput>(GitBackend &, std::stop_token)> work,
                        std::function<void()> onSuccess)
{
    if (!m_session || !m_session->runner())
        return;
    m_session->runner()->submit(std::move(work), this, [this, failure, onSuccess](GitResult<GitOutput> result) {
        if (!result)
            statusBar()->showMessage(QStringLiteral("%1: %2").arg(failure, result.error().message), 8000);
        else if (onSuccess)
            onSuccess();
        if (m_session)
            m_session->refresh(); // the file watcher would notice too, but not at once
    });
}

bool MainWindow::confirmDiscard(const QString &what, const QString &detail)
{
    QMessageBox box(QMessageBox::Warning, what, detail + QStringLiteral("\nThis cannot be undone."),
                    QMessageBox::NoButton, this);
    QPushButton *discard = box.addButton(QStringLiteral("Discard"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel); // Enter must not destroy work
    box.exec();
    return box.clickedButton() == discard;
}

void MainWindow::applyPatchFromDiff(int actionValue, const QByteArray &patch, const QString &what)
{
    switch (static_cast<DiffView::PatchAction>(actionValue)) {
    case DiffView::PatchAction::Stage:
        runGit(QStringLiteral("Could not stage the %1").arg(what), [patch](GitBackend &git, std::stop_token stop) {
            return git.applyToIndex(patch, GitPatchDirection::Apply, stop);
        });
        break;
    case DiffView::PatchAction::Unstage:
        runGit(QStringLiteral("Could not unstage the %1").arg(what), [patch](GitBackend &git, std::stop_token stop) {
            return git.applyToIndex(patch, GitPatchDirection::Reverse, stop);
        });
        break;
    case DiffView::PatchAction::Apply:
        runGit(
            QStringLiteral("Could not apply the %1").arg(what),
            [patch](GitBackend &git, std::stop_token stop) {
                return git.applyToWorktree(patch, GitPatchDirection::Apply, stop);
            },
            [this, patch] { reloadAfterPatch(patch); });
        break;
    case DiffView::PatchAction::Discard:
        if (!confirmDiscard(QStringLiteral("Discard %1?").arg(what == QLatin1String("hunk") ? QStringLiteral("this hunk")
                                                                                              : QStringLiteral("the selected %1").arg(what)),
                            what == QLatin1String("hunk") ? QStringLiteral("The hunk will be removed from the file.")
                                                          : QStringLiteral("The %1 will be taken out of the file.").arg(what)))
            return;
        runGit(QStringLiteral("Could not discard the %1").arg(what), [patch](GitBackend &git, std::stop_token stop) {
            return git.applyToWorktree(patch, GitPatchDirection::Reverse, stop);
        });
        break;
    }
}

void MainWindow::showPatchFile(const QString &path)
{
    const QString filePath = QFileInfo(path).canonicalFilePath();
    if (filePath.isEmpty() || !QFileInfo(filePath).isFile()) {
        statusBar()->showMessage(QString("Not a file: %1").arg(path), 5000);
        return;
    }
    DiffView *view = m_patchViews.value(filePath);
    if (!view) {
        view = new DiffView;
        m_patchViews.insert(filePath, view);
        connect(view, &DiffView::patchRequested, this,
                [this](DiffView::PatchAction action, const QByteArray &patch, const QString &what) {
                    applyPatchFromDiff(int(action), patch, what);
                });
        connect(view, &DiffView::patchTaskRequested, this,
                [this](DiffView::PatchTask task, const QByteArray &patch, const QString &name) {
                    applyPatchTask(int(task), patch, name);
                });
        connect(view, &DiffView::editAsTextRequested, this, [this](const QString &file) { openTextFile(file); });
        view->setPatchApplyEnabled(m_session && m_session->runner());
        view->showPatchFile(filePath);
        const int index = m_tabs->addTab(view, QStringLiteral("Patch: %1").arg(QFileInfo(filePath).fileName()));
        m_tabs->setTabToolTip(index, filePath);
    } else {
        view->reload(); // it may have changed since it was last looked at
    }
    m_tabs->setCurrentIndex(m_tabs->indexOf(view));
}

void MainWindow::updatePatchViews()
{
    const bool enabled = m_session && m_session->runner();
    for (const QPointer<DiffView> &view : std::as_const(m_patchViews)) {
        if (view)
            view->setPatchApplyEnabled(enabled);
    }
}

void MainWindow::closePatchTab(int index)
{
    auto *view = qobject_cast<DiffView *>(m_tabs->widget(index));
    if (!view)
        return;
    m_tabs->removeTab(index);
    m_patchViews.remove(view->patchPath());
    delete view;
}

// After a patch changed files, tabs that show them read them again (unless they have
// unsaved edits: those are told apart and left alone, like after Replace All).
void MainWindow::reloadAfterPatch(const QByteArray &patch)
{
    if (!m_session)
        return;
    const diff::Parsed parsed = diff::parse(std::string_view(patch.constData(), size_t(patch.size())));
    QStringList paths;
    for (const diff::File &file : parsed.files) {
        for (const std::string &name : {file.newPath, file.oldPath}) {
            if (!name.empty())
                paths << m_session->root() + QLatin1Char('/') + QString::fromStdString(name);
        }
    }
    reloadFiles(paths);
}

void MainWindow::applyPatchTask(int taskValue, const QByteArray &patch, const QString &name)
{
    if (!m_session || !m_session->runner()) {
        statusBar()->showMessage("Open a folder with a git repository to apply a patch", 5000);
        return;
    }
    const auto task = static_cast<DiffView::PatchTask>(taskValue);
    const bool check = task == DiffView::PatchTask::Check;
    const GitPatchTarget target = task == DiffView::PatchTask::ApplyAndStage ? GitPatchTarget::Both : GitPatchTarget::Worktree;
    const GitPatchDirection direction = task == DiffView::PatchTask::Revert ? GitPatchDirection::Reverse : GitPatchDirection::Apply;
    const QString verb = check ? "check" : task == DiffView::PatchTask::Revert ? "revert" : "apply";

    m_session->runner()->submit(
        [patch, target, direction, check](GitBackend &git, std::stop_token stop) {
            return git.applyPatch(patch, target, direction, check, stop);
        },
        this,
        [this, name, task, check, verb, patch](GitResult<GitOutput> result) {
            if (!result) {
                // git says which file and line did not fit: too long for the status bar
                auto *box = new QMessageBox(QMessageBox::Warning, QStringLiteral("Patch"),
                                            QStringLiteral("Cannot %1 %2.").arg(verb, name), QMessageBox::Ok, this);
                box->setObjectName("patchErrorBox");
                box->setDetailedText(result.error().message);
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
                return;
            }
            if (check) {
                statusBar()->showMessage(QStringLiteral("%1 applies cleanly").arg(name), 8000);
                return;
            }
            statusBar()->showMessage(QStringLiteral("%1 %2").arg(task == DiffView::PatchTask::Revert ? "Reverted" : "Applied", name), 8000);
            reloadAfterPatch(patch);
            if (m_session)
                m_session->refresh();
        });
}

void MainWindow::updateCommitPanel(const GitStatus &status)
{
    int staged = 0;
    int conflicts = 0;
    for (const GitStatusEntry &entry : status.entries) {
        if (entry.unmerged)
            ++conflicts;
        else if (!entry.untracked && entry.index != GitFileState::Unmodified)
            ++staged;
    }
    const bool canAmend = !status.branch.oid.isEmpty();
    const bool published = canAmend && !status.branch.upstream.isEmpty() && status.branch.ahead == 0;
    m_commitPanel->setState(staged, canAmend, published, conflicts, status.merging);
    m_commitPanel->show();
}

bool MainWindow::confirmDirtyTree(const QString &action)
{
    int changed = 0;
    for (const GitStatusEntry &entry : m_lastStatus.entries)
        changed += entry.untracked ? 0 : 1; // new files never get in the way of a switch
    if (changed == 0)
        return true;
    QMessageBox box(QMessageBox::Warning, action,
                    QStringLiteral("%1 file(s) have changes that are not committed.\n"
                                   "Git will refuse if they are in the way, and may carry them over if not.")
                        .arg(changed),
                    QMessageBox::NoButton, this);
    QPushButton *go = box.addButton(QStringLiteral("Go on"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == go;
}

GitJob MainWindow::runBranchCommand(const QString &heading,
                                    std::function<GitResult<GitOutput>(GitBackend &, std::stop_token)> work,
                                    std::function<void(const GitResult<GitOutput> &)> after,
                                    const QString &noOutput)
{
    if (!m_session || !m_session->runner())
        return {};
    return m_session->runner()->submit(std::move(work), this,
                                [this, heading, noOutput, after = std::move(after)](GitResult<GitOutput> result) {
        if (result) {
            const GitOutput &out = result.value();
            QString details = out.stdoutText.trimmed();
            if (!out.stderrText.trimmed().isEmpty())
                details += (details.isEmpty() ? QString() : QStringLiteral("\n")) + out.stderrText.trimmed();
            if (details.isEmpty())
                details = noOutput;
            m_commitPanel->showResult(true, heading, details);
            statusBar()->showMessage(heading, 5000);
        } else if (result.error().kind == GitErrorKind::Cancelled) {
            statusBar()->showMessage(QStringLiteral("Cancelled"), 5000);
        } else {
            const GitError &error = result.error();
            QString details = error.stderrText.trimmed().isEmpty() ? error.message : error.stderrText.trimmed();
            QString title = heading + QStringLiteral(" failed");
            switch (error.kind) {
            case GitErrorKind::MergeConflict:
                title = QStringLiteral("Merge stopped on conflicts");
                details += QStringLiteral("\n\nFix the files under Merge Conflicts, stage them and commit, or abort the merge.");
                break;
            case GitErrorKind::RebaseConflict:
                title = QStringLiteral("Rebase stopped on conflicts");
                details += QStringLiteral("\n\nFix the files under Merge Conflicts and stage them, then press Continue. "
                                          "Skip leaves this commit out. Abort puts everything back.");
                break;
            case GitErrorKind::AuthFailed:
                details += QStringLiteral("\n\nThe remote did not accept the sign-in. Check your SSH key or password and try again.");
                break;
            case GitErrorKind::PushRejected:
                details += QStringLiteral("\n\nThe remote has commits you do not have. Pull first. "
                                          "If you rewrote commits on purpose, use the arrow next to Push: Force push (with lease).");
                break;
            case GitErrorKind::NotFastForward:
                details += QStringLiteral("\n\nYour branch and the remote branch have both moved on.");
                break;
            default:
                break;
            }
            m_commitPanel->showResult(false, title, details);
        }
        if (after)
            after(result);
        if (result.ok())
            historyChanged(); // branches, tags and fetched commits show in the graph
        if (m_session)
            m_session->refresh();
    });
}

void MainWindow::runRemote(const QString &busyText, const QString &heading,
                           std::function<GitResult<GitOutput>(GitBackend &, std::stop_token)> work,
                           std::function<void(const GitResult<GitOutput> &)> after, const QString &noOutput)
{
    if (m_remoteBusy || !m_session || !m_session->runner())
        return;
    m_remoteBusy = true;
    m_gitPanel->setBusy(busyText);
    m_remoteJob = runBranchCommand(
        heading, std::move(work),
        [this, after = std::move(after)](const GitResult<GitOutput> &result) {
            m_remoteBusy = false;
            m_remoteJob = GitJob();
            m_gitPanel->setBusy(QString());
            if (after)
                after(result);
        },
        noOutput);
}

void MainWindow::fetchRemotes()
{
    runRemote(QStringLiteral("Fetching\u2026"), QStringLiteral("Fetched"),
              [](GitBackend &git, std::stop_token stop) { return git.fetch(QString(), stop); }, {},
              QStringLiteral("Nothing new on the remotes."));
}

void MainWindow::pullBranch(GitPullMode mode)
{
    runRemote(
        QStringLiteral("Pulling\u2026"), QStringLiteral("Pulled"),
        [mode](GitBackend &git, std::stop_token stop) { return git.pull(mode, stop); },
        [this, mode](const GitResult<GitOutput> &result) {
            if (result || mode != GitPullMode::FastForwardOnly || result.error().kind != GitErrorKind::NotFastForward)
                return;
            QMessageBox box(QMessageBox::Question, QStringLiteral("Merge the remote changes?"),
                            QStringLiteral("Your branch and the remote branch each have commits the other lacks, "
                                           "so a pull cannot just move forward.\n\n"
                                           "Merge the remote branch into yours? This makes a merge commit."),
                            QMessageBox::NoButton, this);
            QPushButton *merge = box.addButton(QStringLiteral("Merge"), QMessageBox::AcceptRole);
            box.addButton(QMessageBox::Cancel);
            box.setDefaultButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() == merge)
                pullBranch(GitPullMode::Merge);
        });
}

void MainWindow::pushBranch(bool forceWithLease)
{
    if (m_remoteBusy || !m_session || !m_session->runner())
        return;
    struct Plan {
        QList<GitBranch> branches;
        QList<GitRemote> remotes;
    };
    m_session->runner()->submit(
        [](GitBackend &git, std::stop_token stop) -> GitResult<Plan> {
            GitResult<QList<GitBranch>> branches = git.branches(stop);
            if (!branches)
                return branches.error();
            GitResult<QList<GitRemote>> remotes = git.remotes(stop);
            if (!remotes)
                return remotes.error();
            return Plan{branches.value(), remotes.value()};
        },
        this,
        [this, forceWithLease](GitResult<Plan> plan) {
            if (!plan) {
                if (plan.error().kind != GitErrorKind::Cancelled)
                    statusBar()->showMessage(QStringLiteral("Could not read the branches: %1").arg(plan.error().message), 8000);
                return;
            }
            const GitBranch *current = nullptr;
            for (const GitBranch &b : plan.value().branches) {
                if (b.current && !b.remote)
                    current = &b;
            }
            if (!current) {
                statusBar()->showMessage(QStringLiteral("Switch to a branch first: there is nothing to push from a detached HEAD"), 8000);
                return;
            }
            const QString name = current->name;

            if (current->upstream.isEmpty()) {
                PublishDialog dialog(name, plan.value().remotes, this);
                if (dialog.exec() != QDialog::Accepted)
                    return;
                const QString remote = dialog.remote();
                const QString url = dialog.newRemoteUrl();
                runRemote(QStringLiteral("Publishing\u2026"), QStringLiteral("Published %1").arg(name),
                          [remote, url, name](GitBackend &git, std::stop_token stop) -> GitResult<GitOutput> {
                              if (!url.isEmpty()) {
                                  GitResult<GitOutput> added = git.addRemote(remote, url, stop);
                                  if (!added)
                                      return added;
                              }
                              return git.push(remote, name, name, true, false, stop);
                          });
                return;
            }
            if (current->upstreamRemote.isEmpty() || current->upstreamRemote == QLatin1String(".")) {
                statusBar()->showMessage(QStringLiteral("%1 follows a local branch, not a remote one").arg(name), 8000);
                return;
            }
            const QString remote = current->upstreamRemote;
            const QString target = current->upstreamBranch.isEmpty() ? name : current->upstreamBranch;
            if (forceWithLease) {
                QMessageBox box(QMessageBox::Warning, QStringLiteral("Force push %1?").arg(name),
                                QStringLiteral("This replaces %1/%2 with your %3.\n"
                                               "Commits that are only there will be lost for anyone who has not fetched them.\n\n"
                                               "Git refuses if somebody pushed since your last fetch.")
                                    .arg(remote, target, name),
                                QMessageBox::NoButton, this);
                QPushButton *force = box.addButton(QStringLiteral("Force push"), QMessageBox::DestructiveRole);
                box.addButton(QMessageBox::Cancel);
                box.setDefaultButton(QMessageBox::Cancel);
                box.exec();
                if (box.clickedButton() != force)
                    return;
            }
            runRemote(QStringLiteral("Pushing\u2026"), forceWithLease ? QStringLiteral("Force pushed %1").arg(name)
                                                                      : QStringLiteral("Pushed %1").arg(name),
                      [remote, name, target, forceWithLease](GitBackend &git, std::stop_token stop) {
                          return git.push(remote, name, target, false, forceWithLease, stop);
                      });
        });
}

void MainWindow::pushToRemotes(bool useRemembered)
{
    if (m_remoteBusy || !m_session || !m_session->runner())
        return;
    struct Plan {
        QList<GitBranch> branches;
        QList<GitRemote> remotes;
        QStringList remembered;
    };
    m_session->runner()->submit(
        [](GitBackend &git, std::stop_token stop) -> GitResult<Plan> {
            GitResult<QList<GitBranch>> branches = git.branches(stop);
            if (!branches)
                return branches.error();
            GitResult<QList<GitRemote>> remotes = git.remotes(stop);
            if (!remotes)
                return remotes.error();
            GitResult<QStringList> remembered = git.rememberedPushRemotes(stop);
            return Plan{branches.value(), remotes.value(), remembered ? remembered.value() : QStringList()};
        },
        this,
        [this, useRemembered](GitResult<Plan> plan) {
            if (!plan) {
                if (plan.error().kind != GitErrorKind::Cancelled)
                    statusBar()->showMessage(QStringLiteral("Could not read the branches: %1").arg(plan.error().message), 8000);
                return;
            }
            const GitBranch *current = nullptr;
            for (const GitBranch &b : plan.value().branches) {
                if (b.current && !b.remote)
                    current = &b;
            }
            if (!current) {
                statusBar()->showMessage(QStringLiteral("Switch to a branch first: there is nothing to push from a detached HEAD"), 8000);
                return;
            }
            if (plan.value().remotes.isEmpty()) {
                statusBar()->showMessage(QStringLiteral("No remotes yet: use Publish to add one"), 8000);
                return;
            }
            const QString name = current->name;
            // What was chosen last time, minus remotes that have been removed since.
            QStringList remembered;
            for (const QString &r : plan.value().remembered) {
                for (const GitRemote &known : plan.value().remotes) {
                    if (known.name == r)
                        remembered << r;
                }
            }
            QStringList chosen;
            bool force = false;
            if (useRemembered && !remembered.isEmpty()) {
                chosen = remembered;
            } else {
                PushToDialog dialog(name, plan.value().remotes, remembered, this);
                if (dialog.exec() != QDialog::Accepted)
                    return;
                chosen = dialog.selectedRemotes();
                force = dialog.forceWithLease();
                if (chosen != remembered) { // remember it for next time
                    const QStringList toSave = chosen;
                    m_gitPanel->setQuickPushRemotes(toSave);
                    m_session->runner()->submit(
                        [toSave](GitBackend &git, std::stop_token stop) { return git.setRememberedPushRemotes(toSave, stop); },
                        this, [](GitResult<GitOutput>) {});
                }
            }
            if (force) {
                QMessageBox box(QMessageBox::Warning, QStringLiteral("Force push %1?").arg(name),
                                QStringLiteral("This replaces %1 on %2 with yours.\n"
                                               "Commits that are only there will be lost for anyone who has not fetched them.\n\n"
                                               "Git refuses on a remote where somebody pushed since your last fetch.")
                                    .arg(name, chosen.join(QStringLiteral(", "))),
                                QMessageBox::NoButton, this);
                QPushButton *go = box.addButton(QStringLiteral("Force push"), QMessageBox::DestructiveRole);
                box.addButton(QMessageBox::Cancel);
                box.setDefaultButton(QMessageBox::Cancel);
                box.exec();
                if (box.clickedButton() != go)
                    return;
            }
            // Where the branch goes on each remote: where it already follows, or its own name.
            QList<GitPushTarget> targets;
            bool upstreamGiven = !current->upstream.isEmpty();
            for (const QString &remote : chosen) {
                GitPushTarget t;
                t.remote = remote;
                const bool tracked = remote == current->upstreamRemote && !current->upstreamBranch.isEmpty();
                t.branch = tracked ? current->upstreamBranch : name;
                if (!upstreamGiven) { // the first remote becomes what the branch follows
                    t.setUpstream = true;
                    upstreamGiven = true;
                }
                targets << t;
            }
            const QString remotesText = chosen.join(QStringLiteral(", "));
            runRemote(QStringLiteral("Pushing to %1\u2026").arg(remotesText),
                      QStringLiteral("Pushed %1 to %2").arg(name, remotesText),
                      [name, targets, force](GitBackend &git, std::stop_token stop) {
                          return ::pushToRemotes(git, name, targets, force, stop);
                      });
        });
}

bool MainWindow::confirmAction(const QString &title, const QString &detail, const QString &button)
{
    QMessageBox box(QMessageBox::Warning, title, detail, QMessageBox::NoButton, this);
    QPushButton *go = box.addButton(button, QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == go;
}

void MainWindow::openRemotes()
{
    if (!m_session || !m_session->runner())
        return;
    m_session->runner()->submit(
        [](GitBackend &git, std::stop_token stop) { return git.remotes(stop); }, this,
        [this](GitResult<QList<GitRemote>> result) {
            if (!result) {
                if (result.error().kind != GitErrorKind::Cancelled)
                    statusBar()->showMessage(QStringLiteral("Could not read the remotes: %1").arg(result.error().message), 8000);
                return;
            }
            auto *dialog = new RemotesDialog(result.value(), this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            QPointer<RemotesDialog> guard(dialog);
            // After every change: show the list as it is now, and the pick of one-click remotes.
            auto after = [this, guard](const GitResult<GitOutput> &) {
                loadRememberedRemotes();
                if (!m_session || !m_session->runner())
                    return;
                m_session->runner()->submit([](GitBackend &git, std::stop_token stop) { return git.remotes(stop); }, this,
                                            [guard](GitResult<QList<GitRemote>> now) {
                                                if (guard && now)
                                                    guard->setRemotes(now.value());
                                            });
            };
            connect(dialog, &RemotesDialog::addRequested, this, [this, after](const QString &name, const QString &url) {
                runBranchCommand(QStringLiteral("Added remote %1").arg(name),
                                 [name, url](GitBackend &git, std::stop_token stop) { return git.addRemote(name, url, stop); },
                                 after);
            });
            connect(dialog, &RemotesDialog::renameRequested, this, [this, after](const QString &from, const QString &to) {
                runBranchCommand(QStringLiteral("Renamed remote %1 to %2").arg(from, to),
                                 [from, to](GitBackend &git, std::stop_token stop) { return git.renameRemote(from, to, stop); },
                                 after);
            });
            connect(dialog, &RemotesDialog::setUrlRequested, this, [this, after](const QString &name, const QString &url) {
                runBranchCommand(QStringLiteral("Changed the address of %1").arg(name),
                                 [name, url](GitBackend &git, std::stop_token stop) { return git.setRemoteUrl(name, url, stop); },
                                 after);
            });
            connect(dialog, &RemotesDialog::addPushUrlRequested, this, [this, after](const QString &name, const QString &url) {
                runBranchCommand(QStringLiteral("Added a push address to %1").arg(name),
                                 [name, url](GitBackend &git, std::stop_token stop) { return git.addPushUrl(name, url, stop); },
                                 after);
            });
            connect(dialog, &RemotesDialog::setPushUrlRequested, this,
                    [this, after](const QString &name, const QString &from, const QString &to) {
                        runBranchCommand(QStringLiteral("Changed a push address of %1").arg(name),
                                         [name, from, to](GitBackend &git, std::stop_token stop) {
                                             return git.setPushUrl(name, from, to, stop);
                                         },
                                         after);
                    });
            connect(dialog, &RemotesDialog::removePushUrlRequested, this, [this, after](const QString &name, const QString &url) {
                runBranchCommand(QStringLiteral("Removed a push address of %1").arg(name),
                                 [name, url](GitBackend &git, std::stop_token stop) { return git.removePushUrl(name, url, stop); },
                                 after);
            });
            connect(dialog, &RemotesDialog::removeRequested, this, [this, after](const QString &name) {
                if (!confirmAction(QStringLiteral("Remove %1?").arg(name),
                                   QStringLiteral("Git forgets the remote %1 and its remote branches here. "
                                                  "Nothing is deleted on the server.")
                                       .arg(name),
                                   QStringLiteral("Remove")))
                    return;
                runBranchCommand(QStringLiteral("Removed remote %1").arg(name),
                                 [name](GitBackend &git, std::stop_token stop) { return git.removeRemote(name, stop); }, after);
            });
            dialog->open();
        });
}

void MainWindow::openTags()
{
    if (!m_session || !m_session->runner())
        return;
    struct Plan {
        QList<GitTag> tags;
        QList<GitRemote> remotes;
    };
    m_session->runner()->submit(
        [](GitBackend &git, std::stop_token stop) -> GitResult<Plan> {
            GitResult<QList<GitTag>> tags = git.tags(stop);
            if (!tags)
                return tags.error();
            GitResult<QList<GitRemote>> remotes = git.remotes(stop);
            if (!remotes)
                return remotes.error();
            return Plan{tags.value(), remotes.value()};
        },
        this,
        [this](GitResult<Plan> plan) {
            if (!plan) {
                if (plan.error().kind != GitErrorKind::Cancelled)
                    statusBar()->showMessage(QStringLiteral("Could not read the tags: %1").arg(plan.error().message), 8000);
                return;
            }
            auto *dialog = new TagsDialog(plan.value().tags, plan.value().remotes, this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            QPointer<TagsDialog> guard(dialog);
            auto after = [this, guard](const GitResult<GitOutput> &) {
                if (!m_session || !m_session->runner())
                    return;
                m_session->runner()->submit([](GitBackend &git, std::stop_token stop) { return git.tags(stop); }, this,
                                            [guard](GitResult<QList<GitTag>> now) {
                                                if (guard && now)
                                                    guard->setTags(now.value());
                                            });
            };
            connect(dialog, &TagsDialog::createRequested, this, [this, after](const QString &name, const QString &message) {
                runBranchCommand(QStringLiteral("Created tag %1").arg(name),
                                 [name, message](GitBackend &git, std::stop_token stop) {
                                     return git.createTag(name, message, QString(), stop);
                                 },
                                 after);
            });
            connect(dialog, &TagsDialog::deleteRequested, this, [this, after](const QString &name) {
                if (!confirmAction(QStringLiteral("Delete tag %1?").arg(name),
                                   QStringLiteral("The tag %1 is removed here. Copies on remotes stay.").arg(name),
                                   QStringLiteral("Delete")))
                    return;
                runBranchCommand(QStringLiteral("Deleted tag %1").arg(name),
                                 [name](GitBackend &git, std::stop_token stop) { return git.deleteTag(name, stop); }, after);
            });
            // Talking to a remote can take a while: close the dialog so the Cancel button is reachable.
            connect(dialog, &TagsDialog::pushRequested, this, [this, guard](const QString &remote, const QString &tag) {
                if (m_remoteBusy) {
                    statusBar()->showMessage(QStringLiteral("Another remote command is still running"), 5000);
                    return;
                }
                runRemote(QStringLiteral("Pushing tags\u2026"),
                          tag.isEmpty() ? QStringLiteral("Pushed all tags to %1").arg(remote)
                                        : QStringLiteral("Pushed tag %1 to %2").arg(tag, remote),
                          [remote, tag](GitBackend &git, std::stop_token stop) { return git.pushTags(remote, tag, stop); });
                if (guard)
                    guard->accept();
            });
            connect(dialog, &TagsDialog::fetchRequested, this, [this, guard](const QString &remote) {
                if (m_remoteBusy) {
                    statusBar()->showMessage(QStringLiteral("Another remote command is still running"), 5000);
                    return;
                }
                runRemote(QStringLiteral("Fetching tags\u2026"), QStringLiteral("Fetched tags from %1").arg(remote),
                          [remote](GitBackend &git, std::stop_token stop) { return git.fetchTags(remote, stop); }, {},
                          QStringLiteral("No new tags."));
                if (guard)
                    guard->accept();
            });
            dialog->open();
        });
}

void MainWindow::loadRememberedRemotes()
{
    m_gitPanel->setQuickPushRemotes({});
    if (!m_session || !m_session->runner())
        return;
    m_session->runner()->submit(
        [](GitBackend &git, std::stop_token stop) { return git.rememberedPushRemotes(stop); }, this,
        [this](GitResult<QStringList> saved) {
            if (saved)
                m_gitPanel->setQuickPushRemotes(saved.value());
        });
}

void MainWindow::startAskpass()
{
    if (m_askpass)
        return;
    m_askpass = new AskpassServer(this);
    m_askpass->setHandler([this](const QString &prompt) -> std::optional<QString> {
        if (askpass::isYesNoPrompt(prompt)) {
            const auto answer = QMessageBox::question(this, QStringLiteral("Unknown remote computer"), prompt,
                                                      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            return answer == QMessageBox::Yes ? QStringLiteral("yes") : QStringLiteral("no");
        }
        bool ok = false;
        const QString text = QInputDialog::getText(
            this, QStringLiteral("Git needs you to sign in"), prompt,
            askpass::isSecretPrompt(prompt) ? QLineEdit::Password : QLineEdit::Normal, QString(), &ok);
        return ok ? std::optional<QString>(text) : std::nullopt;
    });
    if (!m_askpass->start()) {
        delete m_askpass; // git then fails with a sign-in error instead of asking
        m_askpass = nullptr;
    }
}

void MainWindow::openBranches()
{
    if (!m_session || !m_session->runner())
        return;
    m_session->runner()->submit(
        [](GitBackend &git, std::stop_token stop) { return git.branches(stop); }, this,
        [this](GitResult<QList<GitBranch>> result) {
            if (!result) {
                if (result.error().kind != GitErrorKind::Cancelled)
                    statusBar()->showMessage(QStringLiteral("Could not list branches: %1").arg(result.error().message), 8000);
                return;
            }
            auto *dialog = new BranchDialog(result.value(), this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            connect(dialog, &BranchDialog::switchRequested, this, [this](const QString &name) {
                if (!confirmDirtyTree(QStringLiteral("Switch to %1").arg(name)))
                    return;
                runBranchCommand(QStringLiteral("Switched to %1").arg(name),
                                 [name](GitBackend &git, std::stop_token stop) { return git.checkout(name, stop); });
            });
            connect(dialog, &BranchDialog::createRequested, this,
                    [this](const QString &name, const QString &start, bool switchAfter) {
                        if (switchAfter && !confirmDirtyTree(QStringLiteral("Switch to %1").arg(name)))
                            return;
                        runBranchCommand(switchAfter ? QStringLiteral("Created %1 and switched to it").arg(name)
                                                     : QStringLiteral("Created %1").arg(name),
                                         [name, start, switchAfter](GitBackend &git, std::stop_token stop) {
                                             return git.createBranch(name, start, switchAfter, stop);
                                         });
                    });
            connect(dialog, &BranchDialog::mergeRequested, this,
                    [this](const QString &branch, GitMergeMode mode, const QString &message) {
                        if (!confirmDirtyTree(QStringLiteral("Merge %1").arg(branch)))
                            return;
                        runBranchCommand(QStringLiteral("Merged %1").arg(branch),
                                         [branch, mode, message](GitBackend &git, std::stop_token stop) {
                                             return git.merge(branch, mode, message, stop);
                                         });
                    });
            connect(dialog, &BranchDialog::rebaseRequested, this, [this](const QString &onto) { startRebase(onto); });
            connect(dialog, &BranchDialog::deleteRequested, this, [this](const QString &name) { deleteBranch(name); });
            dialog->open();
        });
}

void MainWindow::deleteBranch(const QString &name)
{
    runBranchCommand(
        QStringLiteral("Deleted %1").arg(name),
        [name](GitBackend &git, std::stop_token stop) { return git.deleteBranch(name, false, stop); },
        [this, name](const GitResult<GitOutput> &result) {
            if (result || !result.error().stderrText.contains(QLatin1String("not fully merged")))
                return;
            QMessageBox box(QMessageBox::Warning, QStringLiteral("Delete %1?").arg(name),
                            QStringLiteral("%1 has commits that are not in any other branch.\n"
                                           "They will be hard to find again.").arg(name),
                            QMessageBox::NoButton, this);
            QPushButton *force = box.addButton(QStringLiteral("Delete anyway"), QMessageBox::DestructiveRole);
            box.addButton(QMessageBox::Cancel);
            box.setDefaultButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() == force)
                runBranchCommand(QStringLiteral("Deleted %1").arg(name),
                                 [name](GitBackend &git, std::stop_token stop) { return git.deleteBranch(name, true, stop); });
        });
}

void MainWindow::abortMerge()
{
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Abort the merge?"),
                    QStringLiteral("Files go back to how they were before the merge started.\n"
                                   "Conflict fixes you made are lost."),
                    QMessageBox::NoButton, this);
    QPushButton *abort = box.addButton(QStringLiteral("Abort merge"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != abort)
        return;
    runBranchCommand(QStringLiteral("Merge aborted"),
                     [](GitBackend &git, std::stop_token stop) { return git.abortMerge(stop); });
}

void MainWindow::startRebase(const QString &onto)
{
    if (!m_session || !m_session->runner())
        return;
    if (m_lastStatus.merging || m_lastStatus.rebase.active) {
        QMessageBox::information(this, QStringLiteral("Rebase"),
                                 QStringLiteral("Finish or abort the merge or rebase that is waiting first."));
        return;
    }
    const QString branch = m_lastStatus.branch.head;
    if (branch.isEmpty())
        return;
    // Commits beyond the ones not yet pushed are on the remote already.
    const int unpushed = m_lastStatus.branch.upstream.isEmpty() ? -1 : m_lastStatus.branch.ahead;
    m_session->runner()->submit(
        [onto](GitBackend &git, std::stop_token stop) { return git.rebaseCommits(onto, stop); }, this,
        [this, onto, branch, unpushed](GitResult<QList<GitCommit>> result) {
            if (!result) {
                if (result.error().kind != GitErrorKind::Cancelled)
                    QMessageBox::warning(this, QStringLiteral("Rebase"), result.error().message);
                return;
            }
            const QList<GitCommit> commits = result.value();
            const int pushed = unpushed < 0 ? 0 : std::max(0, int(commits.size()) - unpushed);
            auto *dialog = new RebaseDialog(branch, onto, commits, pushed, this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            connect(dialog, &QDialog::accepted, this, [this, dialog, onto] {
                const QList<GitRebaseStep> steps = dialog->steps();
                const bool plain = dialog->isPlain();
                runBranchCommand(QStringLiteral("Rebased onto %1").arg(onto),
                                 [onto, steps, plain](GitBackend &git, std::stop_token stop) {
                                     return plain ? git.rebase(onto, stop) : git.rebaseInteractive(onto, steps, stop);
                                 });
            });
            dialog->open();
        });
}

void MainWindow::abortRebase()
{
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Abort the rebase?"),
                    QStringLiteral("The branch goes back to how it was before the rebase started.\n"
                                   "Conflict fixes you made are lost."),
                    QMessageBox::NoButton, this);
    QPushButton *abort = box.addButton(QStringLiteral("Abort rebase"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != abort)
        return;
    runBranchCommand(QStringLiteral("Rebase aborted"),
                     [](GitBackend &git, std::stop_token stop) { return git.rebaseAbort(stop); });
}

void MainWindow::startCommit(const QString &message, bool amend, std::optional<NewIdentity> identity)
{
    if (!m_session || !m_session->runner())
        return;
    m_commitPanel->hideResult();
    m_commitPanel->setBusy(true);
    m_session->runner()->submit(
        [message, amend, identity](GitBackend &git, std::stop_token stop) -> GitResult<GitOutput> {
            if (identity) {
                if (GitResult<GitOutput> r = git.setIdentity(identity->name, identity->email, identity->global, stop); !r)
                    return r;
            }
            return git.commit(message, amend, stop);
        },
        this,
        [this, message, amend](GitResult<GitOutput> result) { finishCommit(result, message, amend); });
}

void MainWindow::finishCommit(const GitResult<GitOutput> &result, const QString &message, bool amend)
{
    m_commitPanel->setBusy(false);
    if (result) {
        // Hooks print to stderr, git's own summary goes to stdout.
        const GitOutput &out = result.value();
        QString details = out.stderrText.trimmed();
        if (!details.isEmpty() && !out.stdoutText.trimmed().isEmpty())
            details += QStringLiteral("\n\n");
        details += out.stdoutText.trimmed();
        m_commitPanel->showResult(true, amend ? QStringLiteral("Amended") : QStringLiteral("Committed"), details);
        m_commitPanel->clearAfterCommit();
        statusBar()->showMessage(amend ? QStringLiteral("Amended the last commit")
                                       : QStringLiteral("Committed"),
                                 5000);
        if (m_session)
            m_session->refresh();
        return;
    }

    const GitError &error = result.error();
    if (error.kind == GitErrorKind::Cancelled)
        return;
    if (error.kind == GitErrorKind::IdentityMissing) {
        if (const std::optional<NewIdentity> identity = askIdentity()) {
            startCommit(message, amend, identity);
            return;
        }
        m_commitPanel->showResult(false, QStringLiteral("Not committed"),
                                  QStringLiteral("Git needs your name and email to make a commit."));
        return;
    }
    m_commitPanel->showResult(false, amend ? QStringLiteral("Amend failed") : QStringLiteral("Commit failed"),
                              error.stderrText.trimmed().isEmpty() ? error.message : error.stderrText.trimmed());
    if (m_session)
        m_session->refresh(); // a hook may have changed files
}

std::optional<MainWindow::NewIdentity> MainWindow::askIdentity()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Who are you?"));
    auto *form = new QFormLayout(&dialog);
    form->addRow(new QLabel(QStringLiteral("Git puts a name and an email on every commit,\nand has none for you yet."), &dialog));
    auto *name = new QLineEdit(&dialog);
    auto *email = new QLineEdit(&dialog);
    auto *global = new QCheckBox(QStringLiteral("Use for all my repositories"), &dialog);
    global->setChecked(true);
    form->addRow(QStringLiteral("Name"), name);
    form->addRow(QStringLiteral("Email"), email);
    form->addRow(global);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    QPushButton *save = buttons->addButton(QStringLiteral("Save and commit"), QDialogButtonBox::AcceptRole);
    save->setEnabled(false);
    form->addRow(buttons);
    auto check = [=] {
        save->setEnabled(!name->text().trimmed().isEmpty() && email->text().contains(QLatin1Char('@'))
                         && !name->text().startsWith(QLatin1Char('-')) && !email->text().startsWith(QLatin1Char('-')));
    };
    connect(name, &QLineEdit::textChanged, &dialog, check);
    connect(email, &QLineEdit::textChanged, &dialog, check);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return std::nullopt;
    return NewIdentity{name->text().trimmed(), email->text().trimmed(), global->isChecked()};
}

void MainWindow::showConflict(const QString &path)
{
    if (!m_session || !m_session->runner() || path.isEmpty())
        return;
    GitConflictKind kind = GitConflictKind::BothModified;
    for (const GitStatusEntry &entry : m_lastStatus.entries)
        if (entry.unmerged && entry.path == path)
            kind = entry.conflict;
    ConflictView *view = m_conflictViews.value(path);
    int index = view ? m_tabs->indexOf(view) : -1;
    if (!view) {
        view = new ConflictView;
        m_conflictViews.insert(path, view);
        connect(view, &QObject::destroyed, this, [this, path] { m_conflictViews.remove(path); });
        connect(view, &ConflictView::resolved, this, [this](const QString &resolvedPath) {
            statusBar()->showMessage(QStringLiteral("Settled %1").arg(resolvedPath), 5000);
            if (m_session)
                m_session->refresh();
        });
        view->setRebasing(m_lastStatus.rebase.active);
        view->load(m_session->runner(), m_session->root(), path, kind);
        index = m_tabs->addTab(view, QString());
    }
    m_tabs->setTabText(index, QStringLiteral("Resolve: %1").arg(QFileInfo(path).fileName()));
    m_tabs->setTabToolTip(index, path);
    m_tabs->setCurrentIndex(index);
}

void MainWindow::closeSettledConflictTabs(const GitStatus *status)
{
    const QList<QString> paths = m_conflictViews.keys();
    for (const QString &path : paths) {
        bool stillInConflict = false;
        if (status) {
            for (const GitStatusEntry &entry : status->entries)
                stillInConflict = stillInConflict || (entry.unmerged && entry.path == path);
        }
        if (stillInConflict)
            continue;
        if (ConflictView *view = m_conflictViews.value(path)) {
            m_tabs->removeTab(m_tabs->indexOf(view));
            delete view; // the destroyed() connection drops it from the hash
        }
    }
}

void MainWindow::closeDiffTab()
{
    if (!m_diffView)
        return;
    m_tabs->removeTab(m_tabs->indexOf(m_diffView));
    delete m_diffView; // the destroyed() connection clears the pointer
}

bool MainWindow::closeTab(int index)
{
    if (m_diffView && m_tabs->widget(index) == m_diffView) {
        closeDiffTab();
        return true;
    }
    if (auto *terminal = qobject_cast<TerminalView *>(m_tabs->widget(index))) {
        m_tabs->removeTab(index);
        terminal->deleteLater(); // hangs up its shell
        return true;
    }
    if (auto *view = qobject_cast<DiffView *>(m_tabs->widget(index)); view && view->isPatchFile()) {
        closePatchTab(index);
        return true;
    }
    if (auto *conflictView = qobject_cast<ConflictView *>(m_tabs->widget(index))) {
        m_tabs->removeTab(index);
        delete conflictView;
        return true;
    }
    Editor *editor = editorAt(index);
    if (!editor || !maybeSave(editor))
        return false;

    discardTab(editor);
    return true;
}

void MainWindow::discardTab(Editor *editor)
{
    forgetRecovery(editor);
    const int index = m_tabs->indexOf(editor->widget());
    if (index >= 0)
        m_tabs->removeTab(index);
    m_recoveryDirty.remove(editor);
    m_files.remove(editor);
    delete editor->widget(); // takes the Editor with it
}

void MainWindow::cycleTab(int step)
{
    const int count = m_tabs->count();
    if (count < 2)
        return;
    m_tabs->setCurrentIndex((m_tabs->currentIndex() + step + count) % count);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // Unsaved text is kept in the recovery store and comes back at the next start,
    // unless that is turned off (or it cannot be written: then the old question).
    const bool keep = m_hotExit && m_recovery;
    for (int i = 0; i < m_tabs->count(); ++i) {
        Editor *editor = editorAt(i);
        if (!editor)
            continue;
        if (keep && needsRecovery(editor) && writeRecovery(editor))
            continue;
        if (!editor->isModified() && !m_files.value(editor).gone)
            continue;

        m_tabs->setCurrentIndex(i);
        if (!maybeSave(editor)) {
            event->ignore();
            return;
        }
    }
    m_recoveryTimer.stop();
    if (!keep) { // everything was saved or given up: nothing is left to bring back
        for (int i = 0; i < m_tabs->count(); ++i) {
            if (Editor *editor = editorAt(i))
                forgetRecovery(editor);
        }
    }
    QSettings settings(QStringLiteral("PANIC"), QStringLiteral("panic"));
    windowlayout::save(this, settings);

    session::State state;
    state.folder = m_rootPath;
    for (int i = 0; i < m_tabs->count(); ++i) {
        const QString path = m_files.value(editorAt(i)).path;
        if (path.isEmpty())
            continue; // a diff, a conflict or a new file with no name
        if (i == m_tabs->currentIndex())
            state.current = int(state.files.size());
        state.files.append(path);
    }
    session::save(settings, state);
    event->accept();
}

void MainWindow::createFileTree()
{
    m_fsModel = new QFileSystemModel(this);
    m_fsModel->setReadOnly(true);
    m_fsModel->setFilter(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);

    setAcceptDrops(true); // files dropped on the editor area open as tabs
    m_tree = new FileTreeView;
    m_tree->setObjectName("fileTree");
    m_tree->setModel(m_fsModel);
    m_tree->setUniformRowHeights(true);
    m_tree->sortByColumn(0, Qt::AscendingOrder);
    m_tree->setHeaderHidden(true);
    for (int col = 1; col < m_fsModel->columnCount(); ++col)
        m_tree->hideColumn(col);

    connect(m_tree, &QTreeView::activated, this, [this](const QModelIndex &index) {
        if (!m_fsModel->isDir(index))
            openFile(m_fsModel->filePath(index));
    });

    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree, &QWidget::customContextMenuRequested, this, &MainWindow::showTreeMenu);

    // F2 and Delete work while the tree has focus.
    m_treeRename = new QAction("Rename...", m_tree);
    m_treeRename->setObjectName("renameAction");
    m_treeRename->setShortcut(QKeySequence(Qt::Key_F2));
    m_treeRename->setShortcutContext(Qt::WidgetShortcut);
    m_tree->addAction(m_treeRename);
    connect(m_treeRename, &QAction::triggered, this, &MainWindow::renameSelected);
    m_treeTrash = new QAction("Move to Trash...", m_tree);
    m_treeTrash->setObjectName("trashAction");
    m_treeTrash->setShortcut(QKeySequence::Delete);
    m_treeTrash->setShortcutContext(Qt::WidgetShortcut);
    m_tree->addAction(m_treeTrash);
    connect(m_treeTrash, &QAction::triggered, this, &MainWindow::trashSelected);
    // Copy, Cut and Paste speak the file managers' clipboard, so files can go to
    // and come from other programs; dragging does the same with the mouse.
    m_treeCopy = new QAction("Copy", m_tree);
    m_treeCopy->setObjectName("treeCopyAction");
    m_treeCopy->setShortcut(QKeySequence::Copy);
    m_treeCopy->setShortcutContext(Qt::WidgetShortcut);
    m_tree->addAction(m_treeCopy);
    connect(m_treeCopy, &QAction::triggered, this, [this] { copySelectedToClipboard(false); });
    m_treeCut = new QAction("Cut", m_tree);
    m_treeCut->setObjectName("treeCutAction");
    m_treeCut->setShortcut(QKeySequence::Cut);
    m_treeCut->setShortcutContext(Qt::WidgetShortcut);
    m_tree->addAction(m_treeCut);
    connect(m_treeCut, &QAction::triggered, this, [this] { copySelectedToClipboard(true); });
    m_treePaste = new QAction("Paste", m_tree);
    m_treePaste->setObjectName("treePasteAction");
    m_treePaste->setShortcut(QKeySequence::Paste);
    m_treePaste->setShortcutContext(Qt::WidgetShortcut);
    m_tree->addAction(m_treePaste);
    connect(m_treePaste, &QAction::triggered, this, &MainWindow::pasteIntoTree);
    connect(m_tree, &FileTreeView::pathsDropped, this, &MainWindow::transferPaths);
    auto syncTreeActions = [this] {
        const bool has = m_tree->currentIndex().isValid();
        m_treeRename->setEnabled(has);
        m_treeTrash->setEnabled(has);
        m_treeCopy->setEnabled(has);
        m_treeCut->setEnabled(has);
    };
    connect(m_tree->selectionModel(), &QItemSelectionModel::currentChanged, this, syncTreeActions);
    syncTreeActions();

    m_filesDock = new QDockWidget("Files", this);
    m_filesDock->setObjectName("filesDock");
    m_filesDock->setWidget(m_tree);
    addDockWidget(Qt::LeftDockWidgetArea, m_filesDock);

    m_viewMenu->addAction(m_filesDock->toggleViewAction());
}

QString MainWindow::askName(const QString &title, const QString &label, const QString &initial)
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, title, label, QLineEdit::Normal, initial, &ok);
    return ok ? name : QString();
}

// A folder row is its own target; a file row targets the folder it is in; no
// row (empty space) targets the opened folder.
QString MainWindow::treeTargetDir() const
{
    const QModelIndex index = m_tree->currentIndex();
    if (!index.isValid())
        return m_rootPath;
    const QString path = m_fsModel->filePath(index);
    return m_fsModel->isDir(index) ? path : QFileInfo(path).absolutePath();
}

// With the tree focused the tree decides; otherwise the folder of the file in
// the current tab, then the opened folder.
QString MainWindow::newFileTargetDir() const
{
    if (m_tree->hasFocus() && !m_rootPath.isEmpty())
        return treeTargetDir();
    if (const Editor *editor = currentEditor()) {
        const QString path = m_files.value(editor).path;
        if (!path.isEmpty())
            return QFileInfo(path).absolutePath();
    }
    return m_rootPath;
}

void MainWindow::newFileInDialog()
{
    newFileIn(newFileTargetDir());
}

void MainWindow::newFileIn(const QString &dir)
{
    if (dir.isEmpty()) {
        statusBar()->showMessage("Open a folder first (Ctrl+O)", 5000);
        return;
    }
    const QString name = askName("New File", QString("Name of the new file in %1:").arg(QDir::toNativeSeparators(dir)));
    if (name.isEmpty())
        return;
    const fileops::Result made = fileops::createFile(dir, name);
    if (!made.ok()) {
        QMessageBox::warning(this, "New File", made.error);
        return;
    }
    m_tree->expand(m_fsModel->index(dir));
    openTextFile(made.path);
}

void MainWindow::newFolderIn(const QString &dir)
{
    if (dir.isEmpty()) {
        statusBar()->showMessage("Open a folder first (Ctrl+O)", 5000);
        return;
    }
    const QString name = askName("New Folder", QString("Name of the new folder in %1:").arg(QDir::toNativeSeparators(dir)));
    if (name.isEmpty())
        return;
    const fileops::Result made = fileops::createFolder(dir, name);
    if (!made.ok()) {
        QMessageBox::warning(this, "New Folder", made.error);
        return;
    }
    m_tree->expand(m_fsModel->index(dir));
    statusBar()->showMessage(QString("Created %1").arg(name), 5000);
}

void MainWindow::renameSelected()
{
    const QModelIndex index = m_tree->currentIndex();
    if (!index.isValid())
        return;
    const QString path = m_fsModel->filePath(index);
    const QString oldName = QFileInfo(path).fileName();
    const QString name = askName("Rename", QString("New name for %1:").arg(oldName), oldName);
    if (name.isEmpty() || name == oldName)
        return;
    const fileops::Result renamed = fileops::rename(path, name);
    if (!renamed.ok()) {
        QMessageBox::warning(this, "Rename", renamed.error);
        return;
    }
    retargetOpenFiles(path, renamed.path);
}

void MainWindow::retargetOpenFiles(const QString &from, const QString &to)
{
    // Tabs showing the file (or files inside a renamed or moved folder) follow it.
    for (int i = 0; i < m_tabs->count(); ++i) {
        Editor *editor = editorAt(i);
        if (!editor)
            continue;
        OpenFile &open = m_files[editor];
        if (open.path.isEmpty() || !fileops::isInside(open.path, from))
            continue;
        const QString oldPath = open.path;
        open.path = fileops::retarget(open.path, from, to);
        {
            QSettings settings(QStringLiteral("PANIC"), QStringLiteral("panic"));
            session::moveLanguage(settings, oldPath, open.path);
        }
        const QString fileName = QFileInfo(open.path).fileName();
        editor->setFileName(fileName); // the language follows the new extension
        if (editor == currentEditor())
            updateLanguageButton();
        m_tabs->setTabToolTip(i, open.path);
        updateTabTitle(editor);
    }
    refreshChangeBases();
}

void MainWindow::transferPaths(const QStringList &paths, const QString &dir, bool move)
{
    QStringList failures;
    QString first;
    int done = 0;
    for (const QString &path : paths) {
        const fileops::Result result = move ? fileops::moveInto(path, dir) : fileops::copyInto(path, dir);
        if (!result.ok()) {
            failures << result.error;
            continue;
        }
        if (result.path == path)
            continue; // a move into the folder it is in
        if (move)
            retargetOpenFiles(path, result.path);
        if (first.isEmpty())
            first = result.path;
        ++done;
    }
    if (!failures.isEmpty()) {
        QMessageBox box(QMessageBox::Warning, move ? "Move" : "Copy",
                        QString("%1 of %2 could not be %3.").arg(failures.size()).arg(paths.size()).arg(move ? "moved" : "copied"),
                        QMessageBox::Ok, this);
        box.setObjectName("transferErrorBox");
        box.setDetailedText(failures.join(QLatin1Char('\n')));
        box.exec();
    }
    if (done > 0) {
        const QModelIndex target = m_fsModel->index(dir);
        if (target.isValid())
            m_tree->expand(target);
        if (!first.isEmpty()) {
            const QModelIndex moved = m_fsModel->index(first);
            if (moved.isValid())
                m_tree->setCurrentIndex(moved);
        }
        statusBar()->showMessage(QString("%1 %2 to %3")
                                     .arg(move ? "Moved" : "Copied")
                                     .arg(done == 1 ? QFileInfo(first).fileName() : QString("%1 items").arg(done))
                                     .arg(QFileInfo(dir).fileName()),
                                 5000);
    }
}

void MainWindow::copySelectedToClipboard(bool cut)
{
    const QStringList paths = m_tree->selectedPaths();
    if (paths.isEmpty())
        return;
    QGuiApplication::clipboard()->setMimeData(FileTreeView::clipboardData(paths, cut));
    statusBar()->showMessage(QString("%1 %2").arg(cut ? "Cut" : "Copied").arg(paths.size() == 1 ? QFileInfo(paths.first()).fileName() : QString("%1 items").arg(paths.size())), 3000);
}

void MainWindow::pasteIntoTree()
{
    bool cut = false;
    const QStringList paths = FileTreeView::pathsFrom(QGuiApplication::clipboard()->mimeData(), &cut);
    if (paths.isEmpty()) {
        statusBar()->showMessage("Nothing to paste: no files on the clipboard", 3000);
        return;
    }
    const QString dir = treeTargetDir();
    if (dir.isEmpty()) {
        statusBar()->showMessage("Open a folder first (Ctrl+O)", 5000);
        return;
    }
    transferPaths(paths, dir, cut);
    if (cut)
        QGuiApplication::clipboard()->clear(); // what was cut is where it belongs now
}

void MainWindow::closeFilesUnder(const QString &path)
{
    for (int i = m_tabs->count() - 1; i >= 0; --i) {
        Editor *editor = editorAt(i);
        if (!editor || m_files.value(editor).path.isEmpty() || !fileops::isInside(m_files.value(editor).path, path))
            continue;
        discardTab(editor);
    }
}

void MainWindow::trashSelected()
{
    const QModelIndex index = m_tree->currentIndex();
    if (!index.isValid())
        return;
    const QString path = m_fsModel->filePath(index);
    const QString name = QFileInfo(path).fileName();
    bool unsaved = false;
    for (int i = 0; i < m_tabs->count(); ++i) {
        const Editor *editor = editorAt(i);
        if (editor && editor->isModified() && fileops::isInside(m_files.value(editor).path, path))
            unsaved = true;
    }
    QString detail = m_fsModel->isDir(index) ? "The folder and everything in it go to the trash."
                                             : "The file goes to the trash.";
    if (unsaved)
        detail += " Unsaved changes in open tabs are lost.";
    if (!confirmAction(QString("Move %1 to the trash?").arg(name), detail, "Move to Trash"))
        return;
    const fileops::Result gone = fileops::moveToTrash(path);
    if (!gone.ok()) {
        QMessageBox::warning(this, "Move to Trash", gone.error);
        return;
    }
    closeFilesUnder(path);
    statusBar()->showMessage(QString("Moved %1 to the trash").arg(name), 5000);
}

void MainWindow::showTreeMenu(const QPoint &pos)
{
    const QModelIndex index = m_tree->indexAt(pos);
    if (index.isValid()) {
        m_tree->setCurrentIndex(index);
    } else {
        m_tree->clearSelection();
        m_tree->setCurrentIndex(QModelIndex());
    }

    QMenu menu;
    const bool haveRoot = !m_rootPath.isEmpty();
    QAction *newFile = menu.addAction("New File...");
    newFile->setObjectName("treeNewFile");
    newFile->setEnabled(haveRoot);
    const QString dir = treeTargetDir(); // fixed now: focus moves while the menu is open
    connect(newFile, &QAction::triggered, this, [this, dir] { newFileIn(dir); });
    QAction *newFolder = menu.addAction("New Folder...");
    newFolder->setObjectName("treeNewFolder");
    newFolder->setEnabled(haveRoot);
    connect(newFolder, &QAction::triggered, this, [this, dir] { newFolderIn(dir); });
    menu.addSeparator();
    menu.addAction(m_treeCut);
    menu.addAction(m_treeCopy);
    QAction *paste = menu.addAction("Paste");
    paste->setObjectName("treePaste");
    paste->setEnabled(haveRoot && !FileTreeView::pathsFrom(QGuiApplication::clipboard()->mimeData()).isEmpty());
    connect(paste, &QAction::triggered, this, [this, dir] {
        bool cut = false;
        const QStringList paths = FileTreeView::pathsFrom(QGuiApplication::clipboard()->mimeData(), &cut);
        transferPaths(paths, dir, cut);
        if (cut)
            QGuiApplication::clipboard()->clear();
    });
    menu.addSeparator();
    menu.addAction(m_treeRename);
    menu.addAction(m_treeTrash);
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

void MainWindow::addTerminalTab(TerminalView *view)
{
    view->setPassThroughShortcuts(m_terminalKeys);
    const int index = m_tabs->addTab(view, TerminalPanel::label(view));
    m_tabs->setTabIcon(index, QIcon::fromTheme("utilities-terminal"));
    connect(view, &TerminalView::titleChanged, this, [this, view] {
        const int i = m_tabs->indexOf(view);
        if (i >= 0)
            m_tabs->setTabText(i, TerminalPanel::label(view));
    });
    connect(view, &TerminalView::closeRequested, this, [this, view] { closeTab(m_tabs->indexOf(view)); });
    connect(view, &TerminalView::urlRequested, this, [](const QUrl &url) { QDesktopServices::openUrl(url); });
    connect(view, &TerminalView::fileRequested, this, &MainWindow::openFromTerminal);
    m_tabs->setCurrentIndex(index);
    view->setFocus();
}

void MainWindow::moveTerminalToPanel(TerminalView *view)
{
    const int index = m_tabs->indexOf(view);
    if (index < 0)
        return;
    disconnect(view, nullptr, this, nullptr);
    m_tabs->removeTab(index);
    m_terminal->adopt(view); // first, so that showing the panel does not start a shell of its own
    m_terminalDock->show();
    m_terminalDock->raise();
}

void MainWindow::openFromTerminal(const QString &path, int line, int column)
{
    openTextFile(path); // it names a line, so it is text
    const int index = tabIndexForPath(QFileInfo(path).canonicalFilePath());
    if (index < 0)
        return;
    m_tabs->setCurrentIndex(index);
    Editor *editor = editorAt(index);
    editor->setCursorPosition({line, column});
    editor->widget()->setFocus();
}

void MainWindow::createSearchDock()
{
    m_findInFiles = new FindInFilesPanel(this);
    m_searchDock = new QDockWidget("Search", this);
    m_searchDock->setObjectName("searchDock");
    m_searchDock->setWidget(m_findInFiles);
    addDockWidget(Qt::BottomDockWidgetArea, m_searchDock);
    tabifyDockWidget(m_historyDock, m_searchDock);
    m_searchDock->hide();
    m_viewMenu->addAction(m_searchDock->toggleViewAction());

    m_findInFiles->setRoot(m_rootPath);
    m_findInFiles->setUnsavedProvider([this] {
        QHash<QString, QString> unsaved;
        for (int i = 0; i < m_tabs->count(); ++i) {
            Editor *editor = editorAt(i);
            if (editor && editor->isModified() && !m_files.value(editor).path.isEmpty())
                unsaved.insert(m_files.value(editor).path, editor->text());
        }
        return unsaved;
    });
    connect(m_findInFiles, &FindInFilesPanel::openRequested, this, &MainWindow::openMatch);
    connect(m_findInFiles, &FindInFilesPanel::filesReplaced, this, &MainWindow::reloadFiles);
    connect(m_findInFiles, &FindInFilesPanel::message, this, [this](const QString &text) { statusBar()->showMessage(text, 10000); });
}

void MainWindow::showFindInFiles()
{
    if (m_rootPath.isEmpty()) {
        statusBar()->showMessage("Open a folder to search in it", 5000);
        return;
    }
    const Editor *editor = currentEditor();
    const QString seed = editor ? editor->selectedText() : QString();
    m_searchDock->show();
    m_searchDock->raise();
    m_findInFiles->openSearch(seed);
}

void MainWindow::openMatch(const QString &path, int line, int column, const QString &pattern, Editor::FindOptions options)
{
    openTextFile(path); // a match is a place in the text
    const int index = tabIndexForPath(QFileInfo(path).canonicalFilePath());
    if (index < 0)
        return;
    m_tabs->setCurrentIndex(index);
    Editor *editor = editorAt(index);
    m_findBar->setEditor(editor);
    editor->setCursorPosition({line, column});
    m_findBar->showMatch(pattern, options);
    editor->widget()->setFocus();
}

bool MainWindow::reloadFromDisk(Editor *editor)
{
    const QString path = m_files.value(editor).path;
    if (path.isEmpty())
        return false;
    const QFileInfo info(path); // the signature from before the read: a change during it is noticed later
    if (!info.isFile() || info.size() > kMaxFileBytes)
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QByteArray bytes = file.readAll();
    const bool hasBom = bytes.startsWith(kUtf8Bom);
    if (hasBom)
        bytes.remove(0, kUtf8Bom.size());
    if (bytes.left(kBinarySniffBytes).contains('\0'))
        return false;
    QStringDecoder decoder(QStringConverter::Utf8);
    const QString text = decoder(bytes);
    if (decoder.hasError())
        return false;
    bool mixed = false;
    const QString eol = detectEol(text, &mixed);
    const QString normalized = normalizeEol(text);
    const Editor::CursorPosition position = editor->cursorPosition();
    editor->setReadOnly(false);
    editor->setText(normalized);
    editor->setModified(false);
    editor->setCursorPosition(position);
    editor->setReadOnly(editor->text() != normalized);
    OpenFile &state = m_files[editor];
    state.eol = eol;
    state.bom = hasBom;
    state.noteDisk(info);
    forgetRecovery(editor);
    refreshChangeBase(editor);
    updateTabTitle(editor);
    return true;
}

void MainWindow::reloadFiles(const QStringList &paths)
{
    QStringList kept;
    for (const QString &path : paths) {
        const int index = tabIndexForPath(QFileInfo(path).canonicalFilePath());
        if (index < 0)
            continue;
        Editor *editor = editorAt(index);
        if (!editor || editor->isModified()) {
            kept << QFileInfo(path).fileName();
            continue;
        }
        reloadFromDisk(editor);
    }
    if (!kept.isEmpty())
        statusBar()->showMessage(QString("Changed on disk, but open with unsaved edits: %1").arg(kept.join(", ")), 10000);
}

void MainWindow::checkExternalChanges()
{
    checkAllExternal(true);
}

void MainWindow::checkAllExternal(bool askForCurrent)
{
    if (m_checkingExternal)
        return;
    QList<Editor *> editors;
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (Editor *editor = editorAt(i))
            editors.append(editor);
    }
    Editor *current = currentEditor();
    for (Editor *editor : std::as_const(editors)) {
        if (m_files.contains(editor)) // a question for an earlier tab may have closed this one
            checkExternalChange(editor, askForCurrent && editor == current);
    }
}

// Compares the file with what the tab read. `ask` says whether a question may be
// put to the user now; otherwise only what needs no question is done (an unchanged
// tab is read again) and the rest waits until the tab comes to the front.
void MainWindow::checkExternalChange(Editor *editor, bool ask)
{
    if (m_checkingExternal)
        return;
    const OpenFile file = m_files.value(editor);
    if (file.path.isEmpty())
        return;
    struct Guard {
        bool &flag;
        explicit Guard(bool &f) : flag(f) { flag = true; }
        ~Guard() { flag = false; }
    } guard(m_checkingExternal);

    const QFileInfo info(file.path);
    if (!info.isFile()) {
        if (!file.gone) {
            m_files[editor].gone = true;
            updateTabTitle(editor);
            scheduleRecovery(editor);
        }
        if (ask && !file.askedGone)
            askAboutDeleted(editor);
        return;
    }
    if (file.gone) { // it is back (restored, or made again): compare it like any other file
        m_files[editor].gone = false;
        m_files[editor].askedGone = false;
        updateTabTitle(editor);
        scheduleRecovery(editor);
    }
    const qint64 mtime = info.lastModified().toMSecsSinceEpoch();
    const qint64 size = info.size();
    if (mtime == file.mtime && size == file.size)
        return;
    if (mtime == file.askedMtime && size == file.askedSize)
        return; // the user has seen this change and kept their version

    if (ask)
        askAboutChanged(editor); // with or without edits of your own
}

void MainWindow::askAboutDeleted(Editor *editor)
{
    const QString path = m_files.value(editor).path;
    m_files[editor].askedGone = true;
    QMessageBox box(QMessageBox::Warning, "File deleted",
                    QString("\"%1\" was deleted from disk.").arg(QFileInfo(path).fileName()),
                    QMessageBox::NoButton, this);
    box.setObjectName("externalChangeBox");
    box.setInformativeText("Its text is still open here. Nothing is written back unless you save it. "
                           "Save As keeps the text; Close Tab gives it up.");
    QPushButton *saveAs = box.addButton("Save As...", QMessageBox::AcceptRole);
    saveAs->setObjectName("saveAsButton");
    QPushButton *keep = box.addButton("Keep Open", QMessageBox::RejectRole);
    keep->setObjectName("keepButton");
    QPushButton *close = box.addButton("Close Tab", QMessageBox::DestructiveRole);
    close->setObjectName("closeButton");
    box.setDefaultButton(keep);
    box.setEscapeButton(keep);
    box.exec();
    if (!m_files.contains(editor))
        return;
    if (box.clickedButton() == saveAs)
        saveEditorAs(editor, path);
    else if (box.clickedButton() == close)
        discardTab(editor);
}

namespace {

// The text of a file as an editor would show it (UTF-8, BOM dropped, line ends as
// LF). False when it is not text we would open.
bool readDiskText(const QString &path, QString *text)
{
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > kMaxFileBytes)
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QByteArray bytes = file.readAll();
    if (bytes.startsWith(kUtf8Bom))
        bytes.remove(0, kUtf8Bom.size());
    if (bytes.left(kBinarySniffBytes).contains('\0'))
        return false;
    QStringDecoder decoder(QStringConverter::Utf8);
    const QString decoded = decoder(bytes);
    if (decoder.hasError())
        return false;
    *text = normalizeEol(decoded);
    return true;
}

// A window with the differences between two texts: what is on disk (-) and what
// the tab holds (+).
void showComparison(QWidget *parent, const QString &name, const QString &disk, const QString &mine)
{
    const diff::Unified result = diff::unifiedDiff(disk.toStdString(), mine.toStdString(), "On disk",
                                                   "Your version (not saved)");
    QDialog dialog(parent);
    dialog.setObjectName("compareDialog");
    dialog.setWindowTitle(QString("Differences in %1").arg(name));
    dialog.resize(900, 600);
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QLabel;
    summary->setObjectName("compareSummary");
    if (result.identical)
        summary->setText("The text on disk and the text in this tab are the same.");
    else
        summary->setText(QString("%1 line(s) only on disk (-), %2 line(s) only in your version (+)%3")
                             .arg(result.removed).arg(result.added)
                             .arg(result.truncated ? QStringLiteral(". Only the first differences are shown.") : QString()));
    layout->addWidget(summary);

    auto *view = new QPlainTextEdit;
    view->setObjectName("compareText");
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    view->setPlainText(QString::fromStdString(result.text));
    const bool dark = view->palette().color(QPalette::Base).lightness() < 128;
    const QColor removed(248, 81, 73, dark ? 70 : 60), added(46, 160, 67, dark ? 70 : 60),
        hunk(88, 166, 255, dark ? 50 : 45);
    QList<QTextEdit::ExtraSelection> marks;
    for (QTextBlock block = view->document()->begin(); block.isValid(); block = block.next()) {
        const QString line = block.text();
        QColor color;
        if (line.startsWith(QLatin1String("@@")))
            color = hunk;
        else if (line.startsWith(QLatin1Char('-')) && !line.startsWith(QLatin1String("---")))
            color = removed;
        else if (line.startsWith(QLatin1Char('+')) && !line.startsWith(QLatin1String("+++")))
            color = added;
        else
            continue;
        QTextEdit::ExtraSelection mark;
        mark.cursor = QTextCursor(block);
        mark.format.setBackground(color);
        mark.format.setProperty(QTextFormat::FullWidthSelection, true);
        marks.append(mark);
    }
    view->setExtraSelections(marks);
    layout->addWidget(view, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::accept);
    layout->addWidget(buttons);
    dialog.exec();
}

} // namespace

void MainWindow::askAboutChanged(Editor *editor)
{
    const QString path = m_files.value(editor).path;
    const QFileInfo info(path);
    const qint64 mtime = info.lastModified().toMSecsSinceEpoch();
    const qint64 size = info.size();
    const bool edited = editor->isModified();

    enum class Answer { Disk, Keep, Compare };
    // A new box each time: a box that is run again grows its buttons again.
    auto ask = [&]() {
        QMessageBox box(QMessageBox::Warning, "File changed on disk",
                        edited ? QString("\"%1\" was changed outside PANIC, and you have unsaved changes in it.").arg(info.fileName())
                               : QString("\"%1\" was changed outside PANIC.").arg(info.fileName()),
                        QMessageBox::NoButton, this);
        box.setObjectName("externalChangeBox");
        box.setInformativeText(
            edited ? "Use Disk Version gives up your changes. Keep Mine leaves the file on disk as it is "
                     "and the tab stays unsaved (you are asked again before it is overwritten). "
                     "Compare shows what differs."
                   : "Use Disk Version reads the file again. Keep Mine keeps the text shown here, which then "
                     "counts as unsaved (you are asked again before the file is overwritten). "
                     "Compare shows what differs.");
        QPushButton *disk = box.addButton("Use Disk Version", QMessageBox::DestructiveRole);
        disk->setObjectName("reloadButton");
        QPushButton *keep = box.addButton("Keep Mine (stay unsaved)", QMessageBox::RejectRole);
        keep->setObjectName("keepButton");
        QPushButton *compare = box.addButton("Compare...", QMessageBox::ActionRole);
        compare->setObjectName("compareButton");
        box.setDefaultButton(edited ? keep : disk);
        box.setEscapeButton(keep);
        box.exec();
        if (box.clickedButton() == disk)
            return Answer::Disk;
        return box.clickedButton() == compare ? Answer::Compare : Answer::Keep;
    };

    Answer answer = ask();
    while (answer == Answer::Compare && m_files.contains(editor)) {
        QString disk;
        if (readDiskText(path, &disk))
            showComparison(this, info.fileName(), disk, editor->text());
        else
            QMessageBox::information(this, "Compare", QString("\"%1\" on disk is not text that can be shown.").arg(info.fileName()));
        answer = ask();
    }
    if (!m_files.contains(editor))
        return;
    if (answer == Answer::Disk) {
        if (reloadFromDisk(editor))
            statusBar()->showMessage(QString("%1 was read again from disk").arg(info.fileName()), 6000);
        else
            statusBar()->showMessage(QString("%1 cannot be read again").arg(info.fileName()), 8000);
        return;
    }
    m_files[editor].askedMtime = mtime;
    m_files[editor].askedSize = size;
    if (!edited && !editor->isReadOnly())
        editor->replaceAllText(editor->text()); // what is shown is now the user's version: unsaved
}

// ---- Unsaved text -----------------------------------------------------------------

bool MainWindow::needsRecovery(Editor *editor) const
{
    const auto it = m_files.constFind(editor);
    if (it == m_files.constEnd() || editor->isReadOnly())
        return false;
    if (it->gone)
        return true; // the file is gone: this is the only copy
    if (!editor->isModified())
        return false;
    return !it->path.isEmpty() || !editor->text().isEmpty();
}

bool MainWindow::writeRecovery(Editor *editor)
{
    if (!m_recovery || !m_files.contains(editor))
        return false;
    OpenFile &file = m_files[editor];
    if (file.recoveryId.isEmpty())
        file.recoveryId = recovery::Store::newId();
    recovery::Entry entry;
    entry.id = file.recoveryId;
    entry.path = file.path;
    entry.name = file.untitled;
    entry.eol = file.eol.isEmpty() ? QStringLiteral("\n") : file.eol;
    entry.bom = file.bom;
    entry.mtime = file.mtime;
    entry.size = file.size;
    entry.text = editor->text();
    return m_recovery->write(entry);
}

// Edits come in bursts: the copy is written a few seconds after the first one of a
// burst (the timer is not restarted by the next ones, so typing on never delays it
// for ever). Nothing runs while nothing is edited.
void MainWindow::scheduleRecovery(Editor *editor)
{
    if (!m_recovery)
        return;
    m_recoveryDirty.insert(editor);
    if (!m_recoveryTimer.isActive())
        m_recoveryTimer.start();
}

void MainWindow::flushRecovery()
{
    const QSet<const Editor *> dirty = std::exchange(m_recoveryDirty, {});
    for (const Editor *constEditor : dirty) {
        Editor *editor = const_cast<Editor *>(constEditor);
        if (!m_files.contains(editor))
            continue;
        if (!needsRecovery(editor)) {
            forgetRecovery(editor);
        } else if (!writeRecovery(editor) && !m_recoveryWarned) {
            m_recoveryWarned = true;
            statusBar()->showMessage(
                QString("Cannot keep a copy of the unsaved text of %1 (too big, or the disk is full)")
                    .arg(m_tabs->tabText(m_tabs->indexOf(editor->widget()))), 10000);
        }
    }
}

void MainWindow::forgetRecovery(Editor *editor)
{
    m_recoveryDirty.remove(editor);
    const auto it = m_files.find(editor);
    if (it == m_files.end() || it->recoveryId.isEmpty())
        return;
    if (m_recovery)
        m_recovery->remove(it->recoveryId);
    it->recoveryId.clear();
}

void MainWindow::newUntitled()
{
    int next = 1;
    for (const OpenFile &file : std::as_const(m_files)) {
        if (file.untitled.startsWith(QStringLiteral("Untitled-")))
            next = std::max(next, file.untitled.mid(9).toInt() + 1);
    }
    OpenFile file;
    file.untitled = QStringLiteral("Untitled-%1").arg(next);
    addEditor(file, QString(), file.untitled, true);
}

void MainWindow::restoreUnsaved()
{
    if (!m_recovery)
        return;
    int restored = 0;
    for (const recovery::Entry &entry : m_recovery->readAll()) {
        OpenFile file;
        file.path = entry.path;
        file.untitled = entry.name;
        file.eol = entry.eol;
        file.bom = entry.bom;
        file.mtime = entry.mtime; // what the text was made from: a newer file on disk is noticed
        file.size = entry.size;
        file.recoveryId = entry.id;

        Editor *editor = nullptr;
        const int existing = entry.path.isEmpty() ? -1 : tabIndexForPath(entry.path);
        if (existing >= 0) { // the session reopened the file from disk: the unsaved text replaces it
            editor = editorAt(existing);
            const QString older = m_files.value(editor).recoveryId;
            if (!older.isEmpty() && older != entry.id)
                m_recovery->remove(older); // two copies of one file: the newer one wins
            editor->setReadOnly(false);
            editor->replaceAllText(entry.text); // an edit of what the file says now: undo goes back to it
            m_files[editor] = file;
        } else {
            // No file to start from (or it is not open): the text is an edit of nothing.
            const QString tabName = entry.path.isEmpty() ? entry.name : QFileInfo(entry.path).fileName();
            editor = addEditor(file, QString(), tabName, false);
            editor->replaceAllText(entry.text);
        }
        editor->setReadOnly(editor->text() != entry.text);
        updateTabTitle(editor);
        ++restored;
    }
    if (restored > 0) {
        statusBar()->showMessage(QString("Brought back unsaved text of %1 tab%2").arg(restored).arg(restored == 1 ? "" : "s"), 10000);
        QTimer::singleShot(0, this, [this] { checkAllExternal(true); });
    }
}

void MainWindow::createTerminalDock()
{
    m_terminal = new TerminalPanel(this);
    m_terminalDock = new QDockWidget("Terminal", this);
    m_terminalDock->setObjectName("terminalDock");
    m_terminalDock->setWidget(m_terminal);
    addDockWidget(Qt::BottomDockWidgetArea, m_terminalDock);
    tabifyDockWidget(m_historyDock, m_terminalDock);
    m_terminalDock->hide(); // no shell is started until it is shown

    const QKeySequence toggleKey(Qt::CTRL | Qt::Key_QuoteLeft);
    const QKeySequence newKey(Qt::CTRL | Qt::SHIFT | Qt::Key_T);
    QAction *toggle = m_terminalDock->toggleViewAction();
    toggle->setShortcut(toggleKey);
    m_viewMenu->addAction(toggle);
    auto *newTerm = m_viewMenu->addAction(QStringLiteral("New Terminal"));
    newTerm->setObjectName("newTerminalAction");
    newTerm->setShortcut(newKey);
    connect(newTerm, &QAction::triggered, this, [this] {
        // Showing an empty panel starts a shell of its own; only add another when it did not.
        const int before = m_terminal->count();
        m_terminalDock->show();
        m_terminalDock->raise();
        if (m_terminal->count() == before)
            m_terminal->newTerminal();
    });
    m_terminalKeys = {toggleKey, newKey};
    m_terminal->setPassThroughShortcuts(m_terminalKeys);
    auto *newEditorTerm = m_viewMenu->addAction(QStringLiteral("New Terminal in Editor Area"));
    newEditorTerm->setObjectName("newEditorTerminalAction");
    connect(newEditorTerm, &QAction::triggered, this, [this] {
        if (TerminalView *view = m_terminal->createTerminal())
            addTerminalTab(view);
    });
    connect(m_terminal, &TerminalPanel::moveToEditorRequested, this, [this](TerminalView *view) {
        if (m_terminal->release(view))
            addTerminalTab(view);
    });
    connect(m_terminal, &TerminalPanel::urlRequested, this, [](const QUrl &url) { QDesktopServices::openUrl(url); });
    connect(m_terminal, &TerminalPanel::fileRequested, this, &MainWindow::openFromTerminal);

    connect(m_terminalDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (!visible)
            return;
        if (m_terminal->count() == 0)
            m_terminal->newTerminal();
        QTimer::singleShot(0, m_terminal, [this] { m_terminal->focusCurrent(); });
    });
    connect(m_terminal, &TerminalPanel::allClosed, m_terminalDock, &QDockWidget::hide);
    m_terminal->setWorkingDirectory(m_rootPath);
}

void MainWindow::createHistoryDock()
{
    m_history = new HistoryPanel(this);
    m_historyDock = new QDockWidget("History", this);
    m_historyDock->setObjectName("historyDock");
    m_historyDock->setWidget(m_history);
    addDockWidget(Qt::BottomDockWidgetArea, m_historyDock);
    m_historyDock->hide(); // nothing is read until it is shown
    m_viewMenu->addAction(m_historyDock->toggleViewAction());

    connect(m_historyDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible && m_historyStale) {
            m_historyStale = false;
            m_history->reload();
        }
    });
    connect(m_history, &HistoryPanel::commitOpened, this, [this](const QString &hash) {
        GitDiffTarget target;
        target.side = GitDiffSide::Commit;
        target.revision = hash;
        showDiff(target);
    });
    connect(m_history, &HistoryPanel::createBranchRequested, this, [this](const QString &hash) {
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("Create Branch"),
                                                   QStringLiteral("New branch at %1:").arg(hash.left(7)),
                                                   QLineEdit::Normal, QString(), &ok)
                                 .trimmed();
        if (!ok || name.isEmpty())
            return;
        runBranchCommand(QStringLiteral("Created branch %1").arg(name),
                         [name, hash](GitBackend &git, std::stop_token stop) {
                             return git.createBranch(name, hash, false, stop);
                         });
    });
    connect(m_history, &HistoryPanel::createTagRequested, this, [this](const QString &hash) {
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("Create Tag"),
                                                   QStringLiteral("New tag at %1:").arg(hash.left(7)),
                                                   QLineEdit::Normal, QString(), &ok)
                                 .trimmed();
        if (!ok || name.isEmpty())
            return;
        runBranchCommand(QStringLiteral("Created tag %1").arg(name),
                         [name, hash](GitBackend &git, std::stop_token stop) {
                             return git.createTag(name, QString(), hash, stop);
                         });
    });
}

void MainWindow::historyChanged()
{
    if (!m_history || !m_historyDock)
        return;
    if (m_historyDock->isVisible()) {
        m_historyStale = false;
        m_history->reload();
    } else {
        m_historyStale = true;
    }
}

void MainWindow::createGitPanel()
{
    m_gitPanel = new GitPanel(this);
    connect(m_gitPanel, &GitPanel::diffRequested, this,
            [this](const GitDiffTarget &target) { showDiff(target); });
    connect(m_gitPanel, &GitPanel::conflictRequested, this, [this](const QString &path) { showConflict(path); });
    connect(m_gitPanel, &GitPanel::takeSideRequested, this, [this](const QStringList &paths, bool ours) {
        runGit(QStringLiteral("Could not settle the conflict"),
               [paths, ours](GitBackend &git, std::stop_token stop) -> GitResult<GitOutput> {
                   GitOutput all;
                   for (const QString &path : paths) {
                       GitResult<GitOutput> one =
                           git.resolveConflict(path, ours ? GitConflictSide::Ours : GitConflictSide::Theirs, stop);
                       if (!one)
                           return one;
                   }
                   return all;
               });
    });
    connect(m_gitPanel, &GitPanel::stageRequested, this, [this](const QStringList &paths) {
        runGit(QStringLiteral("Could not stage"),
               [paths](GitBackend &git, std::stop_token stop) { return git.stage(paths, stop); });
    });
    connect(m_gitPanel, &GitPanel::unstageRequested, this, [this](const QStringList &paths) {
        runGit(QStringLiteral("Could not unstage"),
               [paths](GitBackend &git, std::stop_token stop) { return git.unstage(paths, stop); });
    });
    connect(m_gitPanel, &GitPanel::discardRequested, this,
            [this](const QStringList &tracked, const QStringList &untracked) {
        QStringList lines;
        if (!tracked.isEmpty())
            lines << QStringLiteral("Changes to %1 will be thrown away.").arg(tracked.size() == 1 ? tracked.first() : QStringLiteral("%1 files").arg(tracked.size()));
        if (!untracked.isEmpty())
            lines << QStringLiteral("%1 will be deleted.").arg(untracked.size() == 1 ? untracked.first() : QStringLiteral("%1 untracked files").arg(untracked.size()));
        if (!confirmDiscard(QStringLiteral("Discard changes?"), lines.join('\n')))
            return;
        runGit(QStringLiteral("Could not discard"),
               [tracked, untracked](GitBackend &git, std::stop_token stop) -> GitResult<GitOutput> {
                   if (GitResult<GitOutput> r = git.discard(tracked, stop); !r)
                       return r;
                   return git.removeUntracked(untracked, stop);
               });
    });

    m_commitPanel = new CommitPanel(this);
    m_commitPanel->hide(); // until there is a repository
    connect(m_commitPanel, &CommitPanel::commitRequested, this,
            [this](const QString &message, bool amend) { startCommit(message, amend); });
    connect(m_commitPanel, &CommitPanel::lastMessageRequested, this, [this] {
        if (!m_session || !m_session->runner())
            return;
        m_session->runner()->submit(
            [](GitBackend &git, std::stop_token stop) { return git.lastCommitMessage(stop); }, this,
            [this](GitResult<QString> result) {
                if (result)
                    m_commitPanel->setAmendMessage(result.value());
            });
    });

    connect(m_commitPanel, &CommitPanel::mergeMessageRequested, this, [this] {
        if (!m_session || !m_session->runner())
            return;
        m_session->runner()->submit(
            [](GitBackend &git, std::stop_token stop) { return git.mergeMessage(stop); }, this,
            [this](GitResult<QString> result) {
                if (result)
                    m_commitPanel->setMergeMessage(result.value());
            });
    });
    connect(m_gitPanel, &GitPanel::branchesRequested, this, [this] { openBranches(); });
    connect(m_gitPanel, &GitPanel::abortMergeRequested, this, [this] { abortMerge(); });
    connect(m_gitPanel, &GitPanel::abortRebaseRequested, this, [this] { abortRebase(); });
    connect(m_gitPanel, &GitPanel::continueRebaseRequested, this, [this] {
        runBranchCommand(QStringLiteral("Rebase continued"),
                         [](GitBackend &git, std::stop_token stop) { return git.rebaseContinue(stop); });
    });
    connect(m_gitPanel, &GitPanel::skipRebaseRequested, this, [this] {
        runBranchCommand(QStringLiteral("Commit skipped"),
                         [](GitBackend &git, std::stop_token stop) { return git.rebaseSkip(stop); });
    });
    connect(m_gitPanel, &GitPanel::fetchRequested, this, [this] { fetchRemotes(); });
    connect(m_gitPanel, &GitPanel::remotesRequested, this, [this] { openRemotes(); });
    connect(m_gitPanel, &GitPanel::tagsRequested, this, [this] { openTags(); });
    connect(m_gitPanel, &GitPanel::pullRequested, this, [this] { pullBranch(GitPullMode::FastForwardOnly); });
    connect(m_gitPanel, &GitPanel::pushToRemotesRequested, this, [this] { pushToRemotes(false); });
    connect(m_gitPanel, &GitPanel::pushToRememberedRequested, this, [this] { pushToRemotes(true); });
    connect(m_gitPanel, &GitPanel::pushRequested, this, [this](bool force) { pushBranch(force); });
    connect(m_gitPanel, &GitPanel::cancelRemoteRequested, this, [this] { m_remoteJob.cancel(); });

    auto *gitColumn = new QWidget(this);
    auto *column = new QVBoxLayout(gitColumn);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(m_gitPanel, 1);
    column->addWidget(m_commitPanel);

    m_gitDock = new QDockWidget("Git", this);
    m_gitDock->setObjectName("gitDock");
    m_gitDock->setWidget(gitColumn);
    addDockWidget(Qt::RightDockWidgetArea, m_gitDock);

    m_viewMenu->addAction(m_gitDock->toggleViewAction());

    QAction *refreshAction = m_viewMenu->addAction("Refresh Git Status");
    refreshAction->setShortcut(QKeySequence::Refresh);
    connect(refreshAction, &QAction::triggered, this, [this] {
        if (m_session)
            m_session->refresh();
    });
}
