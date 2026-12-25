#include "RemoteDialogs.h"

#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>

class tst_RemoteDialogs : public QObject
{
    Q_OBJECT

    static QList<GitRemote> remotes()
    {
        return {{"backup", "git@a:x.git", {"git@a:x.git"}}, {"origin", "https://b/x.git", {"https://b/x.git"}}};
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
    void remotesDialogListsAndOffersOnlyWhatMakesSense()
    {
        RemotesDialog dialog(remotes());
        dialog.show();
        QCOMPARE(dialog.remoteCount(), 2);
        QVERIFY(!dialog.canRemove()); // nothing picked
        QVERIFY(!dialog.canRename());
        QVERIFY(!dialog.canSetUrl());
        QVERIFY(!dialog.canAdd());

        dialog.select("origin");
        QVERIFY(dialog.canRemove());
        QVERIFY(!dialog.canRename()); // the fields still hold the picked remote
        QVERIFY(!dialog.canSetUrl());
        QVERIFY(!dialog.canAdd()); // the name is taken by the one picked

        dialog.setFields("origin", "https://elsewhere/x.git");
        QVERIFY(dialog.canSetUrl());
        QVERIFY(!dialog.canRename());
        dialog.setFields("origin", "-oProxyCommand=x");
        QVERIFY(!dialog.canSetUrl());
        dialog.setFields("origin", "   ");
        QVERIFY(!dialog.canSetUrl());

        dialog.setFields("upstream", "https://b/x.git");
        QVERIFY(dialog.canRename());
        QVERIFY(dialog.canAdd());
        dialog.setFields("backup", "https://b/x.git"); // taken by another remote
        QVERIFY(!dialog.canRename());
        QVERIFY(!dialog.canAdd());
        QVERIFY(dialog.problem().contains("already exists"));
        for (const char *bad : {"-x", ".x", "a b", "a..b", "x.lock", "a;b"}) {
            dialog.setFields(bad, "https://b/x.git");
            QVERIFY2(!dialog.canRename(), bad);
            QVERIFY2(!dialog.canAdd(), bad);
        }
    }

    void remotesDialogAsksAndWaitsForTheAnswer()
    {
        RemotesDialog dialog(remotes());
        dialog.show();
        QSignalSpy add(&dialog, &RemotesDialog::addRequested);
        QSignalSpy rename(&dialog, &RemotesDialog::renameRequested);
        QSignalSpy setUrl(&dialog, &RemotesDialog::setUrlRequested);
        QSignalSpy remove(&dialog, &RemotesDialog::removeRequested);

        dialog.setFields("fork", " https://c/x.git ");
        dialog.clickAdd();
        QCOMPARE(add.count(), 1);
        QCOMPARE(add.at(0).at(0).toString(), QString("fork"));
        QCOMPARE(add.at(0).at(1).toString(), QString("https://c/x.git"));
        QCOMPARE(dialog.remoteCount(), 2); // the list changes only when the window says so

        dialog.select("backup");
        dialog.setFields("spare", "git@a:x.git");
        dialog.clickRename();
        QCOMPARE(rename.count(), 1);
        QCOMPARE(rename.at(0).at(0).toString(), QString("backup"));
        QCOMPARE(rename.at(0).at(1).toString(), QString("spare"));

        dialog.select("origin");
        dialog.setFields("origin", "https://new/x.git");
        dialog.clickSetUrl();
        QCOMPARE(setUrl.count(), 1);
        QCOMPARE(setUrl.at(0).at(0).toString(), QString("origin"));
        QCOMPARE(setUrl.at(0).at(1).toString(), QString("https://new/x.git"));

        dialog.select("origin");
        dialog.clickRemove();
        QCOMPARE(remove.count(), 1);
        QCOMPARE(remove.at(0).at(0).toString(), QString("origin"));

        // Buttons that are not allowed do nothing.
        dialog.setFields("", "");
        dialog.clickAdd();
        dialog.clickRename();
        QCOMPARE(add.count(), 1);
        QCOMPARE(rename.count(), 1);
    }

    void remotesDialogFollowsTheNewList()
    {
        RemotesDialog dialog(remotes());
        dialog.show();
        dialog.select("backup");
        // A rename: the same remote under another name stays picked.
        dialog.setFields("spare", "git@a:x.git");
        dialog.setRemotes({{"origin", "https://b/x.git", {}}, {"spare", "git@a:x.git", {}}});
        QVERIFY(dialog.canRemove());
        QVERIFY(!dialog.canRename()); // fields were reset to the picked remote
        dialog.setFields("spare", "https://new/y.git");
        QVERIFY(dialog.canSetUrl());
        // The picked remote is gone: nothing is picked, the fields are empty.
        dialog.setRemotes({{"origin", "https://b/x.git", {}}});
        QCOMPARE(dialog.remoteCount(), 1);
        QVERIFY(!dialog.canRemove());
        QVERIFY(!dialog.canSetUrl());
    }

    void remotesDialogListsPushAddresses()
    {
        RemotesDialog dialog({{"origin", "https://a/x.git", {"https://a/x.git"}},
                              {"mirror", "https://a/x.git", {"https://a/x.git", "git@b:x.git"}}});
        dialog.show();
        QVERIFY(dialog.pushAddresses().isEmpty());
        QVERIFY(!dialog.canAddPushUrl());
        dialog.select("origin");
        QCOMPARE(dialog.pushAddresses(), QStringList({"https://a/x.git"}));
        dialog.selectPushAddress("https://a/x.git");
        QVERIFY(!dialog.canRemovePushUrl()); // the default: nothing to remove
        dialog.select("mirror");
        QCOMPARE(dialog.pushAddresses(), QStringList({"https://a/x.git", "git@b:x.git"}));
        QVERIFY(!dialog.canRemovePushUrl()); // none picked yet
        dialog.selectPushAddress("git@b:x.git");
        QVERIFY(dialog.canRemovePushUrl());
        QVERIFY(!dialog.canChangePushUrl()); // the field holds the picked address
        QVERIFY(!dialog.canAddPushUrl());    // and it is already listed
    }

    void remotesDialogAsksAboutPushAddresses()
    {
        RemotesDialog dialog({{"origin", "https://a/x.git", {"https://a/x.git"}}});
        dialog.show();
        QSignalSpy add(&dialog, &RemotesDialog::addPushUrlRequested);
        QSignalSpy change(&dialog, &RemotesDialog::setPushUrlRequested);
        QSignalSpy remove(&dialog, &RemotesDialog::removePushUrlRequested);
        dialog.select("origin");

        dialog.setPushField(" git@gitlab.com:me/x.git ");
        QVERIFY(dialog.canAddPushUrl());
        dialog.clickAddPushUrl();
        QCOMPARE(add.count(), 1);
        QCOMPARE(add.at(0).at(0).toString(), QString("origin"));
        QCOMPARE(add.at(0).at(1).toString(), QString("git@gitlab.com:me/x.git"));
        QCOMPARE(dialog.pushAddresses().size(), 1); // only the window changes the list

        dialog.setPushField("-oProxyCommand=x");
        QVERIFY(!dialog.canAddPushUrl());
        dialog.setPushField("https://a/x.git"); // already listed
        QVERIFY(!dialog.canAddPushUrl());
        dialog.setPushField("   ");
        QVERIFY(!dialog.canAddPushUrl());

        // The window answers: the remote now has two. Pick one, change it, remove it.
        dialog.setRemotes({{"origin", "https://a/x.git", {"https://a/x.git", "git@gitlab.com:me/x.git"}}});
        dialog.selectPushAddress("git@gitlab.com:me/x.git");
        dialog.setPushField("git@gitlab.com:me/y.git");
        QVERIFY(dialog.canChangePushUrl());
        dialog.clickChangePushUrl();
        QCOMPARE(change.count(), 1);
        QCOMPARE(change.at(0).at(1).toString(), QString("git@gitlab.com:me/x.git"));
        QCOMPARE(change.at(0).at(2).toString(), QString("git@gitlab.com:me/y.git"));
        dialog.setPushField("https://a/x.git"); // would duplicate the other one
        QVERIFY(!dialog.canChangePushUrl());

        dialog.selectPushAddress("git@gitlab.com:me/x.git");
        QVERIFY(dialog.canRemovePushUrl());
        dialog.clickRemovePushUrl();
        QCOMPARE(remove.count(), 1);
        QCOMPARE(remove.at(0).at(0).toString(), QString("origin"));
        QCOMPARE(remove.at(0).at(1).toString(), QString("git@gitlab.com:me/x.git"));
    }

    void remotesDialogChangesTheDefaultPushAddress()
    {
        RemotesDialog dialog({{"origin", "https://a/x.git", {"https://a/x.git"}}});
        dialog.show();
        QSignalSpy change(&dialog, &RemotesDialog::setPushUrlRequested);
        dialog.select("origin");
        dialog.selectPushAddress("https://a/x.git");
        dialog.setPushField("git@gitlab.com:me/x.git");
        QVERIFY(dialog.canChangePushUrl());
        dialog.clickChangePushUrl();
        QCOMPARE(change.count(), 1);
    }

    static QList<GitTag> tagList()
    {
        return {{"v2", true, "bbb2222", "Release two"}, {"v1", false, "aaa1111", "first"}, {"beta", false, "ccc3333", "x"}};
    }

    void tagsDialogListsAndFilters()
    {
        TagsDialog dialog(tagList(), remotes());
        dialog.show();
        QCOMPARE(dialog.shownTags(), QStringList({"v2", "v1", "beta"}));
        dialog.setFilter("V");
        QCOMPARE(dialog.shownTags(), QStringList({"v2", "v1"}));
        dialog.setFilter("zzz");
        QVERIFY(dialog.shownTags().isEmpty());
        dialog.setFilter("");
        QCOMPARE(dialog.shownTags().size(), 3);
        dialog.setTags({{"v3", false, "ddd", "s"}});
        QCOMPARE(dialog.shownTags(), QStringList({"v3"}));
    }

    void tagsDialogChecksNewNames()
    {
        TagsDialog dialog(tagList(), remotes());
        dialog.show();
        QVERIFY(!dialog.canCreate()); // no name
        dialog.setNewTag("v3", "");
        QVERIFY(dialog.canCreate());
        QVERIFY(dialog.problem().isEmpty());
        dialog.setNewTag("v1", "");
        QVERIFY(!dialog.canCreate());
        QVERIFY(dialog.problem().contains("already exists"));
        for (const char *bad : {"-x", "a b", "a..b", "HEAD", "@", "x.lock", "a~1", ".x"}) {
            dialog.setNewTag(bad, "");
            QVERIFY2(!dialog.canCreate(), bad);
            QVERIFY2(!dialog.problem().isEmpty(), bad);
        }
    }

    void tagsDialogAsksAndWaitsForTheAnswer()
    {
        TagsDialog dialog(tagList(), remotes());
        dialog.show();
        QSignalSpy create(&dialog, &TagsDialog::createRequested);
        QSignalSpy del(&dialog, &TagsDialog::deleteRequested);
        QSignalSpy push(&dialog, &TagsDialog::pushRequested);
        QSignalSpy fetch(&dialog, &TagsDialog::fetchRequested);

        dialog.setNewTag(" v3 ", "  Third release \n");
        dialog.clickCreate();
        QCOMPARE(create.count(), 1);
        QCOMPARE(create.at(0).at(0).toString(), QString("v3"));
        QCOMPARE(create.at(0).at(1).toString(), QString("Third release"));
        dialog.setNewTag("v4", "");
        dialog.clickCreate();
        QCOMPARE(create.at(1).at(1).toString(), QString()); // plain tag

        QVERIFY(!dialog.canDelete());
        QVERIFY(!dialog.canPush()); // nothing picked
        dialog.clickDelete();
        dialog.clickPush();
        QCOMPARE(del.count(), 0);
        QCOMPARE(push.count(), 0);

        dialog.select("v1");
        dialog.setRemote("origin");
        QVERIFY(dialog.canDelete());
        QVERIFY(dialog.canPush());
        dialog.clickDelete();
        QCOMPARE(del.at(0).at(0).toString(), QString("v1"));
        dialog.clickPush();
        QCOMPARE(push.at(0).at(0).toString(), QString("origin"));
        QCOMPARE(push.at(0).at(1).toString(), QString("v1"));
        dialog.setRemote("backup");
        dialog.clickPushAll();
        QCOMPARE(push.at(1).at(0).toString(), QString("backup"));
        QCOMPARE(push.at(1).at(1).toString(), QString()); // every tag
        dialog.clickFetch();
        QCOMPARE(fetch.at(0).at(0).toString(), QString("backup"));
    }

    void tagsDialogWithoutRemotesCannotTalkToOne()
    {
        TagsDialog dialog(tagList(), {});
        dialog.show();
        dialog.select("v1");
        QVERIFY(dialog.canDelete());
        QVERIFY(!dialog.canPush());
        QVERIFY(!dialog.canPushAll());
        QVERIFY(!dialog.canFetch());
        TagsDialog empty({}, remotes());
        QVERIFY(!empty.canPushAll()); // no tags to send
        QVERIFY(empty.canFetch());
    }
};

QTEST_MAIN(tst_RemoteDialogs)
#include "tst_RemoteDialogs.moc"
