#include "MainWindow.h"

#include <QDir>
#include <QDockWidget>
#include <QFileSystemModel>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QTreeView>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("PANIC");
    resize(1100, 700);

    m_viewMenu = menuBar()->addMenu("&View");

    createEditorTabs();
    createFileTree();
    createGitPanel();

    resizeDocks({m_filesDock, m_gitDock}, {240, 300}, Qt::Horizontal);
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
    m_fsModel->setRootPath(QDir::homePath());

    m_tree = new QTreeView;
    m_tree->setModel(m_fsModel);
    m_tree->setRootIndex(m_fsModel->index(QDir::homePath()));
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
