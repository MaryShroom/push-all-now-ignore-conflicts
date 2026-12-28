#include "RebaseDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

const GitRebaseAction kActions[] = {GitRebaseAction::Pick, GitRebaseAction::Drop, GitRebaseAction::Squash,
                                    GitRebaseAction::Fixup};

QString actionName(GitRebaseAction action)
{
    switch (action) {
    case GitRebaseAction::Pick: return QStringLiteral("Keep");
    case GitRebaseAction::Drop: return QStringLiteral("Drop");
    case GitRebaseAction::Squash: return QStringLiteral("Squash");
    case GitRebaseAction::Fixup: return QStringLiteral("Fixup");
    }
    return {};
}

QString actionHint(GitRebaseAction action)
{
    switch (action) {
    case GitRebaseAction::Pick: return QStringLiteral("Replay the commit as it is");
    case GitRebaseAction::Drop: return QStringLiteral("Leave the commit out, with its changes");
    case GitRebaseAction::Squash: return QStringLiteral("Fold into the commit above and keep both messages");
    case GitRebaseAction::Fixup: return QStringLiteral("Fold into the commit above and keep only its message");
    }
    return {};
}

} // namespace

RebaseDialog::RebaseDialog(const QString &branch, const QString &onto, const QList<GitCommit> &commits, int pushed,
                           QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Rebase %1 onto %2").arg(branch, onto));
    resize(640, 420);

    for (const GitCommit &commit : commits)
        m_original.append({commit.hash, GitRebaseAction::Pick, commit.subject});
    m_steps = m_original;

    auto *intro = new QLabel(QStringLiteral("Replay the commits of <b>%1</b> on top of <b>%2</b>.").arg(branch.toHtmlEscaped(),
                                                                                                    onto.toHtmlEscaped()),
                             this);
    intro->setWordWrap(true);

    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    QStringList notes;
    if (commits.isEmpty())
        notes << QStringLiteral("There are no commits to replay. This only moves the branch forward, if it can.");
    else
        notes << QStringLiteral("Change the list to reorder, drop or combine commits. Leave it as it is for a plain rebase.");
    if (pushed > 0)
        notes << QStringLiteral("At least %1 of these commits are already on the remote. Rebasing rewrites them, "
                                "so the next push has to be a force push.")
                     .arg(pushed);
    m_note->setText(notes.join(QStringLiteral("\n")));

    m_table = new QTableWidget(this);
    m_table->setColumnCount(3);
    m_table->setHorizontalHeaderLabels({QStringLiteral("Action"), QStringLiteral("Commit"), QStringLiteral("Message")});
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setStretchLastSection(true);

    m_up = new QPushButton(QStringLiteral("Move Up"), this);
    m_down = new QPushButton(QStringLiteral("Move Down"), this);
    auto *side = new QVBoxLayout;
    side->addWidget(m_up);
    side->addWidget(m_down);
    side->addStretch(1);
    auto *middle = new QHBoxLayout;
    middle->addWidget(m_table, 1);
    middle->addLayout(side);

    m_problem = new QLabel(this);
    m_problem->setWordWrap(true);
    m_problem->setStyleSheet(QStringLiteral("color: #c0392b;"));
    m_problem->hide();

    auto *buttons = new QDialogButtonBox(this);
    m_rebase = buttons->addButton(QStringLiteral("Rebase"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_note);
    layout->addLayout(middle, 1);
    layout->addWidget(m_problem);
    layout->addWidget(buttons);

    connect(m_up, &QPushButton::clicked, this, [this] { moveRow(m_table->currentRow(), -1); });
    connect(m_down, &QPushButton::clicked, this, [this] { moveRow(m_table->currentRow(), +1); });
    connect(m_table, &QTableWidget::currentCellChanged, this, [this] {
        const int row = m_table->currentRow();
        m_up->setEnabled(row > 0);
        m_down->setEnabled(row >= 0 && row + 1 < rowCount());
    });

    rebuild();
    if (rowCount() > 0)
        selectRow(0);
}

QList<GitRebaseStep> RebaseDialog::steps() const
{
    return m_steps;
}

bool RebaseDialog::isPlain() const
{
    return m_steps == m_original;
}

QString RebaseDialog::problemText() const
{
    return m_problem->isHidden() ? QString() : m_problem->text();
}

QString RebaseDialog::noteText() const
{
    return m_note->text();
}

QString RebaseDialog::rowSubject(int row) const
{
    return row >= 0 && row < m_steps.size() ? m_steps[row].subject : QString();
}

void RebaseDialog::selectRow(int row)
{
    m_table->setCurrentCell(row, 1);
}

void RebaseDialog::setAction(int row, GitRebaseAction action)
{
    if (row < 0 || row >= m_steps.size() || m_steps[row].action == action)
        return;
    m_steps[row].action = action;
    rebuild();
}

void RebaseDialog::moveRow(int row, int delta)
{
    const int target = row + delta;
    if (row < 0 || row >= m_steps.size() || target < 0 || target >= m_steps.size())
        return;
    m_steps.move(row, target);
    rebuild();
    selectRow(target);
}

void RebaseDialog::rebuild()
{
    const int current = m_table->currentRow();
    m_table->setRowCount(0);
    m_table->setRowCount(int(m_steps.size()));
    for (int row = 0; row < m_steps.size(); ++row) {
        const GitRebaseStep &step = m_steps[row];
        auto *combo = new QComboBox;
        for (const GitRebaseAction action : kActions) {
            combo->addItem(actionName(action), int(action));
            combo->setItemData(combo->count() - 1, actionHint(action), Qt::ToolTipRole);
        }
        combo->setCurrentIndex(combo->findData(int(step.action)));
        connect(combo, &QComboBox::activated, this, [this, row, combo] {
            setAction(row, static_cast<GitRebaseAction>(combo->currentData().toInt()));
        });
        m_table->setCellWidget(row, 0, combo);
        auto *hash = new QTableWidgetItem(step.hash.left(7));
        hash->setToolTip(step.hash);
        m_table->setItem(row, 1, hash);
        auto *subject = new QTableWidgetItem(step.subject);
        if (step.action == GitRebaseAction::Drop) {
            QFont font = subject->font();
            font.setStrikeOut(true);
            subject->setFont(font);
        }
        m_table->setItem(row, 2, subject);
    }
    if (current >= 0 && current < m_steps.size())
        m_table->setCurrentCell(current, 1);
    m_table->setEnabled(!m_steps.isEmpty());
    const int row = m_table->currentRow();
    m_up->setEnabled(row > 0);
    m_down->setEnabled(row >= 0 && row + 1 < m_steps.size());
    validate();
}

void RebaseDialog::validate()
{
    QString problem;
    bool havePick = false;
    bool anyKept = false;
    for (const GitRebaseStep &step : m_steps) {
        if (step.action == GitRebaseAction::Drop)
            continue;
        anyKept = true;
        if (step.action == GitRebaseAction::Pick)
            havePick = true;
        else if (!havePick) {
            problem = QStringLiteral("The first commit that stays cannot be squashed or fixed up: there is nothing above it to fold into.");
            break;
        }
    }
    if (problem.isEmpty() && !m_steps.isEmpty() && !anyKept)
        problem = QStringLiteral("Every commit is dropped. Nothing would be left to rebase.");
    m_problem->setText(problem);
    m_problem->setVisible(!problem.isEmpty());
    m_rebase->setEnabled(problem.isEmpty());
}
