#include "SessionState.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

using namespace session;

class tst_Session : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QString file(const QString &name)
    {
        const QString path = m_dir.filePath(name);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly))
            return {};
        f.write("x");
        return path;
    }
    QSettings settings() { return QSettings(m_dir.filePath("s.ini"), QSettings::IniFormat); }

private slots:
    void initTestCase() { QVERIFY(m_dir.isValid()); }
    void init() { QFile::remove(m_dir.filePath("s.ini")); }

    void roundTrip()
    {
        State s;
        s.folder = m_dir.path();
        s.files = {file("a.txt"), file("b.txt"), file("c.txt")};
        s.current = 1;
        QSettings st = settings();
        save(st, s);
        QCOMPARE(load(st), s);
    }
    void nothingSavedGivesEmpty()
    {
        QSettings st = settings();
        QVERIFY(load(st).isEmpty());
    }
    void emptyStateClearsOldSession()
    {
        QSettings st = settings();
        State s;
        s.folder = m_dir.path();
        save(st, s);
        save(st, State{});
        QVERIFY(load(st).isEmpty());
    }
    void goneFilesAndFolderAreDropped()
    {
        const QString a = file("a.txt");
        const QString b = file("b.txt");
        State s;
        s.folder = m_dir.filePath("nope");
        s.files = {a, m_dir.filePath("missing.txt"), b};
        s.current = 2;
        QSettings st = settings();
        save(st, s);
        const State got = load(st);
        QVERIFY(got.folder.isEmpty());
        QCOMPARE(got.files, QStringList({a, b}));
        QCOMPARE(got.current, 1); // still b
    }
    void goneCurrentFileGivesNoCurrent()
    {
        const QString a = file("a.txt");
        State s;
        s.files = {a, m_dir.filePath("missing.txt")};
        s.current = 1;
        QSettings st = settings();
        save(st, s);
        QCOMPARE(load(st).current, -1);
    }
    void badValuesAreHandled()
    {
        QSettings st = settings();
        st.setValue("session/version", 1);
        st.setValue("session/files", QStringList({file("a.txt"), file("a.txt"), ""}));
        st.setValue("session/current", 99);
        const State got = load(st);
        QCOMPARE(got.files.size(), 1); // duplicates and blanks are dropped
        QCOMPARE(got.current, -1);
    }
    void otherVersionIsIgnored()
    {
        QSettings st = settings();
        State s;
        s.folder = m_dir.path();
        save(st, s);
        st.setValue("session/version", 2);
        QVERIFY(load(st).isEmpty());
    }
    void listIsCapped()
    {
        State s;
        for (int i = 0; i < 250; ++i)
            s.files << file(QString("f%1.txt").arg(i));
        QSettings st = settings();
        save(st, s);
        QCOMPARE(load(st).files.size(), 200);
    }
    void languagesAreKeptPerFile()
    {
        QSettings st = settings();
        QCOMPARE(languageFor(st, "/a/notes.txt"), QString());
        setLanguageFor(st, "/a/notes.txt", "cpp");
        setLanguageFor(st, "/a/other.txt", "none");
        QCOMPARE(languageFor(st, "/a/notes.txt"), QString("cpp"));
        QCOMPARE(languageFor(st, "/a/other.txt"), QString("none"));
        QCOMPARE(languageFor(st, "/a/notes"), QString()); // not a tail of another path
        QCOMPARE(languageFor(st, "/b/notes.txt"), QString());
        setLanguageFor(st, "/a/notes.txt", "python"); // changed
        QCOMPARE(languageFor(st, "/a/notes.txt"), QString("python"));
        QCOMPARE(languageFor(st, "/a/other.txt"), QString("none"));
        setLanguageFor(st, "/a/notes.txt", QString()); // back to by file name
        QCOMPARE(languageFor(st, "/a/notes.txt"), QString());
        QCOMPARE(languageFor(st, "/a/other.txt"), QString("none"));
        setLanguageFor(st, "/a/other.txt", QString());
        QVERIFY(!st.contains("languages/byFile")); // nothing left behind
    }
    void aRenamedFileKeepsItsLanguage()
    {
        QSettings st = settings();
        setLanguageFor(st, "/a/old.txt", "cpp");
        moveLanguage(st, "/a/old.txt", "/a/new.txt");
        QCOMPARE(languageFor(st, "/a/old.txt"), QString());
        QCOMPARE(languageFor(st, "/a/new.txt"), QString("cpp"));
        moveLanguage(st, "/a/none.txt", "/a/x.txt"); // nothing to move
        QCOMPARE(languageFor(st, "/a/x.txt"), QString());
    }
    void oldLanguagesFallOutAtTheCap()
    {
        QSettings st = settings();
        for (int i = 0; i < 520; ++i)
            setLanguageFor(st, QString("/f/%1.txt").arg(i), "cpp");
        QCOMPARE(languageFor(st, "/f/0.txt"), QString());
        QCOMPARE(languageFor(st, "/f/19.txt"), QString());
        QCOMPARE(languageFor(st, "/f/20.txt"), QString("cpp"));
        QCOMPARE(languageFor(st, "/f/519.txt"), QString("cpp"));
    }
    void oddInputIsNotKept()
    {
        QSettings st = settings();
        setLanguageFor(st, "/a/tab\t.txt", "cpp");
        setLanguageFor(st, QString(), "cpp");
        QVERIFY(!st.contains("languages/byFile"));
    }
};

QTEST_APPLESS_MAIN(tst_Session)
#include "tst_Session.moc"
