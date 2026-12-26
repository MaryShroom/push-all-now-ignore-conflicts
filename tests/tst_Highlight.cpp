#include "HighlightMap.h"
#include "Languages.h"
#include "Rope.h"
#include "SyntaxHighlighter.h"
#include "TextBuffer.h"

#include <QScopeGuard>
#include <QtTest>

#include <condition_variable>
#include <mutex>
#include <random>

using namespace highlight;

namespace {

// Waits for the worker the way the UI would: it signals, then we poll.
struct Waiter {
    std::mutex mutex;
    std::condition_variable condition;
    uint64_t arrivals = 0;

    SyntaxHighlighter::Notify notify()
    {
        return [this] {
            std::lock_guard<std::mutex> lock(mutex);
            ++arrivals;
            condition.notify_all();
        };
    }

    // Polls until the highlighter has parsed everything up to its last edit and the map has it.
    bool settle(SyntaxHighlighter &highlighter, HighlightMap &map, int milliseconds = 20000)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
        for (;;) {
            highlighter.poll(map);
            if (highlighter.parsedRevision() == highlighter.revision()) {
                highlighter.poll(map); // a result may have come between the two
                if (highlighter.parsedRevision() == highlighter.revision())
                    return true;
            }
            std::unique_lock<std::mutex> lock(mutex);
            if (condition.wait_until(lock, deadline) == std::cv_status::timeout)
                return false;
        }
    }
};

Token tokenAt(const HighlightMap &map, size_t offset)
{
    std::vector<Span> spans;
    map.spansIn(offset, offset + 1, spans);
    return spans.empty() ? Token::None : spans.front().token;
}

// The token of the first occurrence of `word` in `text`.
Token tokenOf(const std::string &text, const HighlightMap &map, const std::string &word)
{
    const size_t at = text.find(word);
    return at == std::string::npos ? Token::Count : tokenAt(map, at);
}

bool waiterSettle(SyntaxHighlighter &highlighter, HighlightMap &map)
{
    // Poll until caught up.
    for (int i = 0; i < 4000; ++i) {
        highlighter.poll(map);
        if (highlighter.parsedRevision() == highlighter.revision()) {
            highlighter.poll(map);
            return true;
        }
        QTest::qWait(5);
    }
    return false;
}

std::vector<Span> highlightFresh(const Language &language, const Rope &rope)
{
    Waiter waiter;
    SyntaxHighlighter highlighter(language, waiter.notify());
    HighlightMap map;
    highlighter.setDocument(rope);
    highlighter.setRange(0, rope.size());
    waiter.settle(highlighter, map);
    return map.spans();
}

} // namespace

class tst_Highlight : public QObject
{
    Q_OBJECT

private slots:
    // ---- HighlightMap ----

    void mapFindsSpansInARange()
    {
        HighlightMap map;
        map.set(0, 100, {{0, 5, Token::Keyword}, {10, 20, Token::String}, {30, 40, Token::Comment}});
        std::vector<Span> out;
        map.spansIn(12, 35, out);
        QCOMPARE(out.size(), size_t(2));
        QCOMPARE(out[0], (Span{12, 20, Token::String})); // cut to the range
        QCOMPARE(out[1], (Span{30, 35, Token::Comment}));
        out.clear();
        map.spansIn(5, 10, out);
        QVERIFY(out.empty()); // the gap between two spans
        out.clear();
        map.spansIn(0, 1, out);
        QCOMPARE(out.size(), size_t(1));
        QVERIFY(map.covers(10, 100));
        QVERIFY(!map.covers(10, 101));
    }

    void mapFollowsInsertions()
    {
        HighlightMap map;
        map.set(0, 50, {{10, 20, Token::String}});
        map.applyChange(5, 0, 3); // before: everything moves
        QCOMPARE(map.spans()[0], (Span{13, 23, Token::String}));
        map.applyChange(23, 0, 2); // at the end: the new text is not part of it
        QCOMPARE(map.spans()[0], (Span{13, 23, Token::String}));
        map.applyChange(13, 0, 2); // at the start: neither
        QCOMPARE(map.spans()[0], (Span{15, 25, Token::String}));
        map.applyChange(20, 0, 4); // inside: it grows, so typing in a string stays a string
        QCOMPARE(map.spans()[0], (Span{15, 29, Token::String}));
        QCOMPARE(map.rangeEnd(), size_t(61)); // 50 and the 11 bytes added
    }

