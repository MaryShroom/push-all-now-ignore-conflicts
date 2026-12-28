#include "BranchDialog.h"

#include "git/BranchName.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
constexpr int kNameRole = Qt::UserRole + 1;
constexpr int kIndexRole = Qt::UserRole + 2; // index into the branch list, -1 for headings
} // namespace

MergeOptionsDialog::MergeOptionsDialog(const QString &branch, const QString &into, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Merge %1 into %2").arg(branch, into));
    m_mode = new QComboBox(this);
    m_mode->addItem(QStringLiteral("Fast-forward when possible"), int(GitMergeMode::FastForwardIfPossible));
    m_mode->addItem(QStringLiteral("Always create a merge commit"), int(GitMergeMode::NoFastForward));
    m_mode->addItem(QStringLiteral("Only fast-forward (otherwise stop)"), int(GitMergeMode::FastForwardOnly));
    m_message = new QLineEdit(this);
    m_message->setPlaceholderText(QStringLiteral("Merge branch '%1' into %2").arg(branch, into));

    auto *hint = new QLabel(QStringLiteral("A fast-forward only moves the branch, so it has no message."), this);
    hint->setWordWrap(true);
    auto update = [this, hint] {
        const bool ffOnly = mode() == GitMergeMode::FastForwardOnly;
        m_message->setEnabled(!ffOnly);
        hint->setVisible(mode() != GitMergeMode::NoFastForward);
    };
    connect(m_mode, &QComboBox::currentIndexChanged, this, update);
    update();

    auto *form = new QFormLayout(this);
    form->addRow(QStringLiteral("How"), m_mode);
    form->addRow(QStringLiteral("Message"), m_message);
    form->addRow(hint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    buttons->addButton(QStringLiteral("Merge"), QDialogButtonBox::AcceptRole);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(buttons);
}

GitMergeMode MergeOptionsDialog::mode() const
{
    return static_cast<GitMergeMode>(m_mode->currentData().toInt());
}

QString MergeOptionsDialog::message() const
{
    return m_message->isEnabled() ? m_message->text().trimmed() : QString();
}

BranchDialog::BranchDialog(const QList<GitBranch> &branches, QWidget *parent)
    : QDialog(parent), m_branches(branches)
{
    setWindowTitle(QStringLiteral("Branches"));
    resize(520, 480);
    for (const GitBranch &b : m_branches) {
        if (b.current)
            m_current = b.name;
    }

    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(QStringLiteral("Filter branches"));
    m_filter->setClearButtonEnabled(true);

    m_list = new QListWidget(this);
    m_list->setUniformItemSizes(true);
    m_details = new QLabel(this);
    m_details->setWordWrap(true);
    m_details->setMinimumHeight(m_details->fontMetrics().lineSpacing() * 2);

    m_switch = new QPushButton(QStringLiteral("Switch"), this);
    m_merge = new QPushButton(QStringLiteral("Merge into current\u2026"), this);
    m_rebase = new QPushButton(QStringLiteral("Rebase onto this\u2026"), this);
    m_delete = new QPushButton(QStringLiteral("Delete"), this);
    auto *actions = new QHBoxLayout;
    actions->addWidget(m_switch);
    actions->addWidget(m_merge);
    actions->addWidget(m_rebase);
    actions->addWidget(m_delete);
    actions->addStretch(1);

    auto *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);

    m_newName = new QLineEdit(this);
    m_newName->setPlaceholderText(QStringLiteral("New branch name"));
    m_newFrom = new QLabel(this);
    m_newProblem = new QLabel(this);
    QPalette red = m_newProblem->palette();
    red.setColor(QPalette::WindowText, QColor(200, 50, 45));
    m_newProblem->setPalette(red);
    m_switchAfter = new QCheckBox(QStringLiteral("Switch to it"), this);
    m_switchAfter->setChecked(true);
    m_create = new QPushButton(QStringLiteral("Create"), this);
    auto *createRow = new QHBoxLayout;
    createRow->addWidget(m_newName, 1);
    createRow->addWidget(m_switchAfter);
    createRow->addWidget(m_create);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_filter);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_details);
    layout->addLayout(actions);
    layout->addWidget(line);
    layout->addLayout(createRow);
    layout->addWidget(m_newFrom);
    layout->addWidget(m_newProblem);

    connect(m_filter, &QLineEdit::textChanged, this, [this] { populate(); });
    connect(m_filter, &QLineEdit::returnPressed, this, [this] { doSwitch(); });
    connect(m_list, &QListWidget::currentItemChanged, this, [this] { updateButtons(); });
    connect(m_list, &QListWidget::itemActivated, this, [this] { doSwitch(); });
    connect(m_switch, &QPushButton::clicked, this, [this] { doSwitch(); });
    connect(m_merge, &QPushButton::clicked, this, [this] { doMerge(); });
    connect(m_rebase, &QPushButton::clicked, this, [this] { doRebase(); });
    connect(m_delete, &QPushButton::clicked, this, [this] { doDelete(); });
    connect(m_create, &QPushButton::clicked, this, [this] { doCreate(); });
    connect(m_newName, &QLineEdit::textChanged, this, [this] { updateButtons(); });
    connect(m_newName, &QLineEdit::returnPressed, this, [this] { doCreate(); });
    connect(m_switchAfter, &QCheckBox::toggled, this, [this] { updateButtons(); });

    populate();
    // Start on the current branch's neighbours: the first branch that is not it, else it.
    m_filter->setFocus();
}

