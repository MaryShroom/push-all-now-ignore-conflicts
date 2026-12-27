#include "GraphView.h"

#include <QAction>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionFocusRect>

#include <algorithm>

namespace {

constexpr int kMaxDrawnLanes = 16; // lanes past this are clipped, not drawn wider
constexpr int kNarrowForAuthor = 760;
constexpr int kNarrowForDate = 520;

QString shortHash(const QString &hash)
{
    return hash.left(7);
}

QString dateText(qint64 seconds)
{
    return QDateTime::fromSecsSinceEpoch(seconds).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

} // namespace

GraphView::GraphView(QWidget *parent) : QAbstractScrollArea(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setBackgroundRole(QPalette::Base);
    viewport()->setAutoFillBackground(false);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        viewport()->update();
        checkMore();
    });
    updateMetrics();
}

void GraphView::updateMetrics()
{
    const QFontMetrics fm(font());
    m_rowHeight = std::max(18, fm.height() + 6);
    m_laneWidth = std::max(12, m_rowHeight - 6);
    m_boldFont = font();
    m_boldFont.setBold(true);
    m_mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    m_mono.setPointSizeF(font().pointSizeF() > 0 ? font().pointSizeF() : m_mono.pointSizeF());
    m_hashWidth = QFontMetrics(m_mono).horizontalAdvance(QStringLiteral("0000000")) + 8;
    m_dateWidth = fm.horizontalAdvance(dateText(0x7fffffffLL)) + 12;
    m_authorWidth = fm.averageCharWidth() * 18;
    updateScrollBar();
}

void GraphView::updateScrollBar()
{
    const int total = int(m_commits.size()) * m_rowHeight;
    const int view = viewport()->height();
    QScrollBar *bar = verticalScrollBar();
    bar->setRange(0, std::max(0, total - view));
    bar->setPageStep(view);
    bar->setSingleStep(m_rowHeight);
}

void GraphView::clear()
{
    m_commits.clear();
    m_layout.clear();
    m_hasMore = false;
    m_moreAsked = false;
    m_current = -1;
    updateScrollBar();
    verticalScrollBar()->setValue(0);
    viewport()->update();
}

void GraphView::appendCommits(const QList<GitCommit> &commits, bool hasMore)
{
    for (const GitCommit &commit : commits) {
        graph::Node node;
        node.id = commit.hash.toStdString();
        node.parents.reserve(size_t(commit.parents.size()));
        for (const QString &parent : commit.parents)
            node.parents.push_back(parent.toStdString());
        m_layout.append(node);
        m_commits.append(commit);
    }
    m_hasMore = hasMore && !commits.isEmpty();
    m_moreAsked = false;
    updateScrollBar();
    viewport()->update();
    checkMore();
}

const GitCommit *GraphView::commitAt(int row) const
{
    return row >= 0 && row < m_commits.size() ? &m_commits[row] : nullptr;
}

QString GraphView::currentHash() const
{
    const GitCommit *commit = commitAt(m_current);
    return commit ? commit->hash : QString();
}

bool GraphView::selectHash(const QString &hash)
{
    for (int i = 0; i < m_commits.size(); ++i) {
        if (m_commits[i].hash == hash) {
            setCurrentRow(i);
            return true;
        }
    }
    return false;
}

void GraphView::setCurrentRow(int row)
{
    if (m_commits.isEmpty())
        return;
    row = std::clamp(row, 0, int(m_commits.size()) - 1);
    if (row == m_current)
        return;
    m_current = row;
    ensureVisible(row);
    viewport()->update();
    emit currentChanged(m_commits[row].hash);
}

void GraphView::ensureVisible(int row)
{
    QScrollBar *bar = verticalScrollBar();
    const int top = row * m_rowHeight;
    const int bottom = top + m_rowHeight;
    if (top < bar->value())
        bar->setValue(top);
    else if (bottom > bar->value() + viewport()->height())
        bar->setValue(bottom - viewport()->height());
}

void GraphView::checkMore()
{
    if (!m_hasMore || m_moreAsked)
        return;
    const int lastVisible = (verticalScrollBar()->value() + viewport()->height()) / m_rowHeight;
    if (lastVisible + kLookahead >= m_commits.size()) {
        m_moreAsked = true;
        emit moreRequested();
    }
}

QRect GraphView::rowRect(int row) const
{
    return QRect(0, row * m_rowHeight - verticalScrollBar()->value(), viewport()->width(), m_rowHeight);
}

int GraphView::graphColumnWidth() const
{
    const int lanes = std::clamp(m_layout.maxWidth(), 1, kMaxDrawnLanes);
    return lanes * m_laneWidth + 10;
}

int GraphView::rowAt(const QPoint &point) const
{
    const int row = (point.y() + verticalScrollBar()->value()) / m_rowHeight;
    return point.y() >= 0 && row >= 0 && row < m_commits.size() ? row : -1;
}

