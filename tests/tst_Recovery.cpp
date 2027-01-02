#include "Recovery.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace recovery;

class tst_Recovery : public QObject
{
    Q_OBJECT

    QTemporaryDir m_root;
    QString m_dir;

    static Entry entry(const QString &path, const QString &text)
    {
        Entry e;
        e.id = Store::newId();
        e.path = path;
        e.text = text;
        e.mtime = 1700000000123;
        e.size = 42;
        return e;
    }
    static bool put(const QString &path, const QByteArray &bytes)
    {
        QFile f(path);
        return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
    }

private slots:
    void initTestCase() { QVERIFY(m_root.isValid()); }
    void init()
    {
        m_dir = m_root.filePath("store");
        QDir(m_dir).removeRecursively();
    }

    void idsAreRandomAndValid()
    {
        const QString a = Store::newId();
        QVERIFY(Store::validId(a));
        QCOMPARE(a.size(), 32);
        QVERIFY(a != Store::newId());
        for (const QString &bad : {QString(), QString("../x"), QString("ABCDEF0123456789ABCDEF0123456789"), a + "0", a.left(31)})
            QVERIFY2(!Store::validId(bad), qPrintable(bad));
    }
    void anEntryComesBackAsItWas()
    {
        Store store(m_dir);
        QVERIFY(store.lock());
        Entry e = entry("/home/u/f.txt", QString::fromUtf8("line one\nzwei \xC3\xA4\xC3\xB6 \xF0\x9F\x98\x80\n\ttabbed \"quotes\" \\ back\n"));
        e.eol = "\r\n";
        e.bom = true;
        QVERIFY(store.write(e));
        const QList<Entry> all = store.readAll();
        QCOMPARE(all.size(), 1);
        QCOMPARE(all.first(), e);
    }
    void anUntitledEntryAndAnEmptyTextWork()
    {
        Store store(m_dir);
        QVERIFY(store.lock());
        Entry e;
        e.id = Store::newId();
        e.name = "Untitled-3";
        QVERIFY(store.write(e));
        const QList<Entry> all = store.readAll();
        QCOMPARE(all.size(), 1);
        QCOMPARE(all.first().name, QString("Untitled-3"));
        QVERIFY(all.first().path.isEmpty());
        QVERIFY(all.first().text.isEmpty());
    }
    void writingAgainReplacesAndRemoveForgets()
    {
        Store store(m_dir);
        QVERIFY(store.lock());
        Entry e = entry("/f", "first");
        QVERIFY(store.write(e));
        e.text = "second";
        QVERIFY(store.write(e));
        QCOMPARE(store.readAll().size(), 1);
        QCOMPARE(store.readAll().first().text, QString("second"));
        store.remove(e.id);
        QVERIFY(store.readAll().isEmpty());
        store.remove(e.id);       // twice is fine
        store.remove("../../etc"); // and so is nonsense
    }
    void onlyTheUserCanReadTheFolderAndTheFiles()
    {
        Store store(m_dir);
        QVERIFY(store.lock());
        const Entry e = entry("/f", "secret");
        QVERIFY(store.write(e));
        const QFileDevice::Permissions dir = QFileInfo(m_dir).permissions();
        QVERIFY(!(dir & (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                         QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther)));
        const QFileDevice::Permissions file = QFileInfo(m_dir + "/" + e.id + ".txt").permissions();
        QVERIFY(file & QFileDevice::ReadOwner);
        QVERIFY(!(file & (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ReadOther | QFileDevice::WriteOther)));
    }
    void aTextOverTheLimitIsNotKept()
    {
        Store store(m_dir);
        QVERIFY(store.lock());
        Entry e = entry("/f", QString(int(Store::kMaxBytes) + 1, QLatin1Char('x')));
        QVERIFY(!store.write(e));
        QVERIFY(store.readAll().isEmpty());
        e.text = QString(1000, QLatin1Char('x'));
        e.id = "not an id";
        QVERIFY(!store.write(e)); // a bad id never becomes a file name
    }
    void damagedFilesAreSkippedAndLeftAlone()
    {
        Store store(m_dir);
        QVERIFY(store.lock());
        const Entry good = entry("/good", "ok");
        QVERIFY(store.write(good));
        const QString head = R"({"v":1,"path":"/p","name":"","eol":"\n","bom":false,"mtime":1,"size":1})";
        QVERIFY(put(m_dir + "/" + Store::newId() + ".txt", "no header line at all"));
        QVERIFY(put(m_dir + "/" + Store::newId() + ".txt", "{broken json\ntext"));
        QVERIFY(put(m_dir + "/" + Store::newId() + ".txt", "{\"v\":7,\"path\":\"/p\"}\ntext"));
        QVERIFY(put(m_dir + "/" + Store::newId() + ".txt", "{\"v\":1}\ntext")); // belongs to nothing
        QVERIFY(put(m_dir + "/" + Store::newId() + ".txt", head.toUtf8() + "\n\xFF\xFE not utf8"));
        QVERIFY(put(m_dir + "/not-an-id.txt", head.toUtf8() + "\ntext"));
        QVERIFY(put(m_dir + "/notes.md", "unrelated"));
        const QList<Entry> all = store.readAll();
        QCOMPARE(all.size(), 1);
        QCOMPARE(all.first().id, good.id);
        QVERIFY(QFileInfo::exists(m_dir + "/notes.md"));
    }
    void anUnknownLineEndingBecomesLf()
    {
        Store store(m_dir);
        QVERIFY(store.lock());
        const Entry e = entry("/f", "x");
        QVERIFY(put(m_dir + "/" + e.id + ".txt",
                    R"({"v":1,"path":"/f","name":"","eol":"<script>","bom":false,"mtime":1,"size":1})" "\nx"));
        QCOMPARE(store.readAll().first().eol, QString("\n"));
    }
    void entriesAreListedOldestFirst()
    {
        Store store(m_dir);
        QVERIFY(store.lock());
        Entry a = entry("/a", "a"), b = entry("/b", "b"), c = entry("/c", "c");
        QVERIFY(store.write(a));
        QVERIFY(store.write(b));
        QVERIFY(store.write(c));
        const QDateTime now = QDateTime::currentDateTime();
        const struct { const Entry *e; int age; } ages[] = {{&a, 30}, {&b, 10}, {&c, 20}};
        for (const auto &x : ages) {
            QFile f(m_dir + "/" + x.e->id + ".txt");
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(now.addSecs(-x.age), QFileDevice::FileModificationTime));
        }
        const QList<Entry> all = store.readAll();
        QCOMPARE(all.size(), 3);
        QCOMPARE(all[0].path, QString("/a"));
        QCOMPARE(all[1].path, QString("/c"));
        QCOMPARE(all[2].path, QString("/b"));
    }
    void onlyOneStoreOwnsTheFolder()
    {
        auto first = std::make_unique<Store>(m_dir);
        QVERIFY(first->lock());
        Store second(m_dir);
        QVERIFY(!second.lock());
        first.reset(); // the owner is gone
        QVERIFY(second.lock());
    }
    void aMissingFolderIsEmptyNotAnError()
    {
        Store store(m_dir + "/never/made");
        QVERIFY(store.readAll().isEmpty());
        store.remove(Store::newId());
    }
};

QTEST_MAIN(tst_Recovery)
#include "tst_Recovery.moc"
