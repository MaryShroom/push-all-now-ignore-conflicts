#include "FindInFilesPanel.h"

#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

namespace {
void write(const QString &dir, const QString &rel, const QByteArray &bytes)
{
    const QString path = QDir(dir).filePath(rel);
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(bytes);
}
QByteArray read(const QString &dir, const QString &rel)
{
    QFile f(QDir(dir).filePath(rel));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}
} // namespace

class tst_FindInFiles : public QObject
{
    Q_OBJECT

    QTemporaryDir m_config;

    struct Fixture {
        QTemporaryDir dir;
        FindInFilesPanel panel;
        QTreeWidget *tree = nullptr;
        QLineEdit *pattern = nullptr;
        QLabel *status = nullptr;
        QString confirmText;
        bool confirmAnswer = true;
        int confirmCount = 0;

        Fixture()
        {
            write(dir.path(), "a.txt", "cat dog cat\nbird\n");
            write(dir.path(), "src/b.cpp", "int cat = 1;\n");
            write(dir.path(), "src/c.md", "Cat\n");
            panel.resize(600, 400);
            panel.show();
            panel.setRoot(dir.path());
            tree = panel.findChild<QTreeWidget *>("ffResults");
            pattern = panel.findChild<QLineEdit *>("ffPattern");
            status = panel.findChild<QLabel *>("ffStatus");
            button("ffCase")->setChecked(true); // the tests count exact words
            panel.setConfirm([this](const QString &text) {
                confirmText = text;
                ++confirmCount;
                return confirmAnswer;
            });
        }
        void search(const QString &text)
        {
            pattern->setText(text);
            panel.searchNow();
            QTRY_VERIFY_WITH_TIMEOUT(!panel.isBusy(), 10000);
        }
        QToolButton *button(const char *name) { return panel.findChild<QToolButton *>(name); }
        QStringList files()
        {
            QStringList out;
            for (int i = 0; i < tree->topLevelItemCount(); ++i)
                out << tree->topLevelItem(i)->text(0).section("  (", 0, 0);
            return out;
        }
    };

private slots:
    void initTestCase()
    {
        QVERIFY(m_config.isValid());
        qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
    }
    void init() { QSettings("PANIC", "panic").remove("findInFiles"); }

