#pragma once

#include <QMainWindow>
#include <QString>

class QCloseEvent;
class QDockWidget;
class GitPanel;
class QFileSystemModel;
class QLabel;
class QMenu;
class QPlainTextEdit;
class QTabWidget;
class QTreeView;
class RepoSession;

class MainWindow : public QMainWindow
{
public:
    explicit MainWindow(QWidget *parent = nullptr);

    void openFolder(const QString &path);
    void openFile(const QString &path);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void chooseFolder();
    void createEditorTabs();
    void createFileTree();
    void createGitPanel();
    void startRepoSession();
    void createTabActions();

    int tabIndexForPath(const QString &path) const;
    void updateTabTitle(QPlainTextEdit *editor);
    bool closeTab(int index);
    bool saveEditor(QPlainTextEdit *editor);
    bool maybeSave(QPlainTextEdit *editor);
    void updateEncodingLabel();
    void cycleTab(int step);

    QString m_rootPath;
    QLabel *m_encodingLabel = nullptr;
    QMenu *m_fileMenu = nullptr;
    QMenu *m_viewMenu = nullptr;
    QTabWidget *m_tabs = nullptr;
    QTreeView *m_tree = nullptr;
    QFileSystemModel *m_fsModel = nullptr;
    QDockWidget *m_filesDock = nullptr;
    QDockWidget *m_gitDock = nullptr;
    GitPanel *m_gitPanel = nullptr;
    RepoSession *m_session = nullptr;
};
