#include "MainWindow.h"

#include <QAction>
#include <QCloseEvent>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFontDatabase>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QStringDecoder>
#include <QTabWidget>
#include <QTextDocument>
#include <QTreeView>

namespace {
constexpr qint64 kMaxFileBytes = 10 * 1024 * 1024;
constexpr int kBinarySniffBytes = 8192;
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("PANIC");
    resize(1100, 700);

    m_fileMenu = menuBar()->addMenu("&File");
    QAction *openFolderAction = m_fileMenu->addAction("&Open Folder...");
    openFolderAction->setShortcut(QKeySequence::Open);
    connect(openFolderAction, &QAction::triggered, this, &MainWindow::chooseFolder);

    m_viewMenu = menuBar()->addMenu("&View");

    createEditorTabs();
    createFileTree();
    createGitPanel();
    createTabActions();

    resizeDocks({m_filesDock, m_gitDock}, {240, 300}, Qt::Horizontal);

    statusBar()->showMessage("Open a folder with Ctrl+O");
}

void MainWindow::chooseFolder()
{
    const QString start = m_rootPath.isEmpty() ? QDir::homePath() : m_rootPath;
    const QString dir = QFileDialog::getExistingDirectory(this, "Open Folder", start);
    if (!dir.isEmpty())
        openFolder(dir);
}

void MainWindow::openFolder(const QString &path)
{
    const QFileInfo info(path);
    if (!info.isDir()) {
        statusBar()->showMessage(QString("Not a folder: %1").arg(path), 5000);
        return;
    }

    m_rootPath = info.canonicalFilePath();
    m_tree->setRootIndex(m_fsModel->setRootPath(m_rootPath));

    const QString name = QFileInfo(m_rootPath).fileName();
    setWindowTitle(QString("%1 - PANIC").arg(name.isEmpty() ? m_rootPath : name));
    statusBar()->showMessage(m_rootPath);
}

void MainWindow::createEditorTabs()
{
    m_tabs = new QTabWidget(this);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setDocumentMode(true);

    connect(m_tabs, &QTabWidget::tabCloseRequested, this, [this](int index) {
        closeTab(index);
    });

    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) {
        if (index >= 0)
            statusBar()->showMessage(m_tabs->widget(index)->property("filePath").toString());
        else
            statusBar()->showMessage(m_rootPath);
    });

    setCentralWidget(m_tabs);
}

void MainWindow::createTabActions()
{
    QAction *closeAction = m_fileMenu->addAction("&Close Tab");
    closeAction->setShortcut(QKeySequence::Close);
    connect(closeAction, &QAction::triggered, this, [this] {
        closeTab(m_tabs->currentIndex());
    });

    m_viewMenu->addSeparator();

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
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (m_tabs->widget(i)->property("filePath").toString() == path)
            return i;
    }
    return -1;
}

void MainWindow::updateTabTitle(QPlainTextEdit *editor)
{
    const int index = m_tabs->indexOf(editor);
    if (index < 0)
        return;

    QString title = QFileInfo(editor->property("filePath").toString()).fileName();
    if (editor->document()->isModified())
        title += QStringLiteral(" \u25CF");
    m_tabs->setTabText(index, title);
}

void MainWindow::openFile(const QString &path)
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
        statusBar()->showMessage(QString("File too large (over 10 MB): %1").arg(info.fileName()), 5000);
        return;
    }

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        statusBar()->showMessage(QString("Cannot open %1: %2").arg(info.fileName(), file.errorString()), 5000);
        return;
    }
    const QByteArray bytes = file.readAll();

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

    auto *editor = new QPlainTextEdit;
    editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor->setPlainText(text);
    editor->setProperty("filePath", filePath);

    connect(editor->document(), &QTextDocument::modificationChanged, this,
            [this, editor](bool) { updateTabTitle(editor); });

    const int index = m_tabs->addTab(editor, info.fileName());
    m_tabs->setTabToolTip(index, filePath);
    m_tabs->setCurrentIndex(index);
    editor->setFocus();
}

bool MainWindow::confirmDiscard(const QString &text)
{
    const QMessageBox::StandardButton answer = QMessageBox::warning(
        this, "Unsaved changes", text + "\n\nSaving is not available yet.",
        QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
    return answer == QMessageBox::Discard;
}

bool MainWindow::closeTab(int index)
{
    auto *editor = qobject_cast<QPlainTextEdit *>(m_tabs->widget(index));
    if (!editor)
        return false;

    if (editor->document()->isModified()) {
        const QString name = QFileInfo(editor->property("filePath").toString()).fileName();
        if (!confirmDiscard(QString("\"%1\" has unsaved changes.").arg(name)))
            return false;
    }

    m_tabs->removeTab(index);
    delete editor;
    return true;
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
    int modified = 0;
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto *editor = qobject_cast<QPlainTextEdit *>(m_tabs->widget(i));
        if (editor && editor->document()->isModified())
            ++modified;
    }

    if (modified > 0) {
        const QString text = modified == 1
            ? QString("1 file has unsaved changes.")
            : QString("%1 files have unsaved changes.").arg(modified);
        if (!confirmDiscard(text)) {
            event->ignore();
            return;
        }
    }
    event->accept();
}

void MainWindow::createFileTree()
{
    m_fsModel = new QFileSystemModel(this);
    m_fsModel->setReadOnly(true);
    m_fsModel->setFilter(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);

    m_tree = new QTreeView;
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

    m_filesDock = new QDockWidget("Files", this);
    m_filesDock->setObjectName("filesDock");
    m_filesDock->setWidget(m_tree);
    addDockWidget(Qt::LeftDockWidgetArea, m_filesDock);

    m_viewMenu->addAction(m_filesDock->toggleViewAction());
}

void MainWindow::createGitPanel()
{
    auto *placeholder = new QLabel("Git status goes here (stage 2)");
    placeholder->setAlignment(Qt::AlignCenter);

    m_gitDock = new QDockWidget("Git", this);
    m_gitDock->setObjectName("gitDock");
    m_gitDock->setWidget(placeholder);
    addDockWidget(Qt::RightDockWidgetArea, m_gitDock);

    m_viewMenu->addAction(m_gitDock->toggleViewAction());
}
