#include "EditSession.h"
#include "Search.h"

#include <QtTest>

using namespace search;

namespace {
Query plain(const QString &p, bool matchCase = false, bool word = false)
{
    return Query(p, Options{matchCase, word, false});
}
Query re(const QString &p, bool matchCase = true)
{
    return Query(p, Options{matchCase, false, true});
}
std::vector<std::pair<size_t, size_t>> pairs(const std::vector<Match> &m)
{
    std::vector<std::pair<size_t, size_t>> out;
    for (const Match &x : m)
        out.emplace_back(x.start, x.end);
    return out;
}
using P = std::vector<std::pair<size_t, size_t>>;
} // namespace

class tst_Search : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { resetWindowBytes(); }

    void plainTextIsLiteral()
    {
        const Rope r("a.b a*b axb");
        QCOMPARE(pairs(findAll(r, plain("a.b"), 100)), (P{{0, 3}}));
        QCOMPARE(pairs(findAll(r, plain("a*b"), 100)), (P{{4, 7}}));
    }

    void caseOption()
    {
        const Rope r("Foo foo FOO");
        QCOMPARE(findAll(r, plain("foo", false), 100).size(), size_t(3));
        QCOMPARE(pairs(findAll(r, plain("foo", true), 100)), (P{{4, 7}}));
    }

    void caseInsensitiveIsUnicode()
    {
        const Rope r(QString::fromUtf8("Straße ÄÖ äö").toUtf8().toStdString());
        QCOMPARE(findAll(r, plain(QString::fromUtf8("äö"), false), 100).size(), size_t(2));
    }

    void wholeWord()
    {
        const Rope r("cat concat cat_ cat. (cat) catty");
        // standalone: "cat" at 0, in "cat." and in "(cat)"
        const auto m = findAll(r, plain("cat", true, true), 100);
        QCOMPARE(m.size(), size_t(3));
        QCOMPARE(m[0].start, size_t(0));
    }

    void wholeWordWithAccentedNeighbours()
    {
        const Rope r(QString::fromUtf8("écat cat").toUtf8().toStdString());
        const auto m = findAll(r, plain("cat", true, true), 100);
        QCOMPARE(m.size(), size_t(1)); // "écat" is one word
    }

    void regexBasics()
    {
        const Rope r("x1 x22 y3");
        QCOMPARE(pairs(findAll(r, re("x\\d+"), 100)), (P{{0, 2}, {3, 6}}));
    }

    void regexAnchorsMatchEveryLine()
    {
        const Rope r("one\ntwo\nthree");
        QCOMPARE(pairs(findAll(r, re("^t\\w+$"), 100)), (P{{4, 7}, {8, 13}}));
    }

    void dotDoesNotCrossLines()
    {
        const Rope r("a\nb");
        QVERIFY(findAll(r, re("a.b"), 100).empty());
        QCOMPARE(findAll(r, plain("a\nb"), 100).size(), size_t(1)); // a line break can be searched for
    }

    void emptyMatchesAreSkipped()
    {
        const Rope r("aaa b");
        QCOMPARE(pairs(findAll(r, re("a*"), 100)), (P{{0, 3}}));
        QVERIFY(findAll(r, re("^"), 100).empty());
    }

    void invalidRegex()
    {
        const Query q = re("(unclosed");
        QVERIFY(!q.isValid());
        QVERIFY(!q.error().isEmpty());
        QVERIFY(findAll(Rope("x"), q, 10).empty());
        QVERIFY(!findNext(Rope("x"), q, 0));
    }

    void emptyPatternMatchesNothing()
    {
        const Query q = plain("");
        QVERIFY(q.isEmpty());
        QVERIFY(!q.isValid());
        QVERIFY(findAll(Rope("abc"), q, 10).empty());
    }

    void offsetsAreBytesNotUtf16()
    {
        const std::string text = QString::fromUtf8("é😀 x é😀 x").toUtf8().toStdString();
        const Rope r(text);
        const auto m = findAll(r, plain("x"), 100);
        QCOMPARE(m.size(), size_t(2));
        for (const Match &x : m)
            QCOMPARE(text.substr(x.start, x.end - x.start), std::string("x"));
        const auto emoji = findAll(r, plain(QString::fromUtf8("😀")), 100);
        QCOMPARE(emoji.size(), size_t(2));
        QCOMPARE(emoji[0].end - emoji[0].start, size_t(4));
    }

    void limitStopsAndReports()
    {
        const Rope r("a a a a a");
        bool limited = false;
        QCOMPARE(findAll(r, plain("a"), 3, {}, &limited).size(), size_t(3));
        QVERIFY(limited);
        findAll(r, plain("a"), 5, {}, &limited);
        QVERIFY(!limited);
    }

    void stopTokenStopsEarly()
    {
        std::stop_source source;
        source.request_stop();
        QVERIFY(findAll(Rope("a a a"), plain("a"), 100, source.get_token()).empty());
        QVERIFY(replaceAll(Rope("a a a"), plain("a"), "b", source.get_token()).empty());
    }

    void findNextGoesRound()
    {
        const Rope r("one two one two");
        bool wrapped = true;
        auto m = findNext(r, plain("two"), 0, &wrapped);
        QVERIFY(m && m->start == 4 && !wrapped);
        m = findNext(r, plain("two"), 5, &wrapped);
        QVERIFY(m && m->start == 12 && !wrapped);
        m = findNext(r, plain("two"), 13, &wrapped);
        QVERIFY(m && m->start == 4 && wrapped);
        QVERIFY(!findNext(r, plain("zzz"), 0, &wrapped));
        QVERIFY(!wrapped);
    }

    void findNextFromInsideAMatchTakesTheNextOne()
    {
        const Rope r("abab");
        auto m = findNext(r, plain("ab"), 1); // inside the first match
        QVERIFY(m && m->start == 2);
    }

    void findPreviousGoesRound()
    {
        const Rope r("one two one two");
        bool wrapped = true;
        auto m = findPrevious(r, plain("one"), 12, &wrapped);
        QVERIFY(m && m->start == 8 && !wrapped);
        m = findPrevious(r, plain("one"), 8, &wrapped);
        QVERIFY(m && m->start == 0 && !wrapped);
        m = findPrevious(r, plain("one"), 0, &wrapped);
        QVERIFY(m && m->start == 8 && wrapped);
        m = findPrevious(r, plain("two"), 4, &wrapped); // the match at 4 starts at `before`: not before it
        QVERIFY(m && m->start == 12 && wrapped);
        QVERIFY(!findPrevious(r, plain("zzz"), 5));
    }

    void findPreviousOnSameLineBeforeCaret()
    {
        const Rope r("aa aa aa\nbb");
        auto m = findPrevious(r, plain("aa"), 6);
        QVERIFY(m && m->start == 3);
    }

    void windowsDoNotLoseOrDuplicateMatches()
    {
        std::string text;
        for (int i = 0; i < 300; ++i)
            text += "line " + std::to_string(i) + " needle\n";
        const Rope r(text);
        const auto whole = pairs(findAll(r, plain("needle"), 1000));
        QCOMPARE(whole.size(), size_t(300));
        for (size_t window : {1u, 7u, 50u, 333u, 1000u, 5000u}) {
            setWindowBytesForTesting(window);
            QCOMPARE(pairs(findAll(r, plain("needle"), 1000)), whole);
            // next / previous walk the same matches
            size_t from = 0;
            for (size_t i = 0; i < whole.size(); ++i) {
                auto m = findNext(r, plain("needle"), from);
                QVERIFY(m);
                QCOMPARE(std::make_pair(m->start, m->end), whole[i]);
                from = m->end;
            }
            size_t before = text.size();
            for (size_t i = whole.size(); i-- > 0;) {
                auto m = findPrevious(r, plain("needle"), before);
                QVERIFY(m);
                QCOMPARE(std::make_pair(m->start, m->end), whole[i]);
                before = m->start;
            }
        }
    }

    void windowSplitsOnlyAtLineBreaks()
    {
        // A match inside a line is never cut by a window edge, however small the window.
        std::string text = std::string(50, 'x') + "NEEDLE" + std::string(50, 'y') + "\nz";
        setWindowBytesForTesting(10);
        QCOMPARE(findAll(Rope(text), plain("NEEDLE"), 10).size(), size_t(1));
        QVERIFY(findNext(Rope(text), plain("NEEDLE"), 70));
        QVERIFY(findPrevious(Rope(text), plain("NEEDLE"), 70));
    }

    void multibyteAcrossWindows()
    {
        std::string text;
        for (int i = 0; i < 100; ++i)
            text += "é😀 target\n";
        setWindowBytesForTesting(33);
        const Rope r(text);
        const auto m = findAll(r, plain("target"), 1000);
        QCOMPARE(m.size(), size_t(100));
        for (const Match &x : m)
            QCOMPARE(text.substr(x.start, x.end - x.start), std::string("target"));
    }

    void findNextStartingInsideAMultibyteLine()
    {
        const std::string text = QString::fromUtf8("😀😀😀 needle 😀 needle").toUtf8().toStdString();
        const Rope r(text);
        auto m = findNext(r, plain("needle"), 12); // after the three emoji and a space? byte 12 = start of " needle"
        QVERIFY(m);
        QCOMPARE(text.substr(m->start, 6), std::string("needle"));
        m = findNext(r, plain("needle"), m->end);
        QVERIFY(m);
        QVERIFY(m->start > 12 + 6);
    }

    void replacementPlainIsLiteral()
    {
        const Rope r("a1 a2");
        const auto reps = replaceAll(r, plain("a"), "$1\\n", {});
        QCOMPARE(reps.size(), size_t(2));
        QCOMPARE(QString::fromStdString(reps[0].text), QString("$1\\n"));
    }

    void replacementRegexGroups()
    {
        const Rope r("john smith");
        const Query q = re("(\\w+) (\\w+)");
        const auto reps = replaceAll(r, q, "\\2, $1 [$0] \\\\ $$ \\t|\\n", {});
        QCOMPARE(reps.size(), size_t(1));
        QCOMPARE(QString::fromStdString(reps[0].text), QString("smith, john [john smith] \\ $ \t|\n"));
        QCOMPARE(reps[0].start, size_t(0));
        QCOMPARE(reps[0].length, size_t(10));
    }

    void replacementMissingGroupIsEmpty()
    {
        const auto reps = replaceAll(Rope("ab"), re("(a)b"), "[\\1\\2]", {});
        QCOMPARE(QString::fromStdString(reps.at(0).text), QString("[a]"));
    }

    void replacementForOneMatchUsesGroupsAndContext()
    {
        const Rope r("let x = 1;\nlet yy = 2;");
        const Query q = re("(?<=let )(\\w+)(?= =)");
        const auto m = findNext(r, q, 11);
        QVERIFY(m);
        QCOMPARE(replacementFor(r, q, *m, "<\\1>"), QString("<yy>"));
        // plain text: as typed
        QCOMPARE(replacementFor(r, plain("x"), Match{4, 5}, "\\1"), QString("\\1"));
    }

    void replaceAllAcrossWindowsMatchesFindAll()
    {
        std::string text;
        for (int i = 0; i < 100; ++i)
            text += "k" + std::to_string(i) + " v\n";
        setWindowBytesForTesting(40);
        const Rope r(text);
        const auto matches = findAll(r, re("k(\\d+)"), 1000);
        const auto reps = replaceAll(r, re("k(\\d+)"), "n\\1", {});
        QCOMPARE(reps.size(), matches.size());
        for (size_t i = 0; i < reps.size(); ++i) {
            QCOMPARE(reps[i].start, matches[i].start);
            QCOMPARE(reps[i].length, matches[i].end - matches[i].start);
        }
    }

    void replaceRangesIsOneUndoStep()
    {
        EditSession session("a b a b a");
        const Rope before = session.rope();
        const auto reps = replaceAll(before, plain("a", true), "xyz", {});
        std::vector<EditSession::RangeEdit> edits;
        for (const auto &r : reps)
            edits.push_back({r.start, r.length, r.text});
        QVERIFY(session.replaceRanges(edits));
        QCOMPARE(QString::fromStdString(session.buffer().text()), QString("xyz b xyz b xyz"));
        // the caret is after the last replacement
        QCOMPARE(session.selections().primary().head, size_t(15));
        QVERIFY(session.undo());
        QCOMPARE(QString::fromStdString(session.buffer().text()), QString("a b a b a"));
        QVERIFY(!session.undo()); // nothing else was recorded
        QVERIFY(session.redo());
        QCOMPARE(QString::fromStdString(session.buffer().text()), QString("xyz b xyz b xyz"));
    }

    void replaceRangesSingleEditIsAlsoItsOwnStep()
    {
        EditSession session("hello");
        session.insertText("x"); // typing before
        QVERIFY(session.replaceRanges({{1, 2, "ZZ"}}));
        QCOMPARE(QString::fromStdString(session.buffer().text()), QString("xZZllo")); // caret was at 0; "x" went in at 0
        QVERIFY(session.undo());
        QCOMPARE(QString::fromStdString(session.buffer().text()), QString("xhello"));
        QVERIFY(!session.replaceRanges({}));
    }
};

QTEST_APPLESS_MAIN(tst_Search)
#include "tst_Search.moc"
