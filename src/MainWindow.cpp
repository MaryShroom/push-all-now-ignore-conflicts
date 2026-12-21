#include "MainWindow.h"

#include <QAction>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QTabWidget>
#include <QTreeView>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("PANIC");
    resize(1100, 700);

    QMenu *fileMenu = menuBar()->addMenu("&File");
    QAction *openFolderAction = fileMenu->addAction("&Open Folder...");
    openFolderAction->setShortcut(QKeySequence::Open);
    connect(openFolderAction, &QAction::triggered, this, &MainWindow::chooseFolder);

    m_viewMenu = menuBar()->addMenu("&View");

    createEditorTabs();
    createFileTree();
    createGitPanel();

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
        QWidget *page = m_tabs->widget(index);
        m_tabs->removeTab(index);
        delete page;
    });

    m_tabs->addTab(new QPlainTextEdit, "untitled");
    setCentralWidget(m_tabs);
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
