#include "GitPanel.h"

#include <QBrush>
#include <QFontMetrics>
#include <QHeaderView>
#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
constexpr int kGroupRole = Qt::UserRole;
constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kOrigPathRole = Qt::UserRole + 2;

QString groupTitle(int group)
{
    switch (group) {
    case 0: return QStringLiteral("Merge Conflicts");
    case 1: return QStringLiteral("Staged Changes");
    case 2: return QStringLiteral("Changes");
    default: return QStringLiteral("Untracked");
    }
}

QString stateName(GitFileState state)
{
    switch (state) {
    case GitFileState::Modified: return QStringLiteral("Modified");
    case GitFileState::TypeChanged: return QStringLiteral("Type changed");
    case GitFileState::Added: return QStringLiteral("Added");
    case GitFileState::Deleted: return QStringLiteral("Deleted");
    case GitFileState::Renamed: return QStringLiteral("Renamed");
    case GitFileState::Copied: return QStringLiteral("Copied");
    default: return QString();
    }
}

QColor letterColor(QChar letter)
{
    switch (letter.toLatin1()) {
    case 'A': return QColor(0x4c, 0xaf, 0x50);
    case 'D': return QColor(0xe5, 0x53, 0x4b);
    case 'R':
    case 'C': return QColor(0x42, 0x9b, 0xe0);
    case 'U': return QColor(0xd6, 0x5d, 0xb1);
    case '?': return QColor(0x9a, 0x9a, 0x9a);
    default: return QColor(0xd9, 0x9a, 0x3a); // modified, type changed
    }
}
} // namespace