    void theCoveredRangeDoesNotGrowWithTextTypedAtItsEdges()
    {
        HighlightMap map;
        map.set(10, 50, {});
        map.applyChange(50, 0, 3); // at the end: not covered
        QCOMPARE(map.rangeEnd(), size_t(50));
        map.applyChange(10, 0, 2); // at the start: moves
        QCOMPARE(map.rangeStart(), size_t(12));
        QCOMPARE(map.rangeEnd(), size_t(52));
    }

    void mapFollowsDeletionsAndReplacements()
    {
        HighlightMap map;
        map.set(0, 100, {{10, 20, Token::Keyword}, {30, 40, Token::Comment}, {50, 60, Token::String}});
        map.applyChange(15, 20, 0); // from inside the first to inside the second
        QCOMPARE(map.spans().size(), size_t(3));
        QCOMPARE(map.spans()[0], (Span{10, 15, Token::Keyword})); // its end was cut
        QCOMPARE(map.spans()[1], (Span{15, 20, Token::Comment})); // its start was cut
        QCOMPARE(map.spans()[2], (Span{30, 40, Token::String}));  // moved back
        map.applyChange(0, 100, 0); // everything
        QVERIFY(map.spans().empty());
    }

    void mapKeepsSpansSortedWhateverTheEdit()
    {
        std::mt19937 random(7);
        for (int round = 0; round < 300; ++round) {
            HighlightMap map;
            std::vector<Span> spans;
            size_t at = 0;
            for (int i = 0; i < 20; ++i) {
                at += random() % 5;
                const size_t length = 1 + random() % 6;
                spans.push_back({at, at + length, Token::Keyword});
                at += length;
            }
            map.set(0, at + 10, spans);
            for (int edit = 0; edit < 5; ++edit) {
                const size_t offset = random() % (at + 1);
                map.applyChange(offset, random() % 12, random() % 12);
                size_t last = 0;
                for (const Span &span : map.spans()) {
                    QVERIFY(span.start < span.end);
                    QVERIFY(span.start >= last);
                    last = span.end;
                }
            }
        }
    }

    void captureNamesMapToTokens()
    {
        QCOMPARE(tokenForCapture("keyword"), Token::Keyword);
        QCOMPARE(tokenForCapture("keyword.control"), Token::Keyword);
        QCOMPARE(tokenForCapture("function.builtin"), Token::Function);
        QCOMPARE(tokenForCapture("string.escape"), Token::Escape);
        QCOMPARE(tokenForCapture("string"), Token::String);
        QCOMPARE(tokenForCapture("variable"), Token::None);
        QCOMPARE(tokenForCapture("variable.builtin"), Token::Keyword);
        QCOMPARE(tokenForCapture("punctuation.delimiter"), Token::None);
        QCOMPARE(tokenForCapture("something.new"), Token::None);
    }

    // ---- languages ----

    void filesFindTheirLanguage()
    {
        QVERIFY(languageForFileName("main.c"));
        QCOMPARE(languageForFileName("main.c")->name, std::string("c"));
        QCOMPARE(languageForFileName("main.cpp")->name, std::string("cpp"));
        QCOMPARE(languageForFileName("UTIL.HPP")->name, std::string("cpp"));
        QCOMPARE(languageForFileName("x.h")->name, std::string("cpp"));
        QVERIFY(!languageForFileName("README.md"));
        QVERIFY(!languageForFileName("Makefile"));
        QVERIFY(!languageForFileName(""));
        QVERIFY(languageByName("cpp"));
        QVERIFY(!languageByName("cobol"));
    }

    void everyQueryLoads()
    {
        for (const char *name : {"c", "cpp"}) {
            Waiter waiter;
            SyntaxHighlighter highlighter(*languageByName(name), waiter.notify());
            QVERIFY2(highlighter.ok(), highlighter.error().c_str());
        }
    }

    // ---- highlighting ----

