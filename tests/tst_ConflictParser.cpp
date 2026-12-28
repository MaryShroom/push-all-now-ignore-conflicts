#include "ConflictParser.h"

#include <QRandomGenerator>
#include <QtTest>

using namespace conflict;

namespace {

const QByteArray kSimple =
    "before\n"
    "<<<<<<< HEAD\n"
    "ours 1\n"
    "ours 2\n"
    "=======\n"
    "theirs 1\n"
    ">>>>>>> topic\n"
    "after\n";

} // namespace

class tst_ConflictParser : public QObject
{
    Q_OBJECT

private slots:
    void parsesOneConflict()
    {
        const Document doc = parse(kSimple);
        QCOMPARE(doc.regions.size(), size_t(1));
        const Region &r = doc.regions[0];
        QCOMPARE(r.ours, (QList<QByteArray>{"ours 1\n", "ours 2\n"}));
        QCOMPARE(r.theirs, (QList<QByteArray>{"theirs 1\n"}));
        QVERIFY(!r.hasBase);
        QCOMPARE(r.oursLabel, QString("HEAD"));
        QCOMPARE(r.theirsLabel, QString("topic"));
        QCOMPARE(doc.segments.size(), size_t(3)); // before, the conflict, after
    }

    void parsesABaseSection()
    {
        const Document doc = parse("<<<<<<< HEAD\na\n||||||| merged common ancestors\nb\n=======\nc\n>>>>>>> t\n");
        QCOMPARE(doc.regions.size(), size_t(1));
        QVERIFY(doc.regions[0].hasBase);
        QCOMPARE(doc.regions[0].base, (QList<QByteArray>{"b\n"}));
        QCOMPARE(doc.regions[0].ours, (QList<QByteArray>{"a\n"}));
        QCOMPARE(doc.regions[0].theirs, (QList<QByteArray>{"c\n"}));
    }

    void settlesWithEachChoice()
    {
        const Document doc = parse(kSimple);
        QCOMPARE(render(doc, {Choice::Ours}).bytes, QByteArray("before\nours 1\nours 2\nafter\n"));
        QCOMPARE(render(doc, {Choice::Theirs}).bytes, QByteArray("before\ntheirs 1\nafter\n"));
        QCOMPARE(render(doc, {Choice::Both}).bytes, QByteArray("before\nours 1\nours 2\ntheirs 1\nafter\n"));
        QCOMPARE(render(doc, {Choice::Unresolved}).bytes, kSimple);
        QCOMPARE(render(doc, {}).bytes, kSimple); // a missing choice is unresolved
    }

    void settlesOnlyTheChosenRegion()
    {
        const QByteArray two = "<<<<<<< a\n1\n=======\n2\n>>>>>>> b\nmid\n<<<<<<< a\n3\n=======\n4\n>>>>>>> b\n";
        const Document doc = parse(two);
        QCOMPARE(doc.regions.size(), size_t(2));
        const Rendered r = render(doc, {Choice::Unresolved, Choice::Theirs});
        QCOMPARE(r.bytes, QByteArray("<<<<<<< a\n1\n=======\n2\n>>>>>>> b\nmid\n4\n"));
        QCOMPARE(r.startLine[0], 0);
        QCOMPARE(r.startLine[1], -1); // settled: no start marker any more
        QCOMPARE(settledCount({Choice::Unresolved, Choice::Theirs}), 1);
    }

    void keepsCrlfAndAMissingLastNewline()
    {
        const QByteArray crlf = "x\r\n<<<<<<< HEAD\r\no\r\n=======\r\nt\r\n>>>>>>> b";
        const Document doc = parse(crlf);
        QCOMPARE(doc.regions.size(), size_t(1));
        QCOMPARE(render(doc, {}).bytes, crlf);
        const Rendered ours = render(doc, {Choice::Ours});
        QCOMPARE(ours.bytes, QByteArray("x\r\no\r\n"));
        QCOMPARE(ours.display, QByteArray("x\no")); // no "\r", and no newline at the very end
        QCOMPARE(ours.lines.size(), size_t(2));
        const Rendered open = render(doc, {});
        QCOMPARE(open.display, QByteArray("x\n<<<<<<< HEAD\no\n=======\nt\n>>>>>>> b"));
        QCOMPARE(open.lines.size(), size_t(6));
    }

