#include "RemoteDialogs.h"

#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QtTest>

class tst_RemoteDialogs : public QObject
{
    Q_OBJECT

    static QList<GitRemote> remotes()
    {
        return {{"backup", "git@a:x.git", "git@a:x.git"}, {"origin", "https://b/x.git", "https://b/x.git"}};
    }
    static QPushButton *publish(QWidget &w)
    {
        for (auto *b : w.findChildren<QPushButton *>()) {
            if (b->text() == "Publish")
                return b;
        }
        return nullptr;
    }

private slots:
    void pushToDialogStartsWithEveryRemoteTicked()
    {
        PushToDialog dialog("main", remotes());
        QCOMPARE(dialog.selectedRemotes(), QStringList({"backup", "origin"}));
        QVERIFY(!dialog.forceWithLease());
        QVERIFY(dialog.canPush());
    }

    void pushToDialogStartsWithWhatWasChosenBefore()
    {
        PushToDialog dialog("main", remotes(), {"backup"});
        QCOMPARE(dialog.selectedRemotes(), QStringList({"backup"}));
        dialog.setChecked("origin", true);
        QCOMPARE(dialog.selectedRemotes(), QStringList({"backup", "origin"}));
    }

    void pushToDialogFollowsTheTicks()
    {
        PushToDialog dialog("main", remotes());
        dialog.setChecked("backup", false);
        QCOMPARE(dialog.selectedRemotes(), QStringList({"origin"}));
        dialog.setChecked("origin", false);
        QVERIFY(dialog.selectedRemotes().isEmpty());
        QVERIFY(!dialog.canPush());
        QPushButton *push = nullptr;
        for (auto *b : dialog.findChildren<QPushButton *>()) {
            if (b->text() == "Push")
                push = b;
        }
        QVERIFY(push);
        QVERIFY(!push->isEnabled());
        dialog.setChecked("backup", true);
        QVERIFY(push->isEnabled());
        QCOMPARE(dialog.selectedRemotes(), QStringList({"backup"}));
    }

    void originIsPickedFirst()
    {
        PublishDialog dialog("topic", remotes());
        QCOMPARE(dialog.remote(), QString("origin"));
        QVERIFY(dialog.newRemoteUrl().isEmpty());
        QVERIFY(dialog.canPublish());
        QVERIFY(publish(dialog)->isEnabled());
    }

    void anotherRemoteCanBePicked()
    {
        PublishDialog dialog("topic", remotes());
        dialog.findChild<QComboBox *>()->setCurrentIndex(0);
        QCOMPARE(dialog.remote(), QString("backup"));
    }

    void withoutRemotesItAsksForOne()
    {
        PublishDialog dialog("topic", {});
        dialog.show();
        QCOMPARE(dialog.remote(), QString("origin")); // suggested
        QVERIFY(!dialog.canPublish()); // no address yet
        QVERIFY(!publish(dialog)->isEnabled());
        dialog.chooseNewRemote("origin", "git@example.com:me/x.git");
        QVERIFY(dialog.canPublish());
        QCOMPARE(dialog.newRemoteUrl(), QString("git@example.com:me/x.git"));
    }

    void newRemoteIsChecked()
    {
        PublishDialog dialog("topic", remotes());
        dialog.show();
        dialog.chooseNewRemote("origin", "https://c/x.git");
        QVERIFY(!dialog.canPublish()); // already exists
        QVERIFY(dialog.problem().contains("already exists"));
        for (const char *bad : {"-x", ".x", "a b", "a:b", "a..b", "x.lock", "a;b"}) {
            dialog.chooseNewRemote(bad, "https://c/x.git");
            QVERIFY2(!dialog.canPublish(), bad);
            QVERIFY2(!dialog.problem().isEmpty(), bad);
        }
        dialog.chooseNewRemote("fork", "-oProxyCommand=x");
        QVERIFY(!dialog.canPublish());
        dialog.chooseNewRemote("fork", "https://c/x.git");
        QVERIFY(dialog.canPublish());
        QCOMPARE(dialog.remote(), QString("fork"));
        QVERIFY(publish(dialog)->isEnabled());
    }
};

QTEST_MAIN(tst_RemoteDialogs)
#include "tst_RemoteDialogs.moc"