GitPanel::GitPanel(QWidget *parent) : QWidget(parent)
{
    m_branch = new QPushButton(this);
    m_branch->setFlat(true);
    m_branch->setStyleSheet(QStringLiteral("text-align: left; padding: 4px 6px;"));
    m_branch->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // long names get cut
    m_branch->setCursor(Qt::PointingHandCursor);
    connect(m_branch, &QPushButton::clicked, this, [this] { emit branchesRequested(); });

    m_mergeBanner = new QWidget(this);
    auto *bannerLayout = new QHBoxLayout(m_mergeBanner);
    bannerLayout->setContentsMargins(6, 2, 4, 2);
    m_mergeText = new QLabel(m_mergeBanner);
    m_mergeText->setWordWrap(true);
    auto *abortMerge = new QPushButton(QStringLiteral("Abort merge"), m_mergeBanner);
    connect(abortMerge, &QPushButton::clicked, this, [this] { emit abortMergeRequested(); });
    bannerLayout->addWidget(m_mergeText, 1);
    bannerLayout->addWidget(abortMerge);
    m_mergeBanner->setAttribute(Qt::WA_StyledBackground, true);
    m_mergeBanner->setStyleSheet(QStringLiteral("QWidget#mergeBanner { background: rgba(217,154,58,70); }"));
    m_mergeBanner->setObjectName(QStringLiteral("mergeBanner"));
    m_mergeBanner->hide();

    m_rebaseBanner = new QWidget(this);
    auto *rebaseLayout = new QHBoxLayout(m_rebaseBanner);
    rebaseLayout->setContentsMargins(6, 2, 4, 2);
    m_rebaseText = new QLabel(m_rebaseBanner);
    m_rebaseText->setWordWrap(true);
    m_rebaseContinue = new QPushButton(QStringLiteral("Continue"), m_rebaseBanner);
    auto *skipRebase = new QPushButton(QStringLiteral("Skip"), m_rebaseBanner);
    skipRebase->setToolTip(QStringLiteral("Leave this commit out and go on"));
    auto *abortRebase = new QPushButton(QStringLiteral("Abort rebase"), m_rebaseBanner);
    connect(m_rebaseContinue, &QPushButton::clicked, this, [this] { emit continueRebaseRequested(); });
    connect(skipRebase, &QPushButton::clicked, this, [this] { emit skipRebaseRequested(); });
    connect(abortRebase, &QPushButton::clicked, this, [this] { emit abortRebaseRequested(); });
    rebaseLayout->addWidget(m_rebaseText, 1);
    rebaseLayout->addWidget(m_rebaseContinue);
    rebaseLayout->addWidget(skipRebase);
    rebaseLayout->addWidget(abortRebase);
    m_rebaseBanner->setAttribute(Qt::WA_StyledBackground, true);
    m_rebaseBanner->setStyleSheet(QStringLiteral("QWidget#rebaseBanner { background: rgba(217,154,58,70); }"));
    m_rebaseBanner->setObjectName(QStringLiteral("rebaseBanner"));
    m_rebaseBanner->hide();

    m_message = new QLabel(this);
    m_message->setAlignment(Qt::AlignCenter);
    m_message->setWordWrap(true);
    m_message->setMargin(8);

    m_tree = new QTreeWidget(this);
    m_tree->setColumnCount(2);
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setIndentation(12);
    m_tree->setFrameShape(QFrame::NoFrame);
    m_tree->header()->setStretchLastSection(true);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Fixed);
    // The status letter sits right of the indentation, which counts toward column 0.
    m_tree->setColumnWidth(0, m_tree->indentation()
                                  + QFontMetrics(m_tree->font()).horizontalAdvance(QStringLiteral("MM")));

    connect(m_tree, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem *item) {
        if (!m_rebuilding)
            m_collapsed.insert(item->data(0, kGroupRole).toInt());
    });
    connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) {
        if (!m_rebuilding)
            m_collapsed.remove(item->data(0, kGroupRole).toInt());
    });

    // Keyboard moves and clicks both pick a file. Clicking the current row
    // again asks again, which reopens a diff tab that was closed.
    connect(m_tree, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *item) { emitTarget(item); });
    connect(m_tree, &QTreeWidget::itemClicked, this,
            [this](QTreeWidgetItem *item) { emitTarget(item); });

    m_sync = new QWidget(this);
    auto *sync = new QHBoxLayout(m_sync);
    sync->setContentsMargins(4, 0, 4, 2);
    sync->setSpacing(2);
    auto makeSync = [&](const QString &text, const QString &tip) {
        auto *button = new QToolButton(m_sync);
        button->setText(text);
        button->setToolTip(tip);
        button->setAutoRaise(true);
        sync->addWidget(button);
        return button;
    };
    m_fetchButton = makeSync(QStringLiteral("Fetch"), QStringLiteral("Download what is new on the remotes. Changes none of your branches."));
    m_fetchButton->setPopupMode(QToolButton::MenuButtonPopup);
    auto *fetchMenu = new QMenu(m_fetchButton);
    m_manageRemotes = fetchMenu->addAction(QStringLiteral("Remotes\u2026"));
    m_manageTags = fetchMenu->addAction(QStringLiteral("Tags\u2026"));
    m_fetchButton->setMenu(fetchMenu);
    m_pullButton = makeSync(QStringLiteral("Pull"), QStringLiteral("Fetch, then bring the remote branch into this one"));
    m_pushButton = makeSync(QStringLiteral("Push"), QStringLiteral("Send this branch to the remote"));
    m_pushButton->setPopupMode(QToolButton::MenuButtonPopup);
    auto *pushMenu = new QMenu(m_pushButton);
    m_pushRemembered = pushMenu->addAction(QString());
    m_pushRemembered->setVisible(false);
    m_pushToRemotes = pushMenu->addAction(QStringLiteral("Push to remotes\u2026"));
    m_forcePush = pushMenu->addAction(QStringLiteral("Force push (with lease)\u2026"));
    m_pushButton->setMenu(pushMenu);
    sync->addStretch(1);
    m_sync->hide();

    // What is running ("Pushing...") and its Cancel button go on a row of their own, so a
    // long text can never make the whole panel wider than its buttons need.
    m_busyRow = new QWidget(this);
    auto *busyLayout = new QHBoxLayout(m_busyRow);
    busyLayout->setContentsMargins(6, 0, 4, 2);
    busyLayout->setSpacing(4);
    m_busyText = new QLabel(m_busyRow);
    m_busyText->setWordWrap(true);
    m_busyText->setMinimumWidth(0);
    m_busyText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_cancelRemote = new QPushButton(QStringLiteral("Cancel"), m_busyRow);
    m_cancelRemote->setFocusPolicy(Qt::NoFocus);
    busyLayout->addWidget(m_busyText, 1);
    busyLayout->addWidget(m_cancelRemote);
    m_busyRow->hide();
    connect(m_fetchButton, &QToolButton::clicked, this, [this] { emit fetchRequested(); });
    connect(m_manageRemotes, &QAction::triggered, this, [this] { emit remotesRequested(); });
    connect(m_manageTags, &QAction::triggered, this, [this] { emit tagsRequested(); });
    connect(m_pullButton, &QToolButton::clicked, this, [this] { emit pullRequested(); });
    connect(m_pushButton, &QToolButton::clicked, this, [this] { emit pushRequested(false); });
    connect(m_pushRemembered, &QAction::triggered, this, [this] { emit pushToRememberedRequested(); });
    connect(m_pushToRemotes, &QAction::triggered, this, [this] { emit pushToRemotesRequested(); });
    connect(m_forcePush, &QAction::triggered, this, [this] { emit pushRequested(true); });
    connect(m_cancelRemote, &QPushButton::clicked, this, [this] { emit cancelRemoteRequested(); });

    m_buttons = new QWidget(this);
    auto *buttons = new QHBoxLayout(m_buttons);
    buttons->setContentsMargins(4, 0, 4, 2);
    buttons->setSpacing(2);
    auto makeButton = [&](const QString &text, const QString &tip) {
        auto *button = new QToolButton(m_buttons);
        button->setText(text);
        button->setToolTip(tip);
        button->setAutoRaise(true);
        button->setEnabled(false);
        buttons->addWidget(button);
        return button;
    };
    m_stageButton = makeButton(QStringLiteral("Stage"), QStringLiteral("Add the selected changes to the next commit"));
    m_unstageButton = makeButton(QStringLiteral("Unstage"), QStringLiteral("Take the selected changes out of the next commit"));
    m_discardButton = makeButton(QStringLiteral("Discard"), QStringLiteral("Throw away the selected changes"));
    buttons->addStretch(1);
    connect(m_stageButton, &QToolButton::clicked, this, [this] {
        if (const Selection sel = selection(); !sel.stage.isEmpty())
            emit stageRequested(sel.stage);
    });
    connect(m_unstageButton, &QToolButton::clicked, this, [this] {
        if (const Selection sel = selection(); !sel.unstage.isEmpty())
            emit unstageRequested(sel.unstage);
    });
    connect(m_discardButton, &QToolButton::clicked, this, [this] {
        if (const Selection sel = selection(); sel.canDiscard())
            emit discardRequested(sel.discardTracked, sel.discardUntracked);
    });
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this] { updateButtons(); });
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree, &QWidget::customContextMenuRequested, this,
            [this](const QPoint &point) { showContextMenu(point); });

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_branch);
    layout->addWidget(m_mergeBanner);
    layout->addWidget(m_rebaseBanner);
    layout->addWidget(m_sync);
    layout->addWidget(m_busyRow);
    layout->addWidget(m_buttons);
    layout->addWidget(m_message, 1);
    layout->addWidget(m_tree, 1);

    showMessage(QStringLiteral("No folder open"));
}

