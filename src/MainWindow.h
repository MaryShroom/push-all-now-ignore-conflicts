#pragma once

#include <QMainWindow>

class QDockWidget;
class QFileSystemModel;
class QMenu;
class QTabWidget;
class QTreeView;

class MainWindow : public QMainWindow
{
public:
    explicit MainWindow(QWidget *parent = nullptr);

private:
    void createEditorTabs();
    void createFileTree();
    void createGitPanel();

    QMenu *m_viewMenu = nullptr;
    QTabWidget *m_tabs = nullptr;
    QTreeView *m_tree = nullptr;
    QFileSystemModel *m_fsModel = nullptr;
    QDockWidget *m_filesDock = nullptr;
    QDockWidget *m_gitDock = nullptr;
};
