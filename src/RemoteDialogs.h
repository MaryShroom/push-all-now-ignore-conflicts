#pragma once

#include "git/GitTypes.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QListWidget;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

// Where to send a branch that has never been pushed: one of the remotes, or a
// new one given by name and address.
class PublishDialog : public QDialog
{
    Q_OBJECT

public:
    PublishDialog(const QString &branch, const QList<GitRemote> &remotes, QWidget *parent = nullptr);

    // The remote to push to.
    QString remote() const;
    // Set when the remote does not exist yet: its address.
    QString newRemoteUrl() const;

    // For tests.
    bool canPublish() const;
    QString problem() const;
    void chooseNewRemote(const QString &name, const QString &url);

private:
    bool creating() const;
    void update();

    QList<GitRemote> m_remotes;
    QComboBox *m_remoteBox = nullptr;
    QLineEdit *m_name = nullptr;
    QLineEdit *m_url = nullptr;
    QLabel *m_problem = nullptr;
    QPushButton *m_publish = nullptr;
};

// Which remotes to push the current branch to, for the case of several: a
// checkbox for each remote.
class PushToDialog : public QDialog
{
    Q_OBJECT

public:
    // `ticked`: the remotes to start with; none given means all of them.
    PushToDialog(const QString &branch, const QList<GitRemote> &remotes, const QStringList &ticked = {},
                 QWidget *parent = nullptr);

    QStringList selectedRemotes() const;
    bool forceWithLease() const;

    // For tests.
    void setChecked(const QString &remote, bool checked);
    bool canPush() const;

private:
    void update();

    QListWidget *m_list = nullptr;
    QCheckBox *m_force = nullptr;
    QPushButton *m_push = nullptr;
};

// The remotes of the repository: add one, rename one, change its address or
// remove it. The dialog stays open: it only asks, and the window answers by
// calling setRemotes() with the new list.
class RemotesDialog : public QDialog
{
    Q_OBJECT

public:
    explicit RemotesDialog(const QList<GitRemote> &remotes, QWidget *parent = nullptr);

    void setRemotes(const QList<GitRemote> &remotes);

    // For tests.
    void select(const QString &remote);
    void setFields(const QString &name, const QString &url);
    QString problem() const;
    bool canAdd() const;
    bool canRename() const;
    bool canSetUrl() const;
    bool canRemove() const;
    void clickAdd();
    void clickRename();
    void clickSetUrl();
    void clickRemove();
    int remoteCount() const;
    // The push addresses of the picked remote.
    QStringList pushAddresses() const;
    void selectPushAddress(const QString &url);
    void setPushField(const QString &url);
    bool canAddPushUrl() const;
    bool canChangePushUrl() const;
    bool canRemovePushUrl() const;
    void clickAddPushUrl();
    void clickChangePushUrl();
    void clickRemovePushUrl();

signals:
    void addRequested(const QString &name, const QString &url);
    void renameRequested(const QString &oldName, const QString &newName);
    void setUrlRequested(const QString &name, const QString &url);
    void removeRequested(const QString &name);
    void addPushUrlRequested(const QString &name, const QString &url);
    void setPushUrlRequested(const QString &name, const QString &oldUrl, const QString &newUrl);
    void removePushUrlRequested(const QString &name, const QString &url);

private:
    QString selectedName() const;
    const GitRemote *selectedRemote() const;
    QString selectedPushAddress() const;
    void showPushAddresses();
    void update();

    QList<GitRemote> m_remotes;
    QListWidget *m_list = nullptr;
    QLineEdit *m_name = nullptr;
    QLineEdit *m_url = nullptr;
    QLabel *m_problem = nullptr;
    QPushButton *m_add = nullptr;
    QPushButton *m_rename = nullptr;
    QPushButton *m_setUrl = nullptr;
    QPushButton *m_remove = nullptr;
    QListWidget *m_pushList = nullptr;
    QLineEdit *m_pushUrl = nullptr;
    QPushButton *m_addPush = nullptr;
    QPushButton *m_changePush = nullptr;
    QPushButton *m_removePush = nullptr;
};

// The tags of the repository: list, create at the current commit, delete,
// send to a remote, bring in from a remote. Like RemotesDialog it only asks;
// the window answers with setTags().
class TagsDialog : public QDialog
{
    Q_OBJECT

public:
    TagsDialog(const QList<GitTag> &tags, const QList<GitRemote> &remotes, QWidget *parent = nullptr);

    void setTags(const QList<GitTag> &tags);

    // For tests.
    void select(const QString &tag);
    void setNewTag(const QString &name, const QString &message);
    void setRemote(const QString &remote);
    void setFilter(const QString &text);
    QStringList shownTags() const;
    QString problem() const;
    bool canCreate() const;
    bool canDelete() const;
    bool canPush() const;
    bool canPushAll() const;
    bool canFetch() const;
    void clickCreate();
    void clickDelete();
    void clickPush();
    void clickPushAll();
    void clickFetch();

signals:
    // An empty message makes a plain tag, else an annotated one.
    void createRequested(const QString &name, const QString &message);
    void deleteRequested(const QString &name);
    // An empty tag means every tag.
    void pushRequested(const QString &remote, const QString &tag);
    void fetchRequested(const QString &remote);

private:
    QString selectedName() const;
    QString remote() const;
    QString createProblem() const;
    void populate();
    void update();

    QList<GitTag> m_tags;
    QListWidget *m_list = nullptr;
    QLineEdit *m_filter = nullptr;
    QLineEdit *m_name = nullptr;
    QPlainTextEdit *m_message = nullptr;
    QLabel *m_problem = nullptr;
    QComboBox *m_remote = nullptr;
    QPushButton *m_create = nullptr;
    QPushButton *m_delete = nullptr;
    QPushButton *m_push = nullptr;
    QPushButton *m_pushAll = nullptr;
    QPushButton *m_fetch = nullptr;
};