    void cIsColored()
    {
        const std::string text =
            "#include <stdio.h>\n"
            "#define MAX 10\n"
            "// say hello\n"
            "static int count = 42;\n"
            "int main(void) {\n"
            "    char c = 'x';\n"
            "    printf(\"hi\\n\");\n"
            "    return 0;\n"
            "}\n";
        Waiter waiter;
        SyntaxHighlighter highlighter(*languageByName("c"), waiter.notify());
        HighlightMap map;
        highlighter.setDocument(Rope(text));
        highlighter.setRange(0, text.size());
        QVERIFY(waiter.settle(highlighter, map));
        QCOMPARE(tokenOf(text, map, "#include"), Token::Preprocessor);
        QCOMPARE(tokenOf(text, map, "<stdio.h>"), Token::String);
        QCOMPARE(tokenOf(text, map, "MAX"), Token::Constant);
        QCOMPARE(tokenOf(text, map, "// say"), Token::Comment);
        QCOMPARE(tokenOf(text, map, "say hello"), Token::Comment);
        QCOMPARE(tokenOf(text, map, "static"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "int count"), Token::Type);
        QCOMPARE(tokenOf(text, map, "42"), Token::Number);
        QCOMPARE(tokenOf(text, map, "main"), Token::Function);
        QCOMPARE(tokenOf(text, map, "'x'"), Token::String);
        QCOMPARE(tokenOf(text, map, "printf"), Token::Function);
        QCOMPARE(tokenOf(text, map, "\\n"), Token::Escape);
        QCOMPARE(tokenOf(text, map, "\"hi"), Token::String);
        QCOMPARE(tokenOf(text, map, "return"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "= 42"), Token::Operator);
        QCOMPARE(tokenOf(text, map, "count"), Token::None); // a plain variable
        QCOMPARE(tokenOf(text, map, "{"), Token::None);
    }

    void cppIsColored()
    {
        const std::string text =
            "namespace Shapes {\n"
            "class Circle : public Base {\n"
            "public:\n"
            "    explicit Circle(double r) noexcept : radius(r) {}\n"
            "    double area() const override { return 3.14 * radius * radius; }\n"
            "    ~Circle();\n"
            "private:\n"
            "    double radius;\n"
            "};\n"
            "}\n"
            "template <typename T> auto twice(T v) { return v + v; }\n"
            "void run() {\n"
            "    auto p = std::make_unique<Shapes::Circle>(1.0);\n"
            "    const char *s = R\"(raw)\";\n"
            "    if (p == nullptr || this_is_not) throw 1;\n"
            "}\n";
        Waiter waiter;
        SyntaxHighlighter highlighter(*languageByName("cpp"), waiter.notify());
        HighlightMap map;
        highlighter.setDocument(Rope(text));
        highlighter.setRange(0, text.size());
        QVERIFY(waiter.settle(highlighter, map));
        QCOMPARE(tokenOf(text, map, "namespace"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "class"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "Circle :"), Token::Type);
        QCOMPARE(tokenOf(text, map, "public:"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "explicit"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "noexcept"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "area"), Token::Function);
        QCOMPARE(tokenOf(text, map, "override"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "~Circle"), Token::Function);
        QCOMPARE(tokenOf(text, map, "3.14"), Token::Number);
        QCOMPARE(tokenOf(text, map, "radius;\n};"), Token::Property);
        QCOMPARE(tokenOf(text, map, "template"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "auto twice"), Token::Type);
        QCOMPARE(tokenOf(text, map, "twice"), Token::Function);
        QCOMPARE(tokenOf(text, map, "make_unique"), Token::Function);
        QCOMPARE(tokenOf(text, map, "std::make"), Token::None); // lower case namespace is plain
        QCOMPARE(tokenOf(text, map, "R\"(raw"), Token::String);
        QCOMPARE(tokenOf(text, map, "nullptr"), Token::Constant);
        QCOMPARE(tokenOf(text, map, "throw"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "this_is_not"), Token::None);
    }

    void onlyTheRangeIsColored()
    {
        const std::string text = "int a;\nint b;\nint c;\n";
        Waiter waiter;
        SyntaxHighlighter highlighter(*languageByName("c"), waiter.notify());
        HighlightMap map;
        highlighter.setDocument(Rope(text));
        highlighter.setRange(7, 14); // the middle line
        QVERIFY(waiter.settle(highlighter, map));
        QCOMPARE(map.rangeStart(), size_t(7));
        QCOMPARE(map.rangeEnd(), size_t(14));
        QCOMPARE(tokenAt(map, 0), Token::None);
        QCOMPARE(tokenAt(map, 7), Token::Type);
        QCOMPARE(tokenAt(map, 14), Token::None);
        // Moving the range asks again, without parsing again.
        highlighter.setRange(0, 6);
        waiter.settle(highlighter, map);
        for (int i = 0; i < 1000 && map.rangeStart() != 0; ++i) {
            QTest::qWait(5);
            highlighter.poll(map);
        }
        QCOMPARE(map.rangeStart(), size_t(0));
        QCOMPARE(tokenAt(map, 0), Token::Type);
    }