void BranchDialog::populate()
{
    const QString needle = m_filter->text().trimmed();
    const QString selectedBefore = selectedName();
    m_list->clear();

    auto addSection = [&](bool remote, const QString &title) {
        QList<int> indexes;
        for (int i = 0; i < m_branches.size(); ++i) {
            const GitBranch &b = m_branches[i];
            if (b.remote == remote && (needle.isEmpty() || b.name.contains(needle, Qt::CaseInsensitive)))
                indexes << i;
        }
        if (indexes.isEmpty())
            return;
        auto *heading = new QListWidgetItem(title, m_list);
        heading->setFlags(Qt::NoItemFlags);
        QFont font = heading->font();
        font.setBold(true);
        heading->setFont(font);
        heading->setData(kIndexRole, -1);
        for (int i : indexes) {
            const GitBranch &b = m_branches[i];
            QString text = (b.current ? QStringLiteral("\u25CF ") : QStringLiteral("    ")) + b.name;
            // A local branch shows how it stands against its upstream; a remote branch,
            // how it stands against the branch we are on (it has no upstream of its own).
            const int ahead = b.remote ? (b.hasHeadCompare ? b.headAhead : 0) : b.ahead;
            const int behind = b.remote ? (b.hasHeadCompare ? b.headBehind : 0) : b.behind;
            if (ahead)
                text += QStringLiteral("  \u2191%1").arg(ahead);
            if (behind)
                text += QStringLiteral("  \u2193%1").arg(behind);
            if (!b.subject.isEmpty())
                text += QStringLiteral("   \u00B7 %1").arg(b.subject);
            auto *item = new QListWidgetItem(text, m_list);
            item->setData(kNameRole, b.name);
            item->setData(kIndexRole, i);
            if (b.current) {
                QFont bold = item->font();
                bold.setBold(true);
                item->setFont(bold);
            }
        }
    };
    addSection(false, QStringLiteral("Local branches"));
    addSection(true, QStringLiteral("Remote branches"));

    // Keep the selection if it survived the filter, else take the first branch.
    bool found = false;
    for (int row = 0; row < m_list->count() && !found; ++row) {
        if (m_list->item(row)->data(kNameRole).toString() == selectedBefore && !selectedBefore.isEmpty()) {
            m_list->setCurrentRow(row);
            found = true;
        }
    }
    for (int row = 0; row < m_list->count() && !found; ++row) {
        if (m_list->item(row)->data(kIndexRole).toInt() >= 0) {
            m_list->setCurrentRow(row);
            found = true;
        }
    }
    updateButtons();
}

const GitBranch *BranchDialog::selected() const
{
    const QListWidgetItem *item = m_list->currentItem();
    if (!item)
        return nullptr;
    const int index = item->data(kIndexRole).toInt();
    return index >= 0 && index < m_branches.size() ? &m_branches[index] : nullptr;
}

QString BranchDialog::selectedName() const
{
    const GitBranch *b = selected();
    return b ? b->name : QString();
}

bool BranchDialog::select(const QString &name)
{
    for (int row = 0; row < m_list->count(); ++row) {
        if (m_list->item(row)->data(kNameRole).toString() == name) {
            m_list->setCurrentRow(row);
            return true;
        }
    }
    return false;
}

void BranchDialog::setFilter(const QString &text) { m_filter->setText(text); }

QString BranchDialog::rowText(const QString &branch) const
{
    for (int row = 0; row < m_list->count(); ++row) {
        if (m_list->item(row)->data(kNameRole).toString() == branch)
            return m_list->item(row)->text();
    }
    return {};
}

QString BranchDialog::detailsText() const
{
    return m_details->text();
}

int BranchDialog::visibleBranchCount() const
{
    int count = 0;
    for (int row = 0; row < m_list->count(); ++row)
        count += m_list->item(row)->data(kIndexRole).toInt() >= 0 ? 1 : 0;
    return count;
}

bool BranchDialog::localExists(const QString &name) const
{
    for (const GitBranch &b : m_branches) {
        if (!b.remote && b.name == name)
            return true;
    }
    return false;
}

