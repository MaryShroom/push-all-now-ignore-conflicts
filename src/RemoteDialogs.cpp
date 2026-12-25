#include "RemoteDialogs.h"

#include "git/BranchName.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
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

// Where a push to the remote goes, short: the first address, and how many more.
QString pushTarget(const GitRemote &r)
{
    const QStringList addresses = r.pushAddresses();
    QString text = addresses.first();
    if (addresses.size() > 1)
        text += QStringLiteral(" +%1 more").arg(addresses.size() - 1);
    return text;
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
        m_remoteBox->addItem(QStringLiteral("%1  (%2)").arg(r.name, pushTarget(r)), r.name);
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
    form->addRow(QStringLiteral("Fetch address"), m_url);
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
        auto *item = new QListWidgetItem(QStringLiteral("%1   %2").arg(r.name, pushTarget(r)), m_list);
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

// ---- RemotesDialog ----

RemotesDialog::RemotesDialog(const QList<GitRemote> &remotes, QWidget *parent) : QDialog(parent), m_remotes(remotes)
{
    setWindowTitle(QStringLiteral("Remotes"));
    resize(560, 560);
    m_list = new QListWidget(this);
    m_name = new QLineEdit(this);
    m_name->setPlaceholderText(QStringLiteral("Name, such as origin"));
    m_url = new QLineEdit(this);
    m_url->setPlaceholderText(QStringLiteral("Address, such as git@github.com:you/project.git"));
    m_problem = new QLabel(this);
    m_problem->setWordWrap(true);

    m_add = new QPushButton(QStringLiteral("Add"), this);
    m_rename = new QPushButton(QStringLiteral("Rename"), this);
    m_setUrl = new QPushButton(QStringLiteral("Change fetch address"), this);
    m_remove = new QPushButton(QStringLiteral("Remove\u2026"), this);
    for (QPushButton *b : {m_add, m_rename, m_setUrl, m_remove})
        b->setAutoDefault(false);

    auto *form = new QFormLayout;
    form->addRow(QStringLiteral("Name"), m_name);
    form->addRow(QStringLiteral("Address"), m_url);
    auto *row = new QHBoxLayout;
    row->addWidget(m_add);
    row->addWidget(m_rename);
    row->addWidget(m_setUrl);
    row->addStretch(1);
    row->addWidget(m_remove);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(QStringLiteral("Pick a remote to rename it, change its address or remove it. "
                                                "Fill in both fields and press Add for a new one."),
                                 this));
    layout->addWidget(m_list, 1);
    layout->addLayout(form);
    layout->addWidget(m_problem);
    layout->addLayout(row);

    m_pushList = new QListWidget(this);
    m_pushList->setMaximumHeight(96);
    m_pushUrl = new QLineEdit(this);
    m_pushUrl->setPlaceholderText(QStringLiteral("Push address, such as git@gitlab.com:you/project.git"));
    m_addPush = new QPushButton(QStringLiteral("Add push address"), this);
    m_changePush = new QPushButton(QStringLiteral("Change"), this);
    m_removePush = new QPushButton(QStringLiteral("Remove"), this);
    for (QPushButton *b : {m_addPush, m_changePush, m_removePush})
        b->setAutoDefault(false);
    auto *pushRow = new QHBoxLayout;
    pushRow->addWidget(m_addPush);
    pushRow->addWidget(m_changePush);
    pushRow->addWidget(m_removePush);
    pushRow->addStretch(1);
    layout->addWidget(new QLabel(QStringLiteral("<b>Push addresses</b> of the picked remote. A push goes to each, in this order. "
                                                "Several let one push update the same project on two hosts."),
                                 this));
    layout->addWidget(m_pushList);
    layout->addWidget(m_pushUrl);
    layout->addLayout(pushRow);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) {
        if (const GitRemote *r = selectedRemote()) {
            m_name->setText(r->name);
            m_url->setText(r->fetchUrl);
        }
        m_pushUrl->clear();
        m_pushList->blockSignals(true);
        m_pushList->clear(); // another remote: nothing is picked, even if it lists the same address
        m_pushList->blockSignals(false);
        showPushAddresses();
        update();
    });
    connect(m_pushList, &QListWidget::currentRowChanged, this, [this](int) {
        if (!selectedPushAddress().isEmpty())
            m_pushUrl->setText(selectedPushAddress());
        update();
    });
    connect(m_pushUrl, &QLineEdit::textChanged, this, [this] { update(); });
    connect(m_addPush, &QPushButton::clicked, this, [this] { clickAddPushUrl(); });
    connect(m_changePush, &QPushButton::clicked, this, [this] { clickChangePushUrl(); });
    connect(m_removePush, &QPushButton::clicked, this, [this] { clickRemovePushUrl(); });
    connect(m_name, &QLineEdit::textChanged, this, [this] { update(); });
    connect(m_url, &QLineEdit::textChanged, this, [this] { update(); });
    connect(m_add, &QPushButton::clicked, this, [this] { clickAdd(); });
    connect(m_rename, &QPushButton::clicked, this, [this] { clickRename(); });
    connect(m_setUrl, &QPushButton::clicked, this, [this] { clickSetUrl(); });
    connect(m_remove, &QPushButton::clicked, this, [this] { clickRemove(); });
    setRemotes(remotes);
}

