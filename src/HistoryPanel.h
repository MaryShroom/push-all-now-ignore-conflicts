#pragma once

#include "git/GitJobRunner.h"
#include "git/GitTypes.h"

#include <QWidget>

class GraphView;
class QLabel;
class QPlainTextEdit;
class QSplitter;

// The commit history: the graph on top and the selected commit's details
// below. It reads through the session's runner, a page at a time, and does
// nothing while idle.
class HistoryPanel : public QWidget
{
    Q_OBJECT

public:
    static constexpr size_t kPageSize = 400;

    explicit HistoryPanel(QWidget *parent = nullptr);

    // The runner of the open repository, or null for none. Clears the list.
    // Does not load: call reload().
    void setRunner(GitJobRunner *runner);
    // Reads the first page again and keeps the selected commit if it is still
    // there. Cancels whatever was loading.
    void reload();

    QString currentHash() const;
    GraphView *view() const { return m_view; }

signals:
    void commitOpened(const QString &hash); // double click or Enter
    void createBranchRequested(const QString &hash);
    void createTagRequested(const QString &hash);

private:
    void loadPage(size_t skip, quint64 serial);
    void showDetails(const QString &hash);
    void clearDetails(const QString &text);

    GraphView *m_view = nullptr;
    QPlainTextEdit *m_details = nullptr;
    QLabel *m_status = nullptr;
    GitJobRunner *m_runner = nullptr;
    GitJob m_logJob;
    GitJob m_messageJob;
    quint64 m_serial = 0;
    bool m_loading = false;
    bool m_firstPage = true; // the page being loaded replaces the list
    QString m_wantSelect;    // the commit to select once the first page is in
};