GitPanel::Selection GitPanel::selection() const
{
    Selection result;
    auto addOnce = [](QStringList &list, const QString &path) {
        if (!path.isEmpty() && !list.contains(path))
            list << path;
    };
    auto addRow = [&](const QTreeWidgetItem *row) {
        const QString path = row->data(0, kPathRole).toString();
        const QString orig = row->data(0, kOrigPathRole).toString();
        switch (row->data(0, kGroupRole).toInt()) {
        case Conflicts:
            addOnce(result.stage, path); // staging a conflicted file marks it resolved
            break;
        case Staged:
            addOnce(result.unstage, orig); // a rename is two paths in the index
            addOnce(result.unstage, path);
            break;
        case Unstaged:
            addOnce(result.stage, path);
            addOnce(result.discardTracked, path);
            break;
        case Untracked:
            addOnce(result.stage, path);
            addOnce(result.discardUntracked, path);
            break;
        default:
            break;
        }
    };
    for (const QTreeWidgetItem *item : m_tree->selectedItems()) {
        if (item->parent()) {
            addRow(item);
        } else {
            for (int i = 0; i < item->childCount(); ++i)
                addRow(item->child(i));
        }
    }
    return result;
}

void GitPanel::updateButtons()
{
    const Selection sel = selection();
    m_stageButton->setEnabled(!sel.stage.isEmpty());
    m_unstageButton->setEnabled(!sel.unstage.isEmpty());
    m_discardButton->setEnabled(sel.canDiscard());
}