void RemotesDialog::setRemotes(const QList<GitRemote> &remotes)
{
    const QString before = selectedName();
    const QString typedName = m_name->text();
    m_remotes = remotes;
    m_list->blockSignals(true);
    m_list->clear();
    for (const GitRemote &r : m_remotes) {
        auto *item = new QListWidgetItem(QStringLiteral("%1   %2").arg(r.name, r.fetchUrl), m_list);
        item->setData(Qt::UserRole, r.name);
    }
    // Keep the selection if the remote is still there (a rename moves it to the new name).
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(Qt::UserRole).toString() == before ||
            (!typedName.isEmpty() && m_list->item(i)->data(Qt::UserRole).toString() == typedName)) {
            m_list->setCurrentRow(i);
            break;
        }
    }
    m_list->blockSignals(false);
    if (const GitRemote *r = selectedRemote()) {
        m_name->setText(r->name);
        m_url->setText(r->fetchUrl);
    } else {
        m_name->clear();
        m_url->clear();
    }
    const QString pushBefore = m_pushUrl->text();
    showPushAddresses();
    m_pushUrl->setText(selectedPushAddress().isEmpty() ? QString() : pushBefore);
    update();
}

void RemotesDialog::showPushAddresses()
{
    const QString before = selectedPushAddress();
    m_pushList->blockSignals(true);
    m_pushList->clear();
    if (const GitRemote *r = selectedRemote()) {
        for (const QString &address : r->pushAddresses()) {
            auto *item = new QListWidgetItem(r->pushesElsewhere() ? address
                                                                  : address + QStringLiteral("   (same as the fetch address)"),
                                             m_pushList);
            item->setData(Qt::UserRole, address);
            if (address == before)
                m_pushList->setCurrentItem(item);
        }
    }
    m_pushList->blockSignals(false);
}

