#pragma once

#include "git/GitTypes.h"

#include <QDialog>

class QComboBox;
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