// "origin/feature/x" -> "feature/x": what a local branch tracking it is called.
QString BranchDialog::localNameFor(const GitBranch &branch) const
{
    if (!branch.remote)
        return branch.name;
    return branch.name.mid(branch.name.indexOf(QLatin1Char('/')) + 1);
}

QString BranchDialog::createProblem() const
{
    const QString name = m_newName->text();
    if (name.isEmpty())
        return {};
    const QString problem = gitBranchNameProblem(name);
    if (!problem.isEmpty())
        return problem;
    if (localExists(name))
        return QStringLiteral("A branch named '%1' already exists").arg(name);
    return {};
}

void BranchDialog::updateButtons()
{
    const GitBranch *b = selected();
    // A remote branch whose local twin is the branch we are on: nothing to switch to.
    const bool isCurrentTwin = b && b->remote && !m_current.isEmpty() && localNameFor(*b) == m_current;
    m_switch->setEnabled(b && !b->current && !isCurrentTwin);
    m_switch->setToolTip(isCurrentTwin ? QStringLiteral("You are already on %1, which is this branch here. "
                                                        "To send it to a remote, use the arrow next to Push.")
                                             .arg(m_current)
                                       : QString());
    m_merge->setEnabled(b && !b->current);
    // Rebasing moves the branch we are on, so there must be one.
    m_rebase->setEnabled(b && !b->current && !m_current.isEmpty());
    m_delete->setEnabled(b && !b->remote && !b->current);

    if (b) {
        QString text = b->name;
        if (!b->upstream.isEmpty())
            text += QStringLiteral("  \u2192 %1").arg(b->upstream);
        if (b->upstreamGone)
            text += QStringLiteral(" (gone from the remote)");
        if (b->remote && b->hasHeadCompare && !m_current.isEmpty()) {
            auto n = [](int c) { return c == 1 ? QStringLiteral("1 commit") : QStringLiteral("%1 commits").arg(c); };
            if (!b->headAhead && !b->headBehind)
                text += QStringLiteral("\\nSame as %1").arg(m_current);
            else
                text += QStringLiteral("\\n%1 ahead of and %2 behind %3")
                            .arg(n(b->headAhead), n(b->headBehind), m_current);
        }
        if (!b->oid.isEmpty())
            text += QStringLiteral("\\n%1  %2").arg(b->oid, b->subject);
        text.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
        m_details->setText(text);
        m_merge->setText(QStringLiteral("Merge into %1\u2026").arg(m_current.isEmpty() ? QStringLiteral("HEAD") : m_current));
        m_rebase->setText(QStringLiteral("Rebase %1 onto this\u2026").arg(m_current.isEmpty() ? QStringLiteral("HEAD") : m_current));
    } else {
        m_details->setText(QString());
    }

    m_newFrom->setText(QStringLiteral("New branch starts at %1")
                           .arg(b ? b->name : (m_current.isEmpty() ? QStringLiteral("HEAD") : m_current)));
    const QString problem = createProblem();
    m_newProblem->setText(problem);
    m_create->setEnabled(!m_newName->text().isEmpty() && problem.isEmpty());
    m_create->setText(m_switchAfter->isChecked() ? QStringLiteral("Create and switch") : QStringLiteral("Create"));
}

void BranchDialog::doSwitch()
{
    const GitBranch *b = selected();
    if (!b || b->current || !m_switch->isEnabled())
        return;
    if (!b->remote) {
        emit switchRequested(b->name);
    } else {
        const QString local = localNameFor(*b);
        if (localExists(local))
            emit switchRequested(local); // already have a local branch for it
        else
            emit createRequested(local, b->name, true); // a new local branch tracking it
    }
    accept();
}

void BranchDialog::doMerge()
{
    const GitBranch *b = selected();
    if (!b || b->current)
        return;
    const QString name = b->name;
    MergeOptionsDialog options(name, m_current.isEmpty() ? QStringLiteral("HEAD") : m_current, this);
    if (options.exec() != QDialog::Accepted)
        return;
    emit mergeRequested(name, options.mode(), options.message());
    accept();
}

void BranchDialog::doRebase()
{
    const GitBranch *b = selected();
    if (!b || b->current || m_current.isEmpty())
        return;
    emit rebaseRequested(b->name);
    accept();
}

void BranchDialog::doDelete()
{
    const GitBranch *b = selected();
    if (!b || b->remote || b->current)
        return;
    emit deleteRequested(b->name);
    accept();
}

void BranchDialog::doCreate()
{
    if (!m_create->isEnabled())
        return;
    const GitBranch *b = selected();
    // Only start from the selection if the user picked one on purpose: the
    // list always has something selected, so say it in the label (see updateButtons).
    emit createRequested(m_newName->text(), b ? b->name : QString(), m_switchAfter->isChecked());
    accept();
}