    void markersWithoutPartnersAreText()
    {
        for (const QByteArray &text : {QByteArray("<<<<<<< x\nno end\n"), QByteArray("=======\n>>>>>>> y\n"),
                                       QByteArray("<<<<<<< x\na\n>>>>>>> y\n"), // no middle
                                       QByteArray("<<<<<<<x\na\n=======\nb\n>>>>>>> y\n"), // no space after the marker
                                       QByteArray("<<<<<< x\na\n=======\nb\n>>>>>>> y\n"), // six
                                       QByteArray("<<<<<<x y\na\n=======\nb\n>>>>>>> y\n"), // six, then something else
                                       QByteArray("")}) {
            const Document doc = parse(text);
            QVERIFY2(doc.regions.empty(), text.constData());
            QCOMPARE(render(doc, {}).bytes, text);
        }
    }

    void aStartInsideAConflictBeginsANewOne()
    {
        const QByteArray text = "<<<<<<< a\nx\n<<<<<<< b\ny\n=======\nz\n>>>>>>> c\n";
        const Document doc = parse(text);
        QCOMPARE(doc.regions.size(), size_t(1));
        QCOMPARE(doc.regions[0].oursLabel, QString("b"));
        QCOMPARE(render(doc, {}).bytes, text);
        QCOMPARE(render(doc, {Choice::Ours}).bytes, QByteArray("<<<<<<< a\nx\ny\n"));
    }

    void aSeparatorLineInTheirsIsContent()
    {
        const QByteArray text = "<<<<<<< a\nx\n=======\ny\n=======\nz\n>>>>>>> b\n";
        const Document doc = parse(text);
        QCOMPARE(doc.regions.size(), size_t(1));
        QCOMPARE(doc.regions[0].theirs, (QList<QByteArray>{"y\n", "=======\n", "z\n"}));
    }

    void linesAreLabelled()
    {
        const Rendered r = render(parse(kSimple), {});
        const std::vector<LineKind> want = {LineKind::Plain,   LineKind::StartMarker, LineKind::Ours,
                                            LineKind::Ours,    LineKind::MidMarker,   LineKind::Theirs,
                                            LineKind::EndMarker, LineKind::Plain};
        QCOMPARE(r.lines.size(), want.size());
        for (size_t i = 0; i < want.size(); ++i)
            QVERIFY2(r.lines[i].kind == want[i], qPrintable(QString::number(i)));
        QCOMPARE(r.lines[2].region, 0);
        QCOMPARE(r.lines[0].region, -1);
        const Rendered settled = render(parse(kSimple), {Choice::Theirs});
        QVERIFY(settled.lines[1].kind == LineKind::Resolved);
        QCOMPARE(settled.lines[1].region, 0);
    }

    // Whatever the text looks like, unresolved output is the input and the
    // line bookkeeping matches the text.
    void randomTextRoundTrips()
    {
        QRandomGenerator rng(12345);
        const QList<QByteArray> pieces = {"<<<<<<< HEAD", "<<<<<<<", "=======", ">>>>>>> x", ">>>>>>>", "||||||| base",
                                          "text", "more text", "", "=======x", "<<<<<<<< no"};
        for (int round = 0; round < 3000; ++round) {
            QByteArray text;
            const int count = int(rng.bounded(14));
            for (int i = 0; i < count; ++i) {
                text += pieces[int(rng.bounded(pieces.size()))];
                text += rng.bounded(5) == 0 ? "\r\n" : "\n";
            }
            if (!text.isEmpty() && rng.bounded(4) == 0)
                text.chop(text.endsWith("\r\n") ? 2 : 1);

            const Document doc = parse(text);
            const Rendered plain = render(doc, {});
            QCOMPARE(plain.bytes, text);

            std::vector<Choice> choices(doc.regions.size());
            for (Choice &c : choices)
                c = Choice(rng.bounded(4));
            const Rendered r = render(doc, choices);
            // One info per displayed line.
            const qsizetype shown = r.lines.empty() ? 0 : r.display.count('\n') + 1;
            QCOMPARE(size_t(shown), r.lines.size());
            QCOMPARE(r.lines.empty(), r.bytes.isEmpty());
            // Settled regions leave no markers of their own behind.
            for (size_t i = 0; i < choices.size(); ++i) {
                const bool open = choices[i] == Choice::Unresolved;
                QCOMPARE(r.startLine[i] >= 0, open);
            }
        }
    }
};

QTEST_GUILESS_MAIN(tst_ConflictParser)
#include "tst_ConflictParser.moc"