QString RemotesDialog::selectedPushAddress() const
{
    const QListWidgetItem *item = m_pushList->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

QStringList RemotesDialog::pushAddresses() const
{
    QStringList list;
    for (int i = 0; i < m_pushList->count(); ++i)
        list << m_pushList->item(i)->data(Qt::UserRole).toString();
    return list;
}

void RemotesDialog::selectPushAddress(const QString &url)
{
    for (int i = 0; i < m_pushList->count(); ++i) {
        if (m_pushList->item(i)->data(Qt::UserRole).toString() == url)
            m_pushList->setCurrentRow(i);
    }
}

void RemotesDialog::setPushField(const QString &url)
{
    m_pushUrl->setText(url);
}

bool RemotesDialog::canAddPushUrl() const
{
    const QString url = m_pushUrl->text().trimmed();
    return selectedRemote() && !url.isEmpty() && !url.startsWith(QLatin1Char('-')) && !pushAddresses().contains(url);
}

bool RemotesDialog::canChangePushUrl() const
{
    const QString url = m_pushUrl->text().trimmed();
    const QString picked = selectedPushAddress();
    return !picked.isEmpty() && !url.isEmpty() && url != picked && !url.startsWith(QLatin1Char('-')) &&
           !pushAddresses().contains(url);
}

bool RemotesDialog::canRemovePushUrl() const
{
    const GitRemote *r = selectedRemote();
    return r && !selectedPushAddress().isEmpty() && r->pushesElsewhere(); // the default has nothing to remove
}

void RemotesDialog::clickAddPushUrl()
{
    if (canAddPushUrl())
        emit addPushUrlRequested(selectedName(), m_pushUrl->text().trimmed());
}

void RemotesDialog::clickChangePushUrl()
{
    if (canChangePushUrl())
        emit setPushUrlRequested(selectedName(), selectedPushAddress(), m_pushUrl->text().trimmed());
}

void RemotesDialog::clickRemovePushUrl()
{
    if (canRemovePushUrl())
        emit removePushUrlRequested(selectedName(), selectedPushAddress());
}

QString RemotesDialog::selectedName() const
{
    const QListWidgetItem *item = m_list->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

const GitRemote *RemotesDialog::selectedRemote() const
{
    const QString name = selectedName();
    for (const GitRemote &r : m_remotes) {
        if (r.name == name)
            return &r;
    }
    return nullptr;
}

QString RemotesDialog::problem() const
{
    const GitRemote *sel = selectedRemote();
    const QString name = m_name->text().trimmed();
    if (name.isEmpty() || (sel && name == sel->name))
        return {};
    return remoteNameProblem(name, m_remotes);
}

bool RemotesDialog::canAdd() const
{
    return !m_name->text().trimmed().isEmpty() && !m_url->text().trimmed().isEmpty() && problem().isEmpty() &&
           !m_url->text().trimmed().startsWith(QLatin1Char('-')) &&
           !(selectedRemote() && m_name->text().trimmed() == selectedRemote()->name);
}

bool RemotesDialog::canRename() const
{
    const GitRemote *sel = selectedRemote();
    const QString name = m_name->text().trimmed();
    return sel && !name.isEmpty() && name != sel->name && problem().isEmpty();
}

bool RemotesDialog::canSetUrl() const
{
    const GitRemote *sel = selectedRemote();
    const QString url = m_url->text().trimmed();
    return sel && !url.isEmpty() && url != sel->fetchUrl && !url.startsWith(QLatin1Char('-'));
}

bool RemotesDialog::canRemove() const
{
    return selectedRemote() != nullptr;
}

void RemotesDialog::clickAdd()
{
    if (canAdd())
        emit addRequested(m_name->text().trimmed(), m_url->text().trimmed());
}

void RemotesDialog::clickRename()
{
    if (canRename())
        emit renameRequested(selectedName(), m_name->text().trimmed());
}

void RemotesDialog::clickSetUrl()
{
    if (canSetUrl())
        emit setUrlRequested(selectedName(), m_url->text().trimmed());
}

void RemotesDialog::clickRemove()
{
    if (canRemove())
        emit removeRequested(selectedName());
}

int RemotesDialog::remoteCount() const
{
    return m_list->count();
}

void RemotesDialog::select(const QString &remote)
{
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(Qt::UserRole).toString() == remote)
            m_list->setCurrentRow(i);
    }
}

void RemotesDialog::setFields(const QString &name, const QString &url)
{
    m_name->setText(name);
    m_url->setText(url);
}