    void findsAcrossFiles()
    {
        Fixture f;
        f.search("cat");
        QCOMPARE(f.panel.matchCount(), 3);
        QCOMPARE(f.panel.fileCount(), 2);
        QCOMPARE(f.files(), QStringList({"a.txt", "src/b.cpp"}));
    }
    void matchCaseOption()
    {
        Fixture f;
        f.search("cat");
        const int sensitive = f.panel.matchCount();
        f.button("ffCase")->setChecked(false);
        QTRY_VERIFY_WITH_TIMEOUT(!f.panel.isBusy(), 10000);
        QVERIFY(f.panel.matchCount() >= 3);
        f.button("ffCase")->setChecked(true);
        QTRY_VERIFY_WITH_TIMEOUT(!f.panel.isBusy(), 10000);
        QCOMPARE(f.panel.matchCount(), sensitive);
    }
    void caseInsensitiveFindsAll()
    {
        Fixture f;
        f.button("ffCase")->setChecked(false);
        f.search("CAT");
        QCOMPARE(f.panel.matchCount(), 4);
        QCOMPARE(f.panel.fileCount(), 3);
        f.button("ffCase")->setChecked(true);
        QTRY_VERIFY_WITH_TIMEOUT(!f.panel.isBusy(), 10000);
        QCOMPARE(f.panel.matchCount(), 0);
        QCOMPARE(f.status->text(), QString("No results"));
    }
    void wholeWordAndRegex()
    {
        Fixture f;
        write(f.dir.path(), "w.txt", "category cat\n");
        f.search("cat");
        const int all = f.panel.matchCount();
        f.button("ffWord")->setChecked(true);
        QTRY_VERIFY_WITH_TIMEOUT(!f.panel.isBusy(), 10000);
        QCOMPARE(f.panel.matchCount(), all - 1);
        f.button("ffWord")->setChecked(false);
        f.button("ffRegex")->setChecked(true);
        f.search("c.t\\b");
        QCOMPARE(f.panel.matchCount(), 4);
    }
    void invalidRegexShowsAnError()
    {
        Fixture f;
        f.button("ffRegex")->setChecked(true);
        f.search("(");
        QVERIFY(f.status->text().startsWith("Invalid pattern"));
        QCOMPARE(f.panel.matchCount(), 0);
        QVERIFY(!f.panel.findChild<QPushButton *>("ffReplaceAll")->isEnabled());
    }
    void includeAndExcludeFields()
    {
        Fixture f;
        f.panel.findChild<QLineEdit *>("ffInclude")->setText("*.cpp");
        f.search("cat");
        QCOMPARE(f.files(), QStringList({"src/b.cpp"}));
        f.panel.findChild<QLineEdit *>("ffInclude")->clear();
        f.panel.findChild<QLineEdit *>("ffExclude")->setText("src/");
        f.search("cat");
        QCOMPARE(f.files(), QStringList({"a.txt"}));
    }
    void optionsAreRemembered()
    {
        {
            Fixture f;
            f.button("ffRegex")->setChecked(true);
            f.panel.findChild<QLineEdit *>("ffExclude")->setText("build/");
            f.search("x");
        }
        Fixture g;
        QVERIFY(g.button("ffRegex")->isChecked());
        QCOMPARE(g.panel.findChild<QLineEdit *>("ffExclude")->text(), QString("build/"));
    }
    void activatingAMatchAsksToOpenIt()
    {
        Fixture f;
        f.search("dog");
        QSignalSpy spy(&f.panel, &FindInFilesPanel::openRequested);
        QTreeWidgetItem *file = f.tree->topLevelItem(0);
        QCOMPARE(file->childCount(), 1);
        emit f.tree->itemActivated(file->child(0), 0);
        QCOMPARE(spy.count(), 1);
        const auto args = spy.first();
        QVERIFY(args.at(0).toString().endsWith("a.txt"));
        QCOMPARE(args.at(1).toInt(), 0); // line
        QCOMPARE(args.at(2).toInt(), 4); // column
        QCOMPARE(args.at(3).toString(), QString("dog"));
        emit f.tree->itemActivated(file, 0); // a file opens its first match
        QCOMPARE(spy.count(), 2);
    }
    void replaceAllWritesCheckedMatches()
    {
        Fixture f;
        f.search("cat");
        QTreeWidgetItem *a = f.tree->topLevelItem(0);
        QCOMPARE(a->childCount(), 2);
        a->child(1)->setCheckState(0, Qt::Unchecked); // keep the second "cat" of a.txt
        f.panel.findChild<QLineEdit *>("ffReplacement")->setText("fox");
        QSignalSpy replaced(&f.panel, &FindInFilesPanel::filesReplaced);
        auto *button = f.panel.findChild<QPushButton *>("ffReplaceAll");
        QVERIFY(button->isEnabled());
        button->click();
        QTRY_COMPARE_WITH_TIMEOUT(replaced.count(), 1, 10000);
        QCOMPARE(read(f.dir.path(), "a.txt"), QByteArray("fox dog cat\nbird\n"));
        QCOMPARE(read(f.dir.path(), "src/b.cpp"), QByteArray("int fox = 1;\n"));
        QCOMPARE(read(f.dir.path(), "src/c.md"), QByteArray("Cat\n"));
        QCOMPARE(replaced.first().first().toStringList().size(), 2);
        QCOMPARE(f.confirmCount, 1);
        QVERIFY(f.confirmText.contains("2 matches in 2 files"));
        QTRY_VERIFY_WITH_TIMEOUT(!f.panel.isBusy(), 10000);
        QCOMPARE(f.panel.matchCount(), 1); // the one left alone
        QVERIFY(f.status->text().contains("Replaced 2 matches in 2 files"));
    }
    void declinedReplaceWritesNothing()
    {
        Fixture f;
        f.search("cat");
        f.confirmAnswer = false;
        f.panel.findChild<QLineEdit *>("ffReplacement")->setText("fox");
        f.panel.findChild<QPushButton *>("ffReplaceAll")->click();
        QCOMPARE(f.confirmCount, 1);
        QCOMPARE(read(f.dir.path(), "a.txt"), QByteArray("cat dog cat\nbird\n"));
        QVERIFY(!f.panel.isBusy());
    }
    void replaceButtonNeedsCheckedMatches()
    {
        Fixture f;
        auto *button = f.panel.findChild<QPushButton *>("ffReplaceAll");
        QVERIFY(!button->isEnabled());
        f.search("cat");
        QVERIFY(button->isEnabled());
        for (int i = 0; i < f.tree->topLevelItemCount(); ++i)
            f.tree->topLevelItem(i)->setCheckState(0, Qt::Unchecked);
        QVERIFY(!button->isEnabled());
        f.tree->topLevelItem(0)->child(0)->setCheckState(0, Qt::Checked);
        QVERIFY(button->isEnabled());
    }
    void filesWithUnsavedChangesAreSearchedButNotWritten()
    {
        Fixture f;
        const QString path = QFileInfo(f.dir.path() + "/a.txt").absoluteFilePath();
        f.panel.setUnsavedProvider([path] { return QHash<QString, QString>{{path, "an unsaved cat\n"}}; });
        f.search("cat");
        QCOMPARE(f.panel.matchCount(), 2); // a.txt as in the editor (1) and src/b.cpp (1)
        QTreeWidgetItem *a = f.tree->topLevelItem(0);
        QVERIFY(a->text(0).contains("unsaved"));
        QCOMPARE(int(a->checkState(0)), int(Qt::Unchecked));
        f.panel.findChild<QLineEdit *>("ffReplacement")->setText("fox");
        a->child(0)->setCheckState(0, Qt::Checked); // even when the user insists
        QSignalSpy replaced(&f.panel, &FindInFilesPanel::filesReplaced);
        f.panel.findChild<QPushButton *>("ffReplaceAll")->click();
        QTRY_COMPARE_WITH_TIMEOUT(replaced.count(), 1, 10000);
        QCOMPARE(read(f.dir.path(), "a.txt"), QByteArray("cat dog cat\nbird\n"));
        QCOMPARE(read(f.dir.path(), "src/b.cpp"), QByteArray("int fox = 1;\n"));
        QVERIFY(f.confirmText.contains("unsaved changes"));
    }
    void aFileChangedAfterTheSearchIsLeftAlone()
    {
        Fixture f;
        f.search("cat");
        QTest::qWait(20);
        write(f.dir.path(), "a.txt", "cat cat cat cat\n");
        f.panel.findChild<QLineEdit *>("ffReplacement")->setText("fox");
        QSignalSpy replaced(&f.panel, &FindInFilesPanel::filesReplaced);
        f.panel.findChild<QPushButton *>("ffReplaceAll")->click();
        QTRY_COMPARE_WITH_TIMEOUT(replaced.count(), 1, 10000);
        QCOMPARE(read(f.dir.path(), "a.txt"), QByteArray("cat cat cat cat\n"));
        QCOMPARE(read(f.dir.path(), "src/b.cpp"), QByteArray("int fox = 1;\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!f.panel.isBusy(), 10000);
        QVERIFY2(f.status->text().contains("a.txt"), qPrintable(f.status->text()));
    }
    void newRootClearsResults()
    {
        Fixture f;
        f.search("cat");
        QVERIFY(f.panel.matchCount() > 0);
        QTemporaryDir other;
        write(other.path(), "x.txt", "cat\n");
        f.panel.setRoot(other.path());
        QCOMPARE(f.tree->topLevelItemCount(), 0);
        QCOMPARE(f.panel.matchCount(), 0);
        f.search("cat");
        QCOMPARE(f.panel.fileCount(), 1);
    }
    void aNewSearchReplacesARunningOne()
    {
        Fixture f;
        for (int i = 0; i < 300; ++i)
            write(f.dir.path(), QString("many/f%1.txt").arg(i), "needle one\nneedle two\n");
        f.pattern->setText("needle");
        f.panel.searchNow();
        f.pattern->setText("two");
        f.panel.searchNow();
        QTRY_VERIFY_WITH_TIMEOUT(!f.panel.isBusy(), 10000);
        QCOMPARE(f.panel.matchCount(), 300);
        QCOMPARE(f.panel.fileCount(), 300);
    }
    void destroyingWhileSearchingIsSafe()
    {
        QTemporaryDir dir;
        for (int i = 0; i < 500; ++i)
            write(dir.path(), QString("f%1.txt").arg(i), QByteArray(20000, 'x') + "needle\n");
        for (int round = 0; round < 5; ++round) {
            auto *panel = new FindInFilesPanel;
            panel->setRoot(dir.path());
            panel->findChild<QLineEdit *>("ffPattern")->setText("needle");
            panel->searchNow();
            QTest::qWait(5);
            delete panel;
        }
        QTest::qWait(50); // queued calls to a deleted panel must not run
    }
    void emptyPatternAndNoRoot()
    {
        FindInFilesPanel panel;
        panel.findChild<QLineEdit *>("ffPattern")->setText("x");
        panel.searchNow();
        QVERIFY(!panel.isBusy());
        QCOMPARE(panel.findChild<QLabel *>("ffStatus")->text(), QString("Open a folder to search in it"));
    }
    void manyMatchesStayCollapsedAndCapped()
    {
        Fixture f;
        QByteArray big;
        for (int i = 0; i < 600; ++i)
            big += "needle\n";
        write(f.dir.path(), "big.txt", big);
        write(f.dir.path(), "big2.txt", big);
        f.search("needle");
        QCOMPARE(f.panel.matchCount(), 1200);
        QVERIFY(!f.tree->topLevelItem(1)->isExpanded());
    }
};

QTEST_MAIN(tst_FindInFiles)
#include "tst_FindInFiles.moc"
