#include "GitStatusParser.h"

#include <QFile>
#include <QtTest>

namespace {
// Output captured from real git 2.43 with `git status --porcelain=v2 -z --branch`.
QByteArray fixture(const char *name)
{
    QFile file(QStringLiteral(PANIC_TEST_DATA_DIR "/%1").arg(QLatin1String(name)));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Builds -z output from lines.
QByteArray records(const QList<QByteArray> &lines)
{
    QByteArray out;
    for (const QByteArray &line : lines)
        out += line + '\0';
    return out;
}
} // namespace

class tst_StatusParser : public QObject
{
    Q_OBJECT

private slots:
    void cleanStatus()
    {
        const auto result = parseStatusV2(fixture("status-clean.bin"));
        QVERIFY(result);
        QCOMPARE(result.value().branch.head, "main");
        QCOMPARE(result.value().branch.oid.size(), 40);
        QVERIFY(!result.value().branch.detached);
        QVERIFY(result.value().branch.upstream.isEmpty());
        QVERIFY(result.value().entries.isEmpty());
    }

    void initialCommit()
    {
        const auto result = parseStatusV2(fixture("status-initial.bin"));
        QVERIFY(result);
        QCOMPARE(result.value().branch.head, "main");
        QVERIFY(result.value().branch.oid.isEmpty());
        QCOMPARE(result.value().entries.size(), 1);
        const GitStatusEntry &e = result.value().entries[0];
        QCOMPARE(e.path, "a");
        QCOMPARE(e.index, GitFileState::Added);
        QCOMPARE(e.worktree, GitFileState::Unmodified);
    }

    void detachedHead()
    {
        const auto result = parseStatusV2(fixture("status-detached.bin"));
        QVERIFY(result);
        QVERIFY(result.value().branch.detached);
        QVERIFY(result.value().branch.head.isEmpty());
        QCOMPARE(result.value().branch.oid.size(), 40);
        QCOMPARE(result.value().entries.size(), 1);
        QCOMPARE(result.value().entries[0].worktree, GitFileState::Modified);
        QCOMPARE(result.value().entries[0].index, GitFileState::Unmodified);
    }

    void upstreamRenamesAndOddNames()
    {
        const auto result = parseStatusV2(fixture("status-upstream-renames.bin"));
        QVERIFY(result);
        const GitStatus &s = result.value();
        QCOMPARE(s.branch.upstream, "origin/main");
        QCOMPARE(s.branch.ahead, 1);
        QCOMPARE(s.branch.behind, 2);

        QHash<QString, GitStatusEntry> byPath;
        for (const GitStatusEntry &e : s.entries)
            byPath.insert(e.path, e);
        QCOMPARE(s.entries.size(), 6);

        QCOMPARE(byPath["f"].worktree, GitFileState::Modified); // mode change
        QCOMPARE(byPath["moved local"].index, GitFileState::Renamed);
        QCOMPARE(byPath["moved local"].origPath, "local");
        QCOMPARE(byPath["sp ace.txt"].index, GitFileState::Added);
        QCOMPARE(byPath["sp ace.txt"].worktree, GitFileState::Modified);
        QVERIFY(byPath.contains(QString::fromUtf8("é日本.txt")));
        QVERIFY(byPath.contains("nl\nname"));
        QVERIFY(byPath["newdir/"].untracked);
    }

    void conflict()
    {
        const auto result = parseStatusV2(fixture("status-conflict.bin"));
        QVERIFY(result);
        QCOMPARE(result.value().entries.size(), 1);
        QVERIFY(result.value().entries[0].unmerged);
        QCOMPARE(result.value().entries[0].path, "x");
    }

    void conflictKindsFollowTheTwoLetters()
    {
        const QByteArray sha(40, 'a');
        const QList<QPair<QByteArray, GitConflictKind>> table = {
            {"UU", GitConflictKind::BothModified}, {"AA", GitConflictKind::BothAdded},
            {"DD", GitConflictKind::BothDeleted},  {"AU", GitConflictKind::AddedByUs},
            {"UA", GitConflictKind::AddedByThem},  {"DU", GitConflictKind::DeletedByUs},
            {"UD", GitConflictKind::DeletedByThem}};
        for (const auto &row : table) {
            const auto result =
                parseStatusV2(records({"u " + row.first + " N... 1 2 3 4 " + sha + " " + sha + " " + sha + " f.txt"}));
            QVERIFY(result);
            QCOMPARE(result.value().entries.size(), 1);
            QVERIFY(result.value().entries[0].conflict == row.second);
            QVERIFY(result.value().entries[0].unmerged);
        }
        // A file that is not in conflict says so.
        const auto plain = parseStatusV2(records({"1 .M N... 100644 100644 100644 " + sha + " " + sha + " p"}));
        QVERIFY(plain.value().entries[0].conflict == GitConflictKind::None);
    }

    void typeChange()
    {
        const auto result = parseStatusV2(fixture("status-typechange.bin"));
        QVERIFY(result);
        QCOMPARE(result.value().entries.size(), 1);
        QCOMPARE(result.value().entries[0].worktree, GitFileState::TypeChanged);
    }

    void emptyOutput()
    {
        const auto result = parseStatusV2(QByteArray());
        QVERIFY(result);
        QVERIFY(result.value().entries.isEmpty());
    }

    void ignoredAndUnknownHeadersAreSkipped()
    {
        const auto result = parseStatusV2(records({
            "# branch.head main",
            "# stash 3",
            "! build/",
            "? new.txt",
        }));
        QVERIFY(result);
        QCOMPARE(result.value().entries.size(), 1);
        QCOMPARE(result.value().entries[0].path, "new.txt");
    }

    void missingFinalNulIsTolerated()
    {
        QByteArray out = records({"? a"});
        out.chop(1);
        const auto result = parseStatusV2(out);
        QVERIFY(result);
        QCOMPARE(result.value().entries.size(), 1);
    }

    void trailingSpaceAndLeadingSpaceInPath()
    {
        const auto result = parseStatusV2(records({"? \"a b \" ", "? lead"}));
        QVERIFY(result);
        QCOMPARE(result.value().entries[0].path, "\"a b \" ");
    }

    void malformedInput_data()
    {
        QTest::addColumn<QByteArray>("output");
        const QByteArray sha(40, 'a');
        QTest::newRow("unknown record") << records({"x something"});
        QTest::newRow("untracked without path") << records({"?"});
        QTest::newRow("changed entry too short") << records({"1 M. N... 100644"});
        QTest::newRow("bad state letter") << records({"1 Z. N... 100644 100644 100644 " + sha + " " + sha + " p"});
        QTest::newRow("bad XY length") << records({"1 M N... 100644 100644 100644 " + sha + " " + sha + " p"});
        QTest::newRow("rename without original path")
            << records({"2 R. N... 100644 100644 100644 " + sha + " " + sha + " R100 new"});
        QTest::newRow("bad ahead/behind") << records({"# branch.ab +x -1"});
        QTest::newRow("unmerged too short") << records({"u UU N... 1 2 3"});
    }

    void malformedInput()
    {
        QFETCH(QByteArray, output);
        const auto result = parseStatusV2(output);
        QVERIFY(!result);
        QCOMPARE(result.error().kind, GitErrorKind::InvalidOutput);
    }
};

QTEST_APPLESS_MAIN(tst_StatusParser)
#include "tst_StatusParser.moc"