void RemotesDialog::update()
{
    m_problem->setText(problem());
    m_add->setEnabled(canAdd());
    m_rename->setEnabled(canRename());
    m_setUrl->setEnabled(canSetUrl());
    m_remove->setEnabled(canRemove());
    m_pushUrl->setEnabled(selectedRemote() != nullptr);
    m_addPush->setEnabled(canAddPushUrl());
    m_changePush->setEnabled(canChangePushUrl());
    m_removePush->setEnabled(canRemovePushUrl());
}

// ---- TagsDialog ----

namespace {
constexpr int kTagRole = Qt::UserRole;
}

TagsDialog::TagsDialog(const QList<GitTag> &tags, const QList<GitRemote> &remotes, QWidget *parent)
    : QDialog(parent), m_tags(tags)
{
    setWindowTitle(QStringLiteral("Tags"));
    resize(560, 560);
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(QStringLiteral("Filter tags"));
    m_filter->setClearButtonEnabled(true);
    m_list = new QListWidget(this);
    m_delete = new QPushButton(QStringLiteral("Delete\u2026"), this);

    m_name = new QLineEdit(this);
    m_name->setPlaceholderText(QStringLiteral("New tag name, such as v1.0"));
    m_message = new QPlainTextEdit(this);
    m_message->setPlaceholderText(QStringLiteral("Message (optional). With a message the tag is annotated: "
                                                 "it records who made it and when. It needs your name and email."));
    m_message->setFixedHeight(64);
    m_problem = new QLabel(this);
    m_problem->setWordWrap(true);
    m_create = new QPushButton(QStringLiteral("Create at current commit"), this);

    m_remote = new QComboBox(this);
    for (const GitRemote &r : remotes)
        m_remote->addItem(r.name, r.name);
    m_push = new QPushButton(QStringLiteral("Push selected"), this);
    m_pushAll = new QPushButton(QStringLiteral("Push all"), this);
    m_fetch = new QPushButton(QStringLiteral("Fetch tags"), this);
    for (QPushButton *b : {m_delete, m_create, m_push, m_pushAll, m_fetch})
        b->setAutoDefault(false);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_filter);
    layout->addWidget(m_list, 1);
    auto *listRow = new QHBoxLayout;
    listRow->addStretch(1);
    listRow->addWidget(m_delete);
    layout->addLayout(listRow);

    layout->addWidget(new QLabel(QStringLiteral("<b>New tag</b>"), this));
    layout->addWidget(m_name);
    layout->addWidget(m_message);
    layout->addWidget(m_problem);
    auto *createRow = new QHBoxLayout;
    createRow->addStretch(1);
    createRow->addWidget(m_create);
    layout->addLayout(createRow);

    layout->addWidget(new QLabel(QStringLiteral("<b>Remote</b>"), this));
    auto *remoteRow = new QHBoxLayout;
    remoteRow->addWidget(m_remote, 1);
    remoteRow->addWidget(m_push);
    remoteRow->addWidget(m_pushAll);
    remoteRow->addWidget(m_fetch);
    layout->addLayout(remoteRow);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    connect(m_filter, &QLineEdit::textChanged, this, [this] { populate(); });
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) { update(); });
    connect(m_name, &QLineEdit::textChanged, this, [this] { update(); });
    connect(m_create, &QPushButton::clicked, this, [this] { clickCreate(); });
    connect(m_delete, &QPushButton::clicked, this, [this] { clickDelete(); });
    connect(m_push, &QPushButton::clicked, this, [this] { clickPush(); });
    connect(m_pushAll, &QPushButton::clicked, this, [this] { clickPushAll(); });
    connect(m_fetch, &QPushButton::clicked, this, [this] { clickFetch(); });
    populate();
}

void TagsDialog::setTags(const QList<GitTag> &tags)
{
    m_tags = tags;
    populate();
}

