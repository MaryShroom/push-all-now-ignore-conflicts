#pragma once

#include <QMainWindow>
#include <QString>

class QDockWidget;
class QFileSystemModel;
class QMenu;
class QTabWidget;
class QTreeView;

class MainWindow : public QMainWindow
{
public:
    explicit MainWindow(QWidget *parent = nullptr);

    void openFolder(const QString &path);

private:
    void chooseFolder();
    void createEditorTabs();
    void createFileTree();
    void createGitPanel();

    QString m_rootPath;
    QMenu *m_viewMenu = nullptr;
    QTabWidget *m_tabs = nullptr;
    QTreeView *m_tree = nullptr;
    QFileSystemModel *m_fsModel = nullptr;
    QDockWidget *m_filesDock = nullptr;
    QDockWidget *m_gitDock = nullptr;
};
