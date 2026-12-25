#include "RemoteDialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
// Names git accepts for a remote, in the simple cases people use.
QString remoteNameProblem(const QString &name, const QList<GitRemote> &existing)
{
    if (name.isEmpty())
        return QString();
    if (name.startsWith(QLatin1Char('-')) || name.startsWith(QLatin1Char('.')))
        return QStringLiteral("The name cannot start with '-' or '.'");
    for (QChar c : name) {
        if (c.unicode() < 0x21 || c.unicode() == 0x7f || QStringLiteral("~^:?*[\\@{}\"'`$;&|<>()").contains(c))
            return QStringLiteral("The name has a character that is not allowed: '%1'").arg(c);
    }
    if (name.contains(QLatin1String("..")) || name.endsWith(QLatin1Char('/')) || name.endsWith(QLatin1String(".lock")))
        return QStringLiteral("Not a valid remote name");
    for (const GitRemote &r : existing) {
        if (r.name == name)
            return QStringLiteral("A remote named '%1' already exists").arg(name);
    }
    return QString();
}
} // namespace

PublishDialog::PublishDialog(const QString &branch, const QList<GitRemote> &remotes, QWidget *parent)
    : QDialog(parent), m_remotes(remotes)
{
    setWindowTitle(QStringLiteral("Publish %1").arg(branch));
    auto *intro = new QLabel(QStringLiteral("%1 has not been pushed yet. Pick where to send it. "
                                            "It will then follow the branch of the same name there.")
                                 .arg(branch),
                             this);
    intro->setWordWrap(true);

    m_remoteBox = new QComboBox(this);
    int preferred = 0;
    for (int i = 0; i < m_remotes.size(); ++i) {
        const GitRemote &r = m_remotes[i];
        m_remoteBox->addItem(QStringLiteral("%1  (%2)").arg(r.name, r.pushUrl.isEmpty() ? r.fetchUrl : r.pushUrl), r.name);
        if (r.name == QLatin1String("origin"))
            preferred = i;
    }
    m_remoteBox->addItem(QStringLiteral("New remote\u2026"), QString());
    m_remoteBox->setCurrentIndex(m_remotes.isEmpty() ? 0 : preferred);

    m_name = new QLineEdit(m_remotes.isEmpty() ? QStringLiteral("origin") : QString(), this);
    m_name->setPlaceholderText(QStringLiteral("Name, such as origin"));
    m_url = new QLineEdit(this);
    m_url->setPlaceholderText(QStringLiteral("Address, such as git@github.com:you/project.git"));
    m_problem = new QLabel(this);
    QPalette red = m_problem->palette();
    red.setColor(QPalette::WindowText, QColor(200, 50, 45));
    m_problem->setPalette(red);
    m_problem->setWordWrap(true);

    auto *form = new QFormLayout(this);
    form->addRow(intro);
    form->addRow(QStringLiteral("Remote"), m_remoteBox);
    form->addRow(QStringLiteral("Name"), m_name);
    form->addRow(QStringLiteral("Address"), m_url);
    form->addRow(m_problem);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_publish = buttons->addButton(QStringLiteral("Publish"), QDialogButtonBox::AcceptRole);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_remoteBox, &QComboBox::currentIndexChanged, this, [this] { update(); });
    connect(m_name, &QLineEdit::textChanged, this, [this] { update(); });
    connect(m_url, &QLineEdit::textChanged, this, [this] { update(); });
    update();
}

bool PublishDialog::creating() const
{
    return m_remoteBox->currentData().toString().isEmpty();
}

QString PublishDialog::remote() const
{
    return creating() ? m_name->text().trimmed() : m_remoteBox->currentData().toString();
}

QString PublishDialog::newRemoteUrl() const
{
    return creating() ? m_url->text().trimmed() : QString();
}

QString PublishDialog::problem() const
{
    if (!creating())
        return QString();
    const QString name = m_name->text().trimmed();
    const QString url = m_url->text().trimmed();
    if (const QString p = remoteNameProblem(name, m_remotes); !p.isEmpty())
        return p;
    if (url.startsWith(QLatin1Char('-')))
        return QStringLiteral("The address cannot start with '-'");
    return QString();
}

bool PublishDialog::canPublish() const
{
    if (!creating())
        return true;
    return !m_name->text().trimmed().isEmpty() && !m_url->text().trimmed().isEmpty() && problem().isEmpty();
}

void PublishDialog::chooseNewRemote(const QString &name, const QString &url)
{
    m_remoteBox->setCurrentIndex(m_remoteBox->count() - 1);
    m_name->setText(name);
    m_url->setText(url);
}

void PublishDialog::update()
{
    const bool make = creating();
    for (QWidget *w : {static_cast<QWidget *>(m_name), static_cast<QWidget *>(m_url)}) {
        w->setVisible(make);
        if (auto *form = qobject_cast<QFormLayout *>(layout()))
            form->labelForField(w)->setVisible(make);
    }
    m_problem->setText(problem());
    m_publish->setEnabled(canPublish());
}

PushToDialog::PushToDialog(const QString &branch, const QList<GitRemote> &remotes, const QStringList &ticked,
                           QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Push %1 to").arg(branch));
    auto *intro = new QLabel(QStringLiteral("Send %1 to each remote you tick, one after the other. "
                                            "If one refuses, the others still go.")
                                 .arg(branch),
                             this);
    intro->setWordWrap(true);
    m_list = new QListWidget(this);
    for (const GitRemote &r : remotes) {
        auto *item = new QListWidgetItem(QStringLiteral("%1   %2").arg(r.name, r.pushUrl.isEmpty() ? r.fetchUrl : r.pushUrl), m_list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        bool startTicked = ticked.isEmpty() || ticked.contains(r.name);
        item->setCheckState(startTicked ? Qt::Checked : Qt::Unchecked);
        item->setData(Qt::UserRole, r.name);
    }
    m_force = new QCheckBox(QStringLiteral("Overwrite with lease (after amending or rebasing)"), this);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_list);
    layout->addWidget(m_force);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_push = buttons->addButton(QStringLiteral("Push"), QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_list, &QListWidget::itemChanged, this, [this] { update(); });
    update();
}

QStringList PushToDialog::selectedRemotes() const
{
    QStringList names;
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->checkState() == Qt::Checked)
            names << m_list->item(i)->data(Qt::UserRole).toString();
    }
    return names;
}

bool PushToDialog::forceWithLease() const
{
    return m_force->isChecked();
}

void PushToDialog::setChecked(const QString &remote, bool checked)
{
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(Qt::UserRole).toString() == remote)
            m_list->item(i)->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    }
}

bool PushToDialog::canPush() const
{
    return !selectedRemotes().isEmpty();
}

void PushToDialog::update()
{
    m_push->setEnabled(canPush());
}
