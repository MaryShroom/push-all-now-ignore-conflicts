#pragma once

#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QMainWindow>
#include <QPointer>
#include <QString>

#include "Editor.h"
#include <QKeySequence>
#include <QList>
#include "git/GitJobRunner.h"
#include "git/GitTypes.h"

#include <functional>
#include <memory>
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
namespace recovery { class Store; struct Entry; }

class MainWindow : public QMainWindow
{
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override; // where recovery::Store is complete

    void openFolder(const QString &path);
    // Opens a file in a tab. When it is outside the opened folder but inside a
    // git repository, the repository's top folder is opened first.
    void openFileInRepo(const QString &path);
    // Reopens the folder and the tabs that were open when PANIC last closed.
    void restoreSession();
    // Brings back text that was not saved when PANIC last closed (or crashed):
    // edits to files, edits to files that are gone, untitled buffers. Call it after
    // the files of the session are open; it also runs when a file was named on the
    // command line, so unsaved work is never left out of sight.
    void restoreUnsaved();
    // A new empty buffer with no file ("Untitled-1"); Save asks for a name.
    void newUntitled();
    // Saves the tab in front under `path` (what Save As does once a name is chosen).
    bool saveCurrentAs(const QString &path);
    // Looks at the files of all tabs: one that changed on disk is read again when it
    // has no unsaved edits, otherwise (and for a deleted one) the tab in front asks
    // what to do and the others ask when they come to the front. Runs by itself when
    // the window gets focus, when a tab comes to the front and when git reports.
    void checkExternalChanges();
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
        qint64 mtime = 0; // the file as we last read or wrote it (time in ms and size),
        qint64 size = 0;  // to notice outside changes
        QString untitled; // "Untitled-2" when there is no file yet (path is empty)
        QString recoveryId; // the entry in the recovery store, once one was written
        bool gone = false;  // the file was deleted while the tab is open
        bool askedGone = false;
        qint64 askedMtime = -1; // the outside change we asked about and the user kept their text
        qint64 askedSize = -1;

        // Remember the file as it is on disk now (`info` made before it was read).
        void noteDisk(const QFileInfo &info)
        {
            mtime = info.lastModified().toMSecsSinceEpoch();
            size = info.size();
            gone = false;
            askedGone = false;
            askedMtime = askedSize = -1;
        }
    };

    // Git change marks: each editor compares itself with its file as of HEAD.
    void refreshChangeBase(Editor *editor);
    void refreshChangeBases();

    Editor *editorAt(int index) const;
    Editor *currentEditor() const;
    int tabIndexForPath(const QString &path) const;
    void updateTabTitle(Editor *editor);
    bool closeTab(int index);
    // Takes the tab away (no question asked), with its recovery copy.
    void discardTab(Editor *editor);
    bool saveEditor(Editor *editor);
    bool saveEditorAs(Editor *editor, const QString &suggested = {});
    // Writes the text to `path` and makes that the file of the tab. False (after telling
    // the user) when it cannot.
    bool writeEditorTo(Editor *editor, const QString &path);
    bool maybeSave(Editor *editor);
    // The editor and its tab for a file that was read, or for the text of a recovery entry.
    Editor *addEditor(const OpenFile &file, const QString &text, const QString &tabName, bool focus);
    bool reloadFromDisk(Editor *editor);
    void checkAllExternal(bool askForCurrent);
    void checkExternalChange(Editor *editor, bool ask);
    void askAboutDeleted(Editor *editor);
    void askAboutChanged(Editor *editor);
    // Unsaved text is kept in the recovery store a few seconds after an edit.
    bool needsRecovery(Editor *editor) const;
    bool writeRecovery(Editor *editor);
    void scheduleRecovery(Editor *editor);
    void flushRecovery();
    void forgetRecovery(Editor *editor);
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
    std::unique_ptr<recovery::Store> m_recovery; // null when another PANIC owns the folder
    QTimer m_recoveryTimer;
    QSet<const Editor *> m_recoveryDirty;
    bool m_recoveryWarned = false;
    bool m_hotExit = true; // closing the window keeps unsaved text instead of asking
    bool m_checkingExternal = false;
};