    // ---- incremental ----

    void anEditShowsUpAndMatchesAFreshParse()
    {
        TextBuffer buffer("int main() {\n  return 0;\n}\n");
        Waiter waiter;
        SyntaxHighlighter highlighter(*languageByName("c"), waiter.notify());
        HighlightMap map;
        buffer.addObserver([&](const TextChange &change) {
            highlighter.edited(buffer.rope(), change);
            map.applyChange(change.offset, change.oldLength, change.newLength);
        });
        highlighter.setDocument(buffer.rope());
        highlighter.setRange(0, buffer.size());
        QVERIFY(waiter.settle(highlighter, map));

        buffer.insert(buffer.text().find("0;"), "/* zero */ ");
        // Right away, before the worker has answered, the old colors are in place.
        QCOMPARE(tokenOf(buffer.text(), map, "return"), Token::Keyword);
        QVERIFY(waiter.settle(highlighter, map));
        QCOMPARE(tokenOf(buffer.text(), map, "/* zero"), Token::Comment);
        QCOMPARE(map.spans(), highlightFresh(*languageByName("c"), buffer.rope()));
    }

    void editsBeforeTheWorkerAnswersAreAllAccountedFor()
    {
        // Many edits in a row, none waited for. The final answer must be the same
        // as parsing the final text from scratch, whatever got in between.
        std::mt19937 random(11);
        const char *pieces[] = {"int ", "x", " = ", "1;", "\n", "// c", "\"s\"", "{", "}", "if (", ")", "foo(", "#if ", "'", "*/", "/*"};
        for (int round = 0; round < 25; ++round) {
            TextBuffer buffer("int main() {\n  int x = 1;\n  return x;\n}\n");
            Waiter waiter;
            SyntaxHighlighter highlighter(*languageByName("c"), waiter.notify());
            HighlightMap map;
            buffer.addObserver([&](const TextChange &change) {
                highlighter.edited(buffer.rope(), change);
                map.applyChange(change.offset, change.oldLength, change.newLength);
            });
            highlighter.setDocument(buffer.rope());
            highlighter.setRange(0, buffer.size());
            for (int edit = 0; edit < 40; ++edit) {
                const size_t offset = random() % (buffer.size() + 1);
                size_t remove = random() % 4 == 0 ? random() % 6 : 0;
                remove = std::min(remove, buffer.size() - offset);
                // Keep edits on character boundaries; the pieces are ASCII, so it is the text that matters.
                buffer.replace(offset, remove, pieces[random() % std::size(pieces)]);
                highlighter.setRange(0, buffer.size());
                if (random() % 5 == 0)
                    highlighter.poll(map);
            }
            QVERIFY(waiter.settle(highlighter, map));
            QCOMPARE(map.spans(), highlightFresh(*languageByName("c"), buffer.rope()));
        }
    }

    void aResultThatIsAlreadyOutOfDateIsMovedOverTheEditsSinceThen()
    {
        // The worker holds up its notification while the document is edited again,
        // so the result the UI takes is for text that is one edit old.
        std::mutex mutex;
        std::condition_variable condition;
        bool open = true;
        bool blocked = false;
        SyntaxHighlighter::Notify gate = [&] {
            std::unique_lock<std::mutex> lock(mutex);
            blocked = true;
            condition.notify_all();
            condition.wait(lock, [&] { return open; });
        };
        TextBuffer buffer("return 1;\n");
        SyntaxHighlighter highlighter(*languageByName("c"), gate);
        // However this ends, the worker must be let go before the highlighter is destroyed.
        const auto letGo = qScopeGuard([&] {
            {
                std::lock_guard<std::mutex> lock(mutex);
                open = true;
            }
            condition.notify_all();
        });
        HighlightMap map;
        buffer.addObserver([&](const TextChange &change) {
            highlighter.edited(buffer.rope(), change);
            map.applyChange(change.offset, change.oldLength, change.newLength);
        });
        highlighter.setDocument(buffer.rope());
        highlighter.setRange(0, buffer.size());
        {
            std::unique_lock<std::mutex> lock(mutex);
            condition.wait(lock, [&] { return blocked; });
            open = false; // from now on the worker stops after producing a result
            blocked = false;
        }
        highlighter.poll(map);
        QCOMPARE(tokenAt(map, 0), Token::Keyword);

        buffer.insert(0, "\n\n"); // the worker parses this and then waits in the gate
        {
            std::unique_lock<std::mutex> lock(mutex);
            condition.wait(lock, [&] { return blocked; });
        }
        buffer.insert(0, "\n\n\n"); // and this happens while it waits
        QCOMPARE(highlighter.parsedRevision(), highlighter.revision() - 1);
        QVERIFY(highlighter.poll(map)); // the result is for the text before the second edit
        QCOMPARE(map.spans().front().start, size_t(5)); // moved on over it
        QCOMPARE(tokenAt(map, 5), Token::Keyword);
        QCOMPARE(tokenAt(map, 0), Token::None);
        {
            std::lock_guard<std::mutex> lock(mutex);
            open = true;
        }
        condition.notify_all();
        QVERIFY(waiterSettle(highlighter, map));
        QCOMPARE(map.spans(), highlightFresh(*languageByName("c"), buffer.rope()));
    }

