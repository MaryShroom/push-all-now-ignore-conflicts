#pragma once

#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QString>

#include "Editor.h"
#include <QKeySequence>
#include <QList>
#include "git/GitJobRunner.h"
#include "git/GitTypes.h"

#include <functional>
#include <optional>
#include <stop_token>

class AskpassServer;
class CommitPanel;
class ConflictView;
class DiffView;
class GitBackend;
class Editor;
class GitPanel;
class HistoryPanel;
class QCloseEvent;
class QDockWidget;
class QFileSystemModel;
class QLabel;
class QToolButton;
class QMenu;
class QTabWidget;
class FindBar;
class TerminalPanel;
class FindInFilesPanel;
class TerminalView;
class QTreeView;
class FileTreeView;
class RepoSession;

class MainWindow : public QMainWindow
{
public:
    explicit MainWindow(QWidget *parent = nullptr);

    void openFolder(const QString &path);
    // Opens a file in a tab. When it is outside the opened folder but inside a
    // git repository, the repository's top folder is opened first.
    void openFileInRepo(const QString &path);
    // Reopens the folder and the tabs that were open when PANIC last closed.
    void restoreSession();
    // A .patch or .diff file opens in the patch viewer; everything else in the editor.
    void openFile(const QString &path);
    // Always the editor, whatever the file is (what "Edit as Text" on a patch uses).
    void openTextFile(const QString &path);
    // Files another `panic` run handed over: opened as tabs in this window (in the
    // repository of the first one when no folder is open yet), and the window comes
    // to the front.
    void openExternalFiles(const QStringList &paths);
    void raiseAndActivate();

protected:
    void closeEvent(QCloseEvent *event) override;
    // Files dropped on the window (on the editor area, say) open as tabs.
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void chooseFolder();
    void chooseFile();
    void createEditorTabs();
    void createFileTree();
    void createGitPanel();
    void createHistoryDock();
    // Reads the history again now if it is on screen, otherwise when it is shown.
    void historyChanged();
    void startRepoSession();
    void showDiff(const GitDiffTarget &target);
    void closeDiffTab();
    // Opens the view that settles one conflicted file, in its own tab.
    void showConflict(const QString &path);
    // Closes the tabs of files that are no longer in conflict (all of them when `all`).
    void closeSettledConflictTabs(const GitStatus *status);
    // Runs a git change on the worker thread, then refreshes the status.
    // `failure` starts the message shown if git refuses.
    void runGit(const QString &failure,
                std::function<GitResult<GitOutput>(GitBackend &, std::stop_token)> work, std::function<void()> onSuccess = {});
    void applyPatchFromDiff(int action, const QByteArray &patch, const QString &what);
    void showPatchFile(const QString &path);
    void applyPatchTask(int task, const QByteArray &patch, const QString &name);
    void updatePatchViews();
    void closePatchTab(int index);
    void reloadAfterPatch(const QByteArray &patch);
    struct NewIdentity {
        QString name;
        QString email;
        bool global = true;
    };
    void startCommit(const QString &message, bool amend, std::optional<NewIdentity> identity = std::nullopt);
    void finishCommit(const GitResult<GitOutput> &result, const QString &message, bool amend);
    std::optional<NewIdentity> askIdentity();
    void updateCommitPanel(const GitStatus &status);
    void openBranches();
    // True when the user accepts going on although tracked files have changes.
    bool confirmDirtyTree(const QString &action);
    // Runs a branch or merge command and reports how it went in the commit panel.
    GitJob runBranchCommand(const QString &heading,
                            std::function<GitResult<GitOutput>(GitBackend &, std::stop_token)> work,
                            std::function<void(const GitResult<GitOutput> &)> after = {},
                            const QString &noOutput = QString());
    // A command that talks to a remote: one at a time, with a Cancel button.
    void runRemote(const QString &busyText, const QString &heading,
                   std::function<GitResult<GitOutput>(GitBackend &, std::stop_token)> work,
                   std::function<void(const GitResult<GitOutput> &)> after = {},
                   const QString &noOutput = QString());
    void fetchRemotes();
    void pullBranch(GitPullMode mode);
    void pushBranch(bool forceWithLease);
    // useRemembered: skip the dialog and go to the remotes chosen last time.
    void pushToRemotes(bool useRemembered = false);
    void loadRememberedRemotes();
    void openRemotes();
    void openTags();
    // A question with a destructive answer button and Cancel as the default.
    bool confirmAction(const QString &title, const QString &detail, const QString &button);
    void startAskpass();
    void deleteBranch(const QString &name);
    void abortMerge();
    // Asks what to do with each commit, then rebases the current branch onto `onto`.
    void startRebase(const QString &onto);
    void abortRebase();
    bool confirmDiscard(const QString &what, const QString &detail);
    void createTabActions();
    void createTerminalDock();
    void createSearchDock();
    void addTerminalTab(TerminalView *view); // a terminal in the editor tabs
    void moveTerminalToPanel(TerminalView *view);
    void openFromTerminal(const QString &path, int line, int column);
    void showFindInFiles();
    void openMatch(const QString &path, int line, int column, const QString &pattern, Editor::FindOptions options);
    void reloadFiles(const QStringList &paths);
    void showFind(bool replace);