QStringList GitPanel::selectedConflicts() const
{
    QStringList paths;
    auto add = [&](const QTreeWidgetItem *row) {
        const QString path = row->data(0, kPathRole).toString();
        if (row->data(0, kGroupRole).toInt() == Conflicts && !path.isEmpty() && !paths.contains(path))
            paths << path;
    };
    for (const QTreeWidgetItem *item : m_tree->selectedItems()) {
        if (item->parent()) {
            add(item);
        } else {
            for (int i = 0; i < item->childCount(); ++i)
                add(item->child(i));
        }
    }
    return paths;
}

void GitPanel::showContextMenu(const QPoint &point)
{
    updateButtons();
    QMenu menu(this);
    const QStringList conflicts = selectedConflicts();
    if (!conflicts.isEmpty()) {
        QAction *resolve = menu.addAction(QStringLiteral("Resolve\u2026"));
        resolve->setEnabled(conflicts.size() == 1);
        connect(resolve, &QAction::triggered, this, [this, conflicts] { emit conflictRequested(conflicts.first()); });
        connect(menu.addAction(QStringLiteral("Use Current (ours)")), &QAction::triggered, this,
                [this, conflicts] { emit takeSideRequested(conflicts, true); });
        connect(menu.addAction(QStringLiteral("Use Incoming (theirs)")), &QAction::triggered, this,
                [this, conflicts] { emit takeSideRequested(conflicts, false); });
        menu.addSeparator();
    }
    for (QToolButton *button : {m_stageButton, m_unstageButton, m_discardButton}) {
        QAction *action = menu.addAction(button->text());
        action->setEnabled(button->isEnabled());
        connect(action, &QAction::triggered, button, &QToolButton::click);
    }
    menu.exec(m_tree->viewport()->mapToGlobal(point));
}

void GitPanel::emitTarget(const QTreeWidgetItem *item)
{
    if (m_rebuilding || !item || !item->parent())
        return; // a group heading, or the list is being rebuilt
    if (item->data(0, kGroupRole).toInt() == Conflicts) {
        emit conflictRequested(item->data(0, kPathRole).toString());
        return;
    }
    GitDiffTarget target;
    target.path = item->data(0, kPathRole).toString();
    target.origPath = item->data(0, kOrigPathRole).toString();
    switch (item->data(0, kGroupRole).toInt()) {
    case Staged: target.side = GitDiffSide::Staged; break;
    case Untracked: target.side = GitDiffSide::Untracked; break;
    default: target.side = GitDiffSide::Unstaged; break;
    }
    emit diffRequested(target);
}

void GitPanel::showList(bool list)
{
    m_tree->setVisible(list);
    m_buttons->setVisible(list);
    m_message->setVisible(!list);
}

void GitPanel::setBusy(const QString &what)
{
    m_busy = what;
    updateSync();
}

void GitPanel::setQuickPushRemotes(const QStringList &remotes)
{
    m_quickRemotes = remotes;
    updateSync();
}