QColor GraphView::laneColor(int color) const
{
    static const QColor light[] = {"#2f7ed8", "#d9822b", "#2e9d5b", "#b8479e",
                                   "#c0392b", "#17a2b8", "#8a6d1d", "#6c5ce7"};
    static const QColor dark[] = {"#5aa9ff", "#ffa94d", "#51cf66", "#e599f7",
                                  "#ff6b6b", "#3bc9db", "#e9c46a", "#9d8cff"};
    const bool isDark = palette().color(QPalette::Base).lightness() < 128;
    const QColor *colors = isDark ? dark : light;
    return colors[((color % 8) + 8) % 8];
}

void GraphView::paintGraph(QPainter &p, const QRect &cell, int row, bool selected)
{
    Q_UNUSED(selected)
    const graph::Row &layoutRow = m_layout.rows()[size_t(row)];
    p.save();
    p.setClipRect(cell);
    p.setRenderHint(QPainter::Antialiasing, true);
    auto laneX = [&](int lane) { return cell.left() + 5 + lane * m_laneWidth + m_laneWidth / 2; };
    const int top = cell.top();
    const int bottom = cell.bottom() + 1;
    const int mid = (top + bottom) / 2;
    const int dotX = laneX(layoutRow.lane);

    for (const graph::Edge &edge : layoutRow.edges) {
        p.setPen(QPen(laneColor(edge.color), 2));
        const int x = laneX(edge.lane);
        switch (edge.kind) {
        case graph::Edge::Kind::Through:
            p.drawLine(x, top, x, bottom);
            break;
        case graph::Edge::Kind::Up:
            p.drawLine(x, top, dotX, mid);
            break;
        case graph::Edge::Kind::Down:
            p.drawLine(dotX, mid, x, bottom);
            break;
        }
    }
    const QColor color = laneColor(layoutRow.color);
    const int radius = std::max(3, m_rowHeight / 6);
    p.setPen(QPen(palette().color(QPalette::Base), 1));
    p.setBrush(color);
    p.drawEllipse(QPoint(dotX, mid), radius, radius);
    if (layoutRow.merge) {
        p.setBrush(palette().color(QPalette::Base));
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPoint(dotX, mid), std::max(1, radius - 2), std::max(1, radius - 2));
    }
    p.restore();
}

void GraphView::paintSubject(QPainter &p, const QRect &cell, const GitCommit &commit, bool selected)
{
    p.save();
    p.setClipRect(cell);
    p.setRenderHint(QPainter::Antialiasing, true);
    int x = cell.left() + 4;
    const int right = cell.right() - 4;
    const QFontMetrics fm(font());
    const QFontMetrics boldFm(m_boldFont);
    const int badgeHeight = m_rowHeight - 6;

    for (const GitRef &ref : commit.refs) {
        const QFontMetrics &metrics = ref.current ? boldFm : fm;
        const int width = metrics.horizontalAdvance(ref.name) + 10;
        if (x + width > right - 60)
            break; // keep room for the subject
        QColor fill;
        switch (ref.kind) {
        case GitRef::Kind::Branch: fill = QColor("#2e8b57"); break;
        case GitRef::Kind::Remote: fill = QColor("#3a6ea5"); break;
        case GitRef::Kind::Tag: fill = QColor("#a67c00"); break;
        case GitRef::Kind::Head: fill = QColor("#6b6b6b"); break;
        }
        const QRect box(x, cell.top() + 3, width, badgeHeight);
        p.setPen(ref.current ? QPen(Qt::white, 1) : Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(box, 3, 3);
        p.setPen(Qt::white);
        p.setFont(ref.current ? m_boldFont : font());
        p.drawText(box, Qt::AlignCenter | Qt::TextSingleLine, ref.name);
        x += width + 4;
    }
    p.setFont(font());
    p.setPen(palette().color(selected ? QPalette::HighlightedText : QPalette::Text));
    const QRect textRect(x, cell.top(), std::max(0, right - x), cell.height());
    p.drawText(textRect, Qt::AlignVCenter | Qt::TextSingleLine,
               fm.elidedText(commit.subject, Qt::ElideRight, textRect.width()));
    p.restore();
}

void GraphView::paintEvent(QPaintEvent *event)
{
    QPainter p(viewport());
    p.fillRect(event->rect(), palette().color(QPalette::Base));
    if (m_commits.isEmpty())
        return;

    const int width = viewport()->width();
    const int offset = verticalScrollBar()->value();
    const int first = std::max(0, (event->rect().top() + offset) / m_rowHeight);
    const int last = std::min(int(m_commits.size()) - 1, (event->rect().bottom() + offset) / m_rowHeight);

    const bool showAuthor = width >= kNarrowForAuthor;
    const bool showDate = width >= kNarrowForDate;
    const int hashCol = m_hashWidth + 8;
    const int dateCol = showDate ? m_dateWidth : 0;
    const int authorCol = showAuthor ? m_authorWidth : 0;
    const int graphCol = graphColumnWidth();
    const QPalette::ColorGroup group = hasFocus() ? QPalette::Active : QPalette::Inactive;

    for (int row = first; row <= last; ++row) {
        const QRect line = rowRect(row);
        const bool selected = row == m_current;
        if (selected)
            p.fillRect(line, palette().brush(group, QPalette::Highlight));
        const GitCommit &commit = m_commits[row];

        int x = line.left();
        paintGraph(p, QRect(x, line.top(), graphCol, line.height()), row, selected);
        x += graphCol;
        const int subjectRight = width - hashCol - dateCol - authorCol;
        paintSubject(p, QRect(x, line.top(), std::max(0, subjectRight - x), line.height()), commit, selected);

        p.setPen(palette().color(group, selected ? QPalette::HighlightedText : QPalette::PlaceholderText));
        int col = subjectRight;
        if (showAuthor) {
            p.drawText(QRect(col, line.top(), authorCol - 6, line.height()), Qt::AlignVCenter | Qt::TextSingleLine,
                       QFontMetrics(font()).elidedText(commit.authorName, Qt::ElideRight, authorCol - 6));
            col += authorCol;
        }
        if (showDate) {
            p.drawText(QRect(col, line.top(), dateCol, line.height()), Qt::AlignVCenter | Qt::TextSingleLine,
                       dateText(commit.time));
            col += dateCol;
        }
        p.setFont(m_mono);
        p.drawText(QRect(col, line.top(), hashCol - 4, line.height()), Qt::AlignVCenter | Qt::TextSingleLine,
                   shortHash(commit.hash));
        p.setFont(font());
    }
    if (hasFocus() && m_current >= first && m_current <= last) {
        QStyleOptionFocusRect option;
        option.initFrom(viewport());
        option.rect = rowRect(m_current).adjusted(0, 0, -1, -1);
        option.backgroundColor = palette().color(QPalette::Highlight);
        style()->drawPrimitive(QStyle::PE_FrameFocusRect, &option, &p, this);
    }
}

void GraphView::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    updateScrollBar();
    checkMore();
}

