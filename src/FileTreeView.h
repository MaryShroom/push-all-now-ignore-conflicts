#pragma once

#include <QStringList>
#include <QTreeView>

class QMimeData;
class QTimer;
class QFileSystemModel;

// The tree of the Files dock: a QTreeView over a QFileSystemModel that can also
// hand files to other programs and take them from them.
//
//  * Dragging rows out carries them as file URLs (plus their paths as text), so a
//    file manager, a terminal or a mail window can take them. What the other side
//    does with them (copy or move) is its own business.
//  * Dropping on a folder row, on a file row (its folder) or on empty space (the
//    opened folder) emits pathsDropped(); this class changes nothing on disk.
//    Inside the tree a drop moves, with Ctrl it copies; from another program it
//    follows what that program asked for, and copies when it does not say.
//  * Hovering over a closed folder while dragging opens it after a moment, and
//    near the top or bottom edge the tree scrolls. Nothing runs while idle.
class FileTreeView : public QTreeView
{
    Q_OBJECT
public:
    explicit FileTreeView(QWidget *parent = nullptr);

    // The folder a drop on empty space goes to (the opened folder).
    void setDropRoot(const QString &path) { m_dropRoot = path; }

    // The clipboard form of some files, the way file managers write it: URLs, the
    // GNOME and KDE "cut" markers, and the paths as text.
    static QMimeData *clipboardData(const QStringList &paths, bool cut);
    // The local files in `mime` and whether they were cut; empty when there are none.
    static QStringList pathsFrom(const QMimeData *mime, bool *cut = nullptr);

    // The selected rows that are not inside another selected row, as paths.
    QStringList selectedPaths() const;

signals:
    // `move` is false for a copy.
    void pathsDropped(const QStringList &paths, const QString &targetDir, bool move);

protected:
    void startDrag(Qt::DropActions supported) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    // The folder a drop at `pos` goes to, or empty when it goes nowhere.
    QString targetDirAt(const QPoint &pos) const;
    // What a drop of `paths` into `dir` would do; Qt::IgnoreAction when nothing.
    Qt::DropAction actionFor(const QMimeData *mime, Qt::DropAction proposed, Qt::DropActions possible, const QString &dir) const;
    void endHover();
    QFileSystemModel *fsModel() const;

    QString m_dropRoot;
    QString m_dropDir;      // the folder the drop would go to
    QPersistentModelIndex m_dropRow; // its row, when it has one
    QPersistentModelIndex m_hoverRow; // the closed folder waiting to open
    QTimer *m_expandTimer = nullptr;
    QTimer *m_scrollTimer = nullptr;
    int m_scrollStep = 0;
};