void GitPanel::updateSync()
{
    if (!m_shown) {
        m_sync->hide();
        m_busyRow->hide();
        return;
    }
    const GitBranchInfo &b = m_shown->branch;
    const bool busy = !m_busy.isEmpty();
    const bool hasUpstream = !b.upstream.isEmpty();
    const bool onBranch = !b.detached && !b.head.isEmpty();

    m_busyText->setText(m_busy);
    m_busyRow->setVisible(busy);

    m_fetchButton->setEnabled(!busy);

    m_pullButton->setText(b.behind ? QStringLiteral("Pull \u2193%1").arg(b.behind) : QStringLiteral("Pull"));
    m_pullButton->setEnabled(!busy && hasUpstream && !m_shown->merging && !m_shown->rebase.active);
    m_pullButton->setToolTip(!hasUpstream ? QStringLiteral("This branch does not track a remote branch yet: push it first")
                                          : QStringLiteral("Fetch, then bring %1 into this branch").arg(b.upstream));

    if (hasUpstream)
        m_pushButton->setText(b.ahead ? QStringLiteral("Push \u2191%1").arg(b.ahead) : QStringLiteral("Push"));
    else
        m_pushButton->setText(QStringLiteral("Publish"));
    m_pushButton->setEnabled(!busy && onBranch && !b.oid.isEmpty());
    m_pushButton->setToolTip(!onBranch ? QStringLiteral("Switch to a branch to push")
                                       : hasUpstream ? QStringLiteral("Send this branch to %1").arg(b.upstream)
                                                     : QStringLiteral("Send this branch to a remote for the first time"));
    m_forcePush->setEnabled(hasUpstream);
    const bool canPush = !busy && onBranch && !b.oid.isEmpty();
    m_pushToRemotes->setEnabled(canPush);
    m_pushRemembered->setVisible(m_quickRemotes.size() >= 2);
    m_pushRemembered->setText(QStringLiteral("Push to %1").arg(m_quickRemotes.join(QStringLiteral(", "))));
    m_pushRemembered->setEnabled(canPush);
    m_sync->show();
}

void GitPanel::showMessage(const QString &text)
{
    m_shown.reset();
    m_branch->setText(QString());
    m_branch->hide();
    m_mergeBanner->hide();
    m_rebaseBanner->hide();
    m_sync->hide();
    m_busyRow->hide();
    m_message->setText(text);
    m_tree->clear();
    showList(false);
}

QString GitPanel::branchText(const GitBranchInfo &branch)
{
    QString text;
    if (branch.detached)
        text = QStringLiteral("HEAD detached at %1").arg(branch.oid.left(7));
    else
        text = branch.head;
    if (branch.oid.isEmpty() && !branch.detached)
        text += QStringLiteral(" (no commits yet)");
    if (!branch.upstream.isEmpty()) {
        text += QStringLiteral("  \u2192 %1").arg(branch.upstream);
        if (branch.ahead)
            text += QStringLiteral("  \u2191%1").arg(branch.ahead);
        if (branch.behind)
            text += QStringLiteral("  \u2193%1").arg(branch.behind);
    }
    return text;
}

void GitPanel::showStatus(const GitStatus &status)
{
    // Most refreshes find nothing new. Skip the repaint then.
    if (m_shown && *m_shown == status)
        return;
    m_shown = status;

    m_branch->setText(branchText(status.branch));
    m_branch->setToolTip(QStringLiteral("%1\nClick to switch, create or merge branches").arg(m_branch->text()));
    m_branch->show();

    int conflicts = 0;
    for (const GitStatusEntry &entry : status.entries)
        conflicts += entry.unmerged ? 1 : 0;
    m_mergeText->setText(conflicts > 0
                             ? QStringLiteral("Merge in progress: %1 file(s) with conflicts").arg(conflicts)
                             : QStringLiteral("Merge in progress: commit to finish it"));
    m_mergeBanner->setVisible(status.merging);
    if (status.rebase.active) {
        QString where = QStringLiteral("Rebase in progress");
        if (!status.rebase.branch.isEmpty())
            where = QStringLiteral("Rebasing %1").arg(status.rebase.branch);
        if (status.rebase.total > 0)
            where += QStringLiteral(": commit %1 of %2").arg(status.rebase.step).arg(status.rebase.total);
        m_rebaseText->setText(conflicts > 0
                                  ? where + QStringLiteral(" stopped. %1 file(s) with conflicts: fix them and stage them, then Continue.").arg(conflicts)
                                  : where + QStringLiteral(" is ready to continue."));
    }
    m_rebaseContinue->setEnabled(conflicts == 0);
    m_rebaseBanner->setVisible(status.rebase.active);
    updateSync();

    if (status.entries.isEmpty()) {
        m_message->setText(QStringLiteral("No changes"));
        m_tree->clear();
        showList(false);
        return;
    }
    rebuild(status);
    showList(true);
}