    void aUnicodeDocumentKeepsItsByteOffsets()
    {
        const std::string text = "// \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E \xF0\x9F\x98\x80\nint \xC3\xA9t\xC3\xA9 = 1;\nreturn;\n";
        Waiter waiter;
        SyntaxHighlighter highlighter(*languageByName("c"), waiter.notify());
        HighlightMap map;
        highlighter.setDocument(Rope(text));
        highlighter.setRange(0, text.size());
        QVERIFY(waiter.settle(highlighter, map));
        QCOMPARE(tokenOf(text, map, "\xE6\x97\xA5"), Token::Comment);
        QCOMPARE(tokenOf(text, map, "return"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "1;"), Token::Number);
    }

    void aNewDocumentDropsTheOldResults()
    {
        Waiter waiter;
        SyntaxHighlighter highlighter(*languageByName("c"), waiter.notify());
        HighlightMap map;
        highlighter.setDocument(Rope("int a;"));
        highlighter.setRange(0, 6);
        highlighter.setDocument(Rope("return 1;"));
        highlighter.setRange(0, 9);
        QVERIFY(waiter.settle(highlighter, map));
        QCOMPARE(tokenAt(map, 0), Token::Keyword);
        QCOMPARE(map.spans(), highlightFresh(*languageByName("c"), Rope("return 1;")));
    }

    void brokenCodeStillGetsColors()
    {
        const std::string text = "int main( {\n  return 1 +;\n  if (x\n}\n";
        Waiter waiter;
        SyntaxHighlighter highlighter(*languageByName("c"), waiter.notify());
        HighlightMap map;
        highlighter.setDocument(Rope(text));
        highlighter.setRange(0, text.size());
        QVERIFY(waiter.settle(highlighter, map));
        QCOMPARE(tokenOf(text, map, "return"), Token::Keyword);
        QCOMPARE(tokenOf(text, map, "1 +"), Token::Number);
    }

    void stoppingInTheMiddleOfABigParseIsQuick()
    {
        std::string big;
        for (int i = 0; i < 200000; ++i)
            big += "int value" + std::to_string(i) + " = " + std::to_string(i) + "; // note\n";
        QElapsedTimer timer;
        {
            Waiter waiter;
            SyntaxHighlighter highlighter(*languageByName("c"), waiter.notify());
            highlighter.setDocument(Rope(big));
            highlighter.setRange(0, 1000);
            QTest::qWait(20); // let the parse begin
            timer.start();
        }
        QVERIFY2(timer.elapsed() < 1500, qPrintable(QString::number(timer.elapsed())));
    }

    void theWorkerSleepsWhenThereIsNothingToDo()
    {
        Waiter waiter;
        SyntaxHighlighter highlighter(*languageByName("c"), waiter.notify());
        HighlightMap map;
        highlighter.setDocument(Rope("int a;"));
        highlighter.setRange(0, 6);
        QVERIFY(waiter.settle(highlighter, map));
        const uint64_t before = waiter.arrivals;
        QTest::qWait(300);
        QCOMPARE(waiter.arrivals, before); // no results from nowhere
    }
};

QTEST_APPLESS_MAIN(tst_Highlight)
#include "tst_Highlight.moc"
