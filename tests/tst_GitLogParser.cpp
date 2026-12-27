#include "GitLogParser.h"

#include <QtTest>

namespace {

QByteArray record(const QByteArray &hash, const QByteArray &parents, const QByteArray &name, const QByteArray &time,
                  const QByteArray &decorations, const QByteArray &subject)
{
    return hash + '\x1f' + parents + '\x1f' + name + '\x1f' + name.toLower() + "@x.org" + '\x1f' + time + '\x1f'
        + decorations + '\x1f' + subject;
}

const QByteArray h1(40, 'a');
const QByteArray h2(40, 'b');
const QByteArray h3(40, 'c');

} // namespace

class tst_GitLogParser : public QObject
{
    Q_OBJECT

private slots:
    void parsesCommits()
    {
        QByteArray out = record(h1, h2 + " " + h3, "Ann", "1700000000", "HEAD -> refs/heads/main", "Merge x") + '\0'
            + record(h2, h3, "Bo B", "1690000000", "", "Second") + '\0' + record(h3, "", "C\xC3\xA9", "1680000000", "", "Root") + '\0';
        const auto result = parseLog(out);
        QVERIFY(result);
        const QList<GitCommit> &commits = result.value();
        QCOMPARE(commits.size(), 3);
        QCOMPARE(commits[0].hash, QString(h1));
        QCOMPARE(commits[0].parents, (QStringList{QString(h2), QString(h3)}));
        QCOMPARE(commits[0].authorName, QString("Ann"));
        QCOMPARE(commits[0].authorEmail, QString("ann@x.org"));
        QCOMPARE(commits[0].time, qint64(1700000000));
        QCOMPARE(commits[0].subject, QString("Merge x"));
        QCOMPARE(commits[0].refs.size(), 1);
        QVERIFY(commits[1].refs.isEmpty());
        QCOMPARE(commits[1].authorName, QString("Bo B"));
        QVERIFY(commits[2].parents.isEmpty());
        QCOMPARE(commits[2].authorName, QString::fromUtf8("C\xC3\xA9"));
    }

    void emptyOutputIsNoCommits()
    {
        const auto result = parseLog(QByteArray());
        QVERIFY(result);
        QVERIFY(result.value().isEmpty());
    }

    void aSubjectMayBeEmptyOrHoldUnitSeparators()
    {
        QByteArray out = record(h1, "", "A", "1", "", "") + '\0' + record(h2, "", "A", "2", "", "a\x1f" "b") + '\0';
        const auto result = parseLog(out);
        QVERIFY(result);
        QCOMPARE(result.value()[0].subject, QString());
        QCOMPARE(result.value()[1].subject, QString("a\x1f" "b"));
    }

    void anUnknownShapeIsAnError()
    {
        const auto result = parseLog("not a log\0");
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::InvalidOutput);
        QVERIFY(!parseLog(record("abc", "", "A", "1", "", "s") + '\0'));
    }

    void decorations()
    {
        const QList<GitRef> refs = parseDecorations(
            "HEAD -> refs/heads/main, tag: refs/tags/v1.0, refs/remotes/origin/main, refs/remotes/origin/HEAD, refs/stash, refs/heads/feature/x");
        QCOMPARE(refs.size(), 4);
        QCOMPARE(refs[0].name, QString("main"));
        QCOMPARE(refs[0].kind, GitRef::Kind::Branch);
        QVERIFY(refs[0].current);
        QCOMPARE(refs[1].name, QString("v1.0"));
        QCOMPARE(refs[1].kind, GitRef::Kind::Tag);
        QCOMPARE(refs[2].name, QString("origin/main"));
        QCOMPARE(refs[2].kind, GitRef::Kind::Remote);
        QCOMPARE(refs[3].name, QString("feature/x"));
        QVERIFY(!refs[3].current);

        const QList<GitRef> detached = parseDecorations("HEAD, refs/heads/x");
        QCOMPARE(detached.size(), 2);
        QCOMPARE(detached[0].kind, GitRef::Kind::Head);
        QVERIFY(detached[0].current);
        QVERIFY(parseDecorations("").isEmpty());
    }
};

QTEST_APPLESS_MAIN(tst_GitLogParser)
#include "tst_GitLogParser.moc"
