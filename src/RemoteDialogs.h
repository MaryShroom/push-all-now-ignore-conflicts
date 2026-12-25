#pragma once

#include "git/GitTypes.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QListWidget;
class QLabel;
class QLineEdit;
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