void TagsDialog::populate()
{
    const QString needle = m_filter->text().trimmed();
    const QString before = selectedName();
    m_list->blockSignals(true);
    m_list->clear();
    for (const GitTag &t : m_tags) {
        if (!needle.isEmpty() && !t.name.contains(needle, Qt::CaseInsensitive))
            continue;
        QString text = t.name;
        if (t.annotated)
            text += QStringLiteral("  (annotated)");
        text += QStringLiteral("   \u00B7 %1").arg(t.oid);
        if (!t.subject.isEmpty())
            text += QStringLiteral("  %1").arg(t.subject);
        auto *item = new QListWidgetItem(text, m_list);
        item->setData(kTagRole, t.name);
    }
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(kTagRole).toString() == before) {
            m_list->setCurrentRow(i);
            break;
        }
    }
    m_list->blockSignals(false);
    update();
}

QString TagsDialog::selectedName() const
{
    const QListWidgetItem *item = m_list->currentItem();
    return item ? item->data(kTagRole).toString() : QString();
}

QString TagsDialog::remote() const
{
    return m_remote->currentData().toString();
}

QString TagsDialog::createProblem() const
{
    const QString name = m_name->text().trimmed();
    if (name.isEmpty())
        return {};
    if (name == QLatin1String("HEAD") || name == QLatin1String("@"))
        return QStringLiteral("'%1' cannot be used as a tag name").arg(name);
    if (const QString why = gitBranchNameProblem(name); !why.isEmpty())
        return why;
    for (const GitTag &t : m_tags) {
        if (t.name == name)
            return QStringLiteral("A tag named '%1' already exists").arg(name);
    }
    return {};
}

QString TagsDialog::problem() const
{
    return createProblem();
}

bool TagsDialog::canCreate() const
{
    return !m_name->text().trimmed().isEmpty() && createProblem().isEmpty();
}

bool TagsDialog::canDelete() const
{
    return !selectedName().isEmpty();
}

bool TagsDialog::canPush() const
{
    return !selectedName().isEmpty() && !remote().isEmpty();
}

bool TagsDialog::canPushAll() const
{
    return !m_tags.isEmpty() && !remote().isEmpty();
}

bool TagsDialog::canFetch() const
{
    return !remote().isEmpty();
}

void TagsDialog::clickCreate()
{
    if (canCreate())
        emit createRequested(m_name->text().trimmed(), m_message->toPlainText().trimmed());
}

void TagsDialog::clickDelete()
{
    if (canDelete())
        emit deleteRequested(selectedName());
}

void TagsDialog::clickPush()
{
    if (canPush())
        emit pushRequested(remote(), selectedName());
}

void TagsDialog::clickPushAll()
{
    if (canPushAll())
        emit pushRequested(remote(), QString());
}

void TagsDialog::clickFetch()
{
    if (canFetch())
        emit fetchRequested(remote());
}

void TagsDialog::select(const QString &tag)
{
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(kTagRole).toString() == tag)
            m_list->setCurrentRow(i);
    }
}

void TagsDialog::setNewTag(const QString &name, const QString &message)
{
    m_name->setText(name);
    m_message->setPlainText(message);
}

void TagsDialog::setRemote(const QString &remote)
{
    const int i = m_remote->findData(remote);
    if (i >= 0)
        m_remote->setCurrentIndex(i);
}

void TagsDialog::setFilter(const QString &text)
{
    m_filter->setText(text);
}

QStringList TagsDialog::shownTags() const
{
    QStringList names;
    for (int i = 0; i < m_list->count(); ++i)
        names << m_list->item(i)->data(kTagRole).toString();
    return names;
}

void TagsDialog::update()
{
    m_problem->setText(createProblem());
    m_create->setEnabled(canCreate());
    m_delete->setEnabled(canDelete());
    m_push->setEnabled(canPush());
    m_pushAll->setEnabled(canPushAll());
    m_fetch->setEnabled(canFetch());
}
