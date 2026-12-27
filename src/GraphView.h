#pragma once

#include "git/GitTypes.h"
#include "git/GraphLayout.h"

#include <QAbstractScrollArea>
#include <QList>

// The commit list with its graph. Rows have one fixed height and only the
// rows in view are painted, on the CPU. Nothing runs while it is idle.
//
// Commits are added a page at a time, newest first, children before parents.
// When the view gets near the end of what it has, and more exist, it asks for
// the next page once (moreRequested) and waits for appendCommits().
class GraphView : public QAbstractScrollArea
{
    Q_OBJECT

public:
    explicit GraphView(QWidget *parent = nullptr);

    // Drops every commit and the selection. Does not emit currentChanged.
    void clear();
    // Adds a page. `hasMore` says whether the repository has older commits.
    void appendCommits(const QList<GitCommit> &commits, bool hasMore);

    int commitCount() const { return int(m_commits.size()); }
    bool hasMore() const { return m_hasMore; }
    const GitCommit *commitAt(int row) const;
    int currentRow() const { return m_current; }
    QString currentHash() const;
    // Selects and scrolls to the commit. False if it is not loaded.
    bool selectHash(const QString &hash);
    // Selects a row without scrolling past what is needed to show it.
    void setCurrentRow(int row);

    // How many rows before the end the next page is asked for.
    static constexpr int kLookahead = 50;

    // Where things are, for tests.
    int rowHeight() const { return m_rowHeight; }
    QRect rowRect(int row) const;
    int graphColumnWidth() const;

signals:
    void currentChanged(const QString &hash); // empty when nothing is selected
    void commitActivated(const QString &hash); // double click or Enter
    void moreRequested();
    void createBranchRequested(const QString &hash);
    void createTagRequested(const QString &hash);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    int rowAt(const QPoint &viewportPoint) const; // -1 if none
    void updateMetrics();
    void updateScrollBar();
    void ensureVisible(int row);
    void checkMore();
    void paintGraph(QPainter &p, const QRect &cell, int row, bool selected);
    void paintSubject(QPainter &p, const QRect &cell, const GitCommit &commit, bool selected);
    QColor laneColor(int color) const;

    QList<GitCommit> m_commits;
    graph::Layout m_layout;
    bool m_hasMore = false;
    bool m_moreAsked = false;
    int m_current = -1;

    int m_rowHeight = 20;
    int m_laneWidth = 14;
    int m_hashWidth = 0;
    int m_dateWidth = 0;
    int m_authorWidth = 0;
    QFont m_boldFont;
    QFont m_mono;
};