void GitPanel::rebuild(const GitStatus &status)
{
    // Keep the scroll position and the current row across the rebuild.
    const int scroll = m_tree->verticalScrollBar()->value();
    int currentGroup = -1;
    QString currentPath;
    if (const QTreeWidgetItem *current = m_tree->currentItem(); current && current->parent()) {
        currentGroup = current->data(0, kGroupRole).toInt();
        currentPath = current->data(0, kPathRole).toString();
    }

    m_rebuilding = true;
    m_tree->setUpdatesEnabled(false);
    m_tree->clear();

    QTreeWidgetItem *groups[GroupCount] = {};
    int counts[GroupCount] = {};
    auto add = [&](Group group, QChar letter, const GitStatusEntry &entry, const QString &tip) {
        if (!groups[group]) {
            // Groups always appear in the order of the enum, whichever is found first.
            int position = 0;
            for (int g = 0; g < group; ++g)
                position += groups[g] != nullptr;
            groups[group] = new QTreeWidgetItem();
            groups[group]->setData(0, kGroupRole, int(group));
            m_tree->insertTopLevelItem(position, groups[group]);
            groups[group]->setFirstColumnSpanned(true);
        }
        auto *item = new QTreeWidgetItem(groups[group]);
        item->setData(0, kGroupRole, int(group));
        item->setData(0, kPathRole, entry.path);
        item->setData(0, kOrigPathRole, entry.origPath);
        item->setText(0, QString(letter));
        item->setForeground(0, QBrush(letterColor(letter)));
        item->setText(1, entry.origPath.isEmpty()
                             ? entry.path
                             : QStringLiteral("%1 \u2192 %2").arg(entry.origPath, entry.path));
        item->setToolTip(0, tip);
        item->setToolTip(1, entry.path);
        ++counts[group];
        if (group == currentGroup && entry.path == currentPath)
            m_tree->setCurrentItem(item);
    };

    for (const GitStatusEntry &entry : status.entries) {
        if (entry.unmerged) {
            add(Conflicts, QLatin1Char('U'), entry, QStringLiteral("Unmerged"));
        } else if (entry.untracked) {
            add(Untracked, QLatin1Char('?'), entry, QStringLiteral("Untracked"));
        } else {
            if (entry.index != GitFileState::Unmodified)
                add(Staged, QLatin1Char(char(entry.index)), entry, stateName(entry.index));
            if (entry.worktree != GitFileState::Unmodified)
                add(Unstaged, QLatin1Char(char(entry.worktree)), entry, stateName(entry.worktree));
        }
    }

    for (int g = 0; g < GroupCount; ++g) {
        if (!groups[g])
            continue;
        groups[g]->setText(0, QStringLiteral("%1 (%2)").arg(groupTitle(g)).arg(counts[g]));
        QFont font = groups[g]->font(0);
        font.setBold(true);
        groups[g]->setFont(0, font);
        groups[g]->setExpanded(!m_collapsed.contains(g));
    }

    m_tree->setUpdatesEnabled(true);
    m_tree->verticalScrollBar()->setValue(scroll);
    m_rebuilding = false;
    updateButtons();
}