    // The Files dock as a small file manager.
    QString treeTargetDir() const;       // the folder a new entry in the tree goes to
    QString newFileTargetDir() const;    // the folder File > New File uses
    void newFileInDialog();
    void newFileIn(const QString &dir);
    void newFolderIn(const QString &dir);
    void renameSelected();
    // Files moved or copied into `dir` (by dropping them on the tree or by Paste).
    void transferPaths(const QStringList &paths, const QString &dir, bool move);
    // Open tabs follow a file or folder that now lives at another path.
    void retargetOpenFiles(const QString &from, const QString &to);
    void copySelectedToClipboard(bool cut);
    void pasteIntoTree();
    void trashSelected();
    void showTreeMenu(const QPoint &pos);
    void closeFilesUnder(const QString &path);
    QString askName(const QString &title, const QString &label, const QString &initial = {});

    // What we know about the file an editor shows, apart from its text.
    struct OpenFile {
        QString path;
        QString eol; // "\n", "\r\n" or "\r", used when saving
        bool bom = false;
        qint64 mtime = 0; // when we last read or wrote it, to notice outside changes
    };

    // Git change marks: each editor compares itself with its file as of HEAD.
    void refreshChangeBase(Editor *editor);
    void refreshChangeBases();

    Editor *editorAt(int index) const;
    Editor *currentEditor() const;
    int tabIndexForPath(const QString &path) const;
    void updateTabTitle(Editor *editor);
    bool closeTab(int index);
    bool saveEditor(Editor *editor);
    bool maybeSave(Editor *editor);
    void updateEncodingLabel();
    void updateCursorLabel();
    void updateLanguageButton();
    void cycleTab(int step);

    QString m_rootPath;
    QLabel *m_cursorLabel = nullptr;
    QLabel *m_encodingLabel = nullptr;
    QToolButton *m_languageButton = nullptr;
    QMenu *m_languageMenu = nullptr;
    QHash<const Editor *, OpenFile> m_files;
    QMenu *m_fileMenu = nullptr;
    QMenu *m_viewMenu = nullptr;
    QTabWidget *m_tabs = nullptr;
    FindBar *m_findBar = nullptr;
    TerminalPanel *m_terminal = nullptr;
    QDockWidget *m_terminalDock = nullptr;
    QList<QKeySequence> m_terminalKeys; // the shortcuts a terminal leaves to the window
    FileTreeView *m_tree = nullptr;
    QAction *m_treeRename = nullptr;
    QAction *m_treeTrash = nullptr;
    QAction *m_treeCopy = nullptr;
    QAction *m_treeCut = nullptr;
    QAction *m_treePaste = nullptr;
    QFileSystemModel *m_fsModel = nullptr;
    QDockWidget *m_filesDock = nullptr;
    QDockWidget *m_gitDock = nullptr;
    GitPanel *m_gitPanel = nullptr;
    QDockWidget *m_historyDock = nullptr;
    FindInFilesPanel *m_findInFiles = nullptr;
    QDockWidget *m_searchDock = nullptr;
    HistoryPanel *m_history = nullptr;
    bool m_historyStale = false;
    CommitPanel *m_commitPanel = nullptr;
    QHash<QString, QPointer<ConflictView>> m_conflictViews; // by path, one tab each
    QHash<QString, QPointer<DiffView>> m_patchViews; // patch file -> its tab
    DiffView *m_diffView = nullptr; // one tab, reused for whichever file is picked
    RepoSession *m_session = nullptr;
    GitStatus m_lastStatus;
    std::optional<QString> m_baseOid; // HEAD when the change marks were last fetched
    AskpassServer *m_askpass = nullptr;
    GitJob m_remoteJob;
    bool m_remoteBusy = false;
    bool m_wordWrap = false;
};