void GraphView::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    if (event->button() == Qt::LeftButton || event->button() == Qt::RightButton) {
        const int row = rowAt(event->position().toPoint());
        if (row >= 0)
            setCurrentRow(row);
    }
    event->accept();
}

void GraphView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const int row = rowAt(event->position().toPoint());
        if (row >= 0) {
            setCurrentRow(row);
            emit commitActivated(m_commits[row].hash);
        }
    }
    event->accept();
}

void GraphView::keyPressEvent(QKeyEvent *event)
{
    const int page = std::max(1, viewport()->height() / m_rowHeight - 1);
    const int from = m_current < 0 ? 0 : m_current;
    switch (event->key()) {
    case Qt::Key_Up:
        setCurrentRow(m_current < 0 ? 0 : from - 1);
        break;
    case Qt::Key_Down:
        setCurrentRow(m_current < 0 ? 0 : from + 1);
        break;
    case Qt::Key_PageUp:
        setCurrentRow(from - page);
        break;
    case Qt::Key_PageDown:
        setCurrentRow(from + page);
        break;
    case Qt::Key_Home:
        setCurrentRow(0);
        break;
    case Qt::Key_End:
        setCurrentRow(int(m_commits.size()) - 1);
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (const GitCommit *commit = commitAt(m_current))
            emit commitActivated(commit->hash);
        break;
    default:
        if (event->matches(QKeySequence::Copy)) {
            if (const GitCommit *commit = commitAt(m_current))
                QGuiApplication::clipboard()->setText(commit->hash);
            break;
        }
        QAbstractScrollArea::keyPressEvent(event);
        return;
    }
    event->accept();
}

void GraphView::contextMenuEvent(QContextMenuEvent *event)
{
    const int row = rowAt(viewport()->mapFrom(this, event->pos()));
    if (row < 0)
        return;
    setCurrentRow(row);
    const QString hash = m_commits[row].hash;
    QMenu menu(this);
    menu.addAction(QStringLiteral("Open Diff"), this, [this, hash] { emit commitActivated(hash); });
    menu.addAction(QStringLiteral("Copy Commit Hash"), this, [hash] { QGuiApplication::clipboard()->setText(hash); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("Create Branch Here\u2026"), this, [this, hash] { emit createBranchRequested(hash); });
    menu.addAction(QStringLiteral("Create Tag Here\u2026"), this, [this, hash] { emit createTagRequested(hash); });
    menu.exec(event->globalPos());
}

void GraphView::changeEvent(QEvent *event)
{
    QAbstractScrollArea::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        updateMetrics();
        viewport()->update();
    } else if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ActivationChange) {
        viewport()->update();
    }
}
