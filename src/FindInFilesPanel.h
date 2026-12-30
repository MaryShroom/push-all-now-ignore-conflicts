#pragma once

#include "Editor.h"
#include "FileSearch.h"

#include <QHash>
#include <QString>
#include <QWidget>
#include <functional>
#include <memory>
#include <thread>

class QLabel;
class QLineEdit;
class QPushButton;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QTimer;

// Find and Replace in Files: the dock under the editor. Searches the opened
// folder (files git ignores are left out in a repository) on a thread of its
// own; matches appear grouped by file as they are found. Activating a match
// opens it. Replace All writes the checked matches to disk, and only to files
// that have not changed since they were searched.
class FindInFilesPanel : public QWidget
{
    Q_OBJECT

public:
    explicit FindInFilesPanel(QWidget *parent = nullptr);
    ~FindInFilesPanel() override;

    // The folder to search. Clears the results.
    void setRoot(const QString &path);
    QString root() const { return m_root; }

    // Texts of the files that have unsaved changes (absolute path -> text), asked
    // for when a search starts and before replacing.
    void setUnsavedProvider(std::function<QHash<QString, QString>()> provider) { m_unsaved = std::move(provider); }
    // Asked before files are written; true to go on. Shows a dialog by default.
    void setConfirm(std::function<bool(const QString &)> confirm) { m_confirm = std::move(confirm); }

    // Focuses the pattern (a selection seeds it) and, with one, searches.
    void openSearch(const QString &seed = {});
    // Searches now, with what the fields say.
    void searchNow();
    void cancel();

    bool isBusy() const { return m_searching || m_replacing; }
    int matchCount() const { return m_matches; }
    int fileCount() const { return m_files; }
    QString pattern() const;
    Editor::FindOptions options() const;

signals:
    // Open `path` with the match at line / column (from 0) selected; the pattern
    // and options let the editor mark the other matches.
    void openRequested(const QString &path, int line, int column, const QString &pattern, Editor::FindOptions options);
    // Files written by Replace All: open tabs have to reload them.
    void filesReplaced(const QStringList &paths);
    // Something to show in the status bar.
    void message(const QString &text);
    // Search or replace started / ended (the window can show it as busy).
    void busyChanged(bool busy);

private:
    struct Shared;
    struct ReplaceJob;

    void startSearch();
    void drain(const std::shared_ptr<Shared> &shared);
    void addResult(filesearch::FileResult &&result);
    void finishSearch(const filesearch::Summary &summary);
    void updateStatus();
    void updateReplaceButton();
    void activated(QTreeWidgetItem *item);
    void replaceAll();
    void replaceDone(const std::shared_ptr<ReplaceJob> &job);
    void saveSettings() const;
    void setFieldError(bool error);
    void clearResults();
    void scheduleSearch();

    QString m_root;
    std::function<QHash<QString, QString>()> m_unsaved;
    std::function<bool(const QString &)> m_confirm;

    QLineEdit *m_pattern = nullptr;
    QLineEdit *m_replacement = nullptr;
    QLineEdit *m_include = nullptr;
    QLineEdit *m_exclude = nullptr;
    QToolButton *m_case = nullptr;
    QToolButton *m_word = nullptr;
    QToolButton *m_regex = nullptr;
    QPushButton *m_replaceAllButton = nullptr;
    QLabel *m_status = nullptr;
    QTreeWidget *m_tree = nullptr;
    QTimer *m_debounce = nullptr;

    // The search the results belong to.
    search::Query m_query;
    QString m_queryPattern;
    Editor::FindOptions m_queryOptions;

    std::shared_ptr<Shared> m_shared;
    std::jthread m_worker;
    std::shared_ptr<ReplaceJob> m_replaceJob;
    std::jthread m_replaceWorker;
    bool m_searching = false;
    bool m_replacing = false;
    int m_matches = 0;
    int m_files = 0;
    bool m_hitLimit = false;
    filesearch::Summary m_summary;
    QString m_error;
    QString m_notice; // the result of the last Replace All
};
