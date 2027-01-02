#include "FileTreeView.h"

#include "FileOps.h"

#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFontMetrics>
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <QTimer>
#include <QUrl>

namespace {
constexpr int kExpandDelayMs = 700;
constexpr int kScrollZone = 24;  // pixels from the top or bottom edge
constexpr int kScrollTickMs = 40;
const QString kGnomeCopied = QStringLiteral("x-special/gnome-copied-files");
const QString kKdeCut = QStringLiteral("application/x-kde-cutselection");
} // namespace

FileTreeView::FileTreeView(QWidget *parent)
    : QTreeView(parent)
{
    setDragEnabled(true);
    setAcceptDrops(true);
    setDragDropMode(QAbstractItemView::DragDrop);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setDropIndicatorShown(false); // the target row is marked in paintEvent
    setAutoScroll(false);         // done here, with a timer that only runs near an edge
    m_expandTimer = new QTimer(this);
    m_expandTimer->setSingleShot(true);
    m_expandTimer->setInterval(kExpandDelayMs);
    connect(m_expandTimer, &QTimer::timeout, this, [this] {
        if (m_hoverRow.isValid())
            expand(m_hoverRow);
    });
    m_scrollTimer = new QTimer(this);
    m_scrollTimer->setInterval(kScrollTickMs);
    connect(m_scrollTimer, &QTimer::timeout, this, [this] { verticalScrollBar()->setValue(verticalScrollBar()->value() + m_scrollStep); });
}

QFileSystemModel *FileTreeView::fsModel() const
{
    return qobject_cast<QFileSystemModel *>(model());
}

QMimeData *FileTreeView::clipboardData(const QStringList &paths, bool cut)
{
    auto *mime = new QMimeData;
    QList<QUrl> urls;
    QByteArray gnome = cut ? "cut" : "copy";
    for (const QString &path : paths) {
        const QUrl url = QUrl::fromLocalFile(path);
        urls << url;
        gnome += '\n' + url.toEncoded();
    }
    mime->setUrls(urls);
    mime->setData(kGnomeCopied, gnome);
    if (cut)
        mime->setData(kKdeCut, "1");
    mime->setText(paths.join(QLatin1Char('\n')));
    return mime;
}

QStringList FileTreeView::pathsFrom(const QMimeData *mime, bool *cut)
{
    if (cut)
        *cut = false;
    QStringList paths;
    if (!mime)
        return paths;
    for (const QUrl &url : mime->urls()) {
        if (url.isLocalFile() && !paths.contains(url.toLocalFile()))
            paths << url.toLocalFile();
    }
    if (cut && !paths.isEmpty())
        *cut = mime->data(kKdeCut) == "1" || mime->data(kGnomeCopied).startsWith("cut\n");
    return paths;
}

QStringList FileTreeView::selectedPaths() const
{
    QStringList all;
    if (QFileSystemModel *fs = fsModel()) {
        for (const QModelIndex &index : selectionModel()->selectedRows(0))
            all << fs->filePath(index);
    }
    all.sort();
    QStringList top;
    for (const QString &path : std::as_const(all)) {
        if (top.isEmpty() || !fileops::isInside(path, top.last()))
            top << path;
    }
    return top;
}

void FileTreeView::startDrag(Qt::DropActions)
{
    const QStringList paths = selectedPaths();
    if (paths.isEmpty())
        return;
    auto *drag = new QDrag(this);
    drag->setMimeData(clipboardData(paths, false));

    // A small label for the cursor: the first name and how many more.
    QString label = QFileInfo(paths.first()).fileName();
    if (paths.size() > 1)
        label += QStringLiteral(" +%1").arg(paths.size() - 1);
    const QFontMetrics metrics(font());
    QPixmap pixmap(metrics.horizontalAdvance(label) + 16, metrics.height() + 8);
    pixmap.fill(Qt::transparent);
    {
        QPainter painter(&pixmap);
        QColor fill = palette().color(QPalette::Highlight);
        fill.setAlpha(200);
        painter.fillRect(pixmap.rect(), fill);
        painter.setPen(palette().color(QPalette::HighlightedText));
        painter.drawText(pixmap.rect(), Qt::AlignCenter, label);
    }
    drag->setPixmap(pixmap);
    // The result is ignored on purpose: the other side moved or copied the files,
    // and the tree follows what is on disk. Nothing is ever removed from here.
    drag->exec(Qt::CopyAction | Qt::MoveAction | Qt::LinkAction, Qt::MoveAction);
    endHover();
}

QString FileTreeView::targetDirAt(const QPoint &pos) const
{
    QFileSystemModel *fs = fsModel();
    const QModelIndex index = indexAt(pos);
    if (!fs || !index.isValid())
        return m_dropRoot;
    const QString path = fs->filePath(index);
    return fs->isDir(index) ? path : QFileInfo(path).absolutePath();
}

Qt::DropAction FileTreeView::actionFor(const QMimeData *mime, Qt::DropAction proposed, Qt::DropActions possible,
                                       const QString &dir) const
{
    const QStringList paths = pathsFrom(mime);
    if (paths.isEmpty() || dir.isEmpty() || !QFileInfo(dir).isDir())
        return Qt::IgnoreAction;
    Qt::DropAction action = proposed;
    if (action != Qt::MoveAction && action != Qt::CopyAction)
        action = (possible & Qt::CopyAction) ? Qt::CopyAction : Qt::IgnoreAction;
    if (action == Qt::IgnoreAction)
        return action;
    bool anything = false;
    for (const QString &path : paths) {
        if (!fileops::transferProblem(path, dir).isEmpty())
            continue;
        // Moving into the folder it is in changes nothing.
        if (action == Qt::MoveAction && QFileInfo(path).absolutePath() == QFileInfo(dir).absoluteFilePath())
            continue;
        anything = true;
    }
    return anything ? action : Qt::IgnoreAction;
}

void FileTreeView::endHover()
{
    m_expandTimer->stop();
    m_scrollTimer->stop();
    m_hoverRow = QPersistentModelIndex();
    m_dropRow = QPersistentModelIndex();
    m_dropDir.clear();
    viewport()->update();
}

void FileTreeView::dragEnterEvent(QDragEnterEvent *event)
{
    if (!pathsFrom(event->mimeData()).isEmpty())
        event->acceptProposedAction();
    else
        event->ignore();
}

void FileTreeView::dragMoveEvent(QDragMoveEvent *event)
{
    const QPoint pos = event->position().toPoint();
    const QString dir = targetDirAt(pos);
    const Qt::DropAction action = actionFor(event->mimeData(), event->proposedAction(), event->possibleActions(), dir);

    // The row that shows where the drop goes: the folder's own, or the folder a file is in.
    QFileSystemModel *fs = fsModel();
    QModelIndex row = indexAt(pos);
    if (row.isValid() && fs && !fs->isDir(row))
        row = row.parent();
    if (action == Qt::IgnoreAction)
        row = QModelIndex();
    if (dir != m_dropDir || QModelIndex(m_dropRow) != row) {
        m_dropDir = action == Qt::IgnoreAction ? QString() : dir;
        m_dropRow = row;
        viewport()->update();
    }

    // Open a closed folder that is hovered for a while.
    const QModelIndex hovered = indexAt(pos);
    if (hovered.isValid() && fs && fs->isDir(hovered) && !isExpanded(hovered)) {
        if (QModelIndex(m_hoverRow) != hovered) {
            m_hoverRow = hovered;
            m_expandTimer->start();
        }
    } else {
        m_hoverRow = QPersistentModelIndex();
        m_expandTimer->stop();
    }

    // Scroll when the drag is near the top or bottom edge.
    const int height = viewport()->height();
    m_scrollStep = pos.y() < kScrollZone ? -verticalScrollBar()->singleStep() : pos.y() > height - kScrollZone ? verticalScrollBar()->singleStep() : 0;
    if (m_scrollStep != 0 && !m_scrollTimer->isActive())
        m_scrollTimer->start();
    else if (m_scrollStep == 0)
        m_scrollTimer->stop();

    if (action == Qt::IgnoreAction) {
        event->ignore();
        return;
    }
    event->setDropAction(action);
    event->accept();
}

void FileTreeView::dragLeaveEvent(QDragLeaveEvent *event)
{
    endHover();
    event->accept();
}

void FileTreeView::dropEvent(QDropEvent *event)
{
    const QString dir = targetDirAt(event->position().toPoint());
    const Qt::DropAction action = actionFor(event->mimeData(), event->proposedAction(), event->possibleActions(), dir);
    endHover();
    if (action == Qt::IgnoreAction) {
        event->ignore();
        return;
    }
    event->setDropAction(action);
    event->accept();
    emit pathsDropped(pathsFrom(event->mimeData()), dir, action == Qt::MoveAction);
}

void FileTreeView::paintEvent(QPaintEvent *event)
{
    QTreeView::paintEvent(event);
    if (m_dropDir.isEmpty())
        return;
    QPainter painter(viewport());
    QColor color = palette().color(QPalette::Highlight);
    painter.setPen(QPen(color, 2));
    color.setAlpha(50);
    painter.setBrush(color);
    if (m_dropRow.isValid()) {
        QRect rect = visualRect(m_dropRow);
        rect.setLeft(0);
        rect.setRight(viewport()->width() - 1);
        painter.drawRect(rect.adjusted(1, 1, -1, -1));
    } else {
        painter.drawRect(viewport()->rect().adjusted(1, 1, -1, -1)); // the opened folder itself
    }
}
