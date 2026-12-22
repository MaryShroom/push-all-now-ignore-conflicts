#include "TextBuffer.h"

#include <QtTest>

#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

bool continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

std::string randomText(std::mt19937 &rng, size_t chars)
{
    static const char *const pieces[] = {"a", "b", "c", " ", "\n", "\xC3\xA9", "\xE6\x97\xA5",
                                         "\xF0\x9F\x98\x80"};
    std::string out;
    for (size_t i = 0; i < chars; ++i)
        out += pieces[rng() % std::size(pieces)];
    return out;
}

size_t snap(const std::string &s, size_t offset)
{
    while (offset > 0 && offset < s.size() && continuation(s[offset]))
        --offset;
    return offset;
}

// Types text one character at a time, like a keyboard.
void type(TextBuffer &buffer, std::string_view text)
{
    for (const char c : text)
        buffer.insert(buffer.size(), std::string_view(&c, 1));
}

} // namespace

class tst_TextBuffer : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { Rope::resetChunkSizes(); }

    void basicEditing()
    {
        TextBuffer buffer("hello world");
        buffer.insert(5, ",");
        buffer.erase(0, 1);
        buffer.replace(0, 4, "J");
        QCOMPARE(buffer.text(), std::string("J, world"));
        QCOMPARE(buffer.lineText(0), std::string("J, world"));
        QCOMPARE(buffer.lineCount(), size_t(1));
        buffer.insert(buffer.size(), "\nsecond");
        QCOMPARE(buffer.lineCount(), size_t(2));
        QCOMPARE(buffer.lineText(1), std::string("second"));
    }

    void rejectedEditsChangeNothing()
    {
        TextBuffer buffer("a\xC3\xA9z");
        type(buffer, "q");
        buffer.breakUndoCoalescing();
        const uint64_t revision = buffer.revision();
        QVERIFY_EXCEPTION_THROWN(buffer.insert(2, "x"), std::invalid_argument);
        QVERIFY_EXCEPTION_THROWN(buffer.erase(0, 999), std::out_of_range);
        QCOMPARE(buffer.text(), std::string("a\xC3\xA9zq"));
        QCOMPARE(buffer.revision(), revision);
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("a\xC3\xA9z")); // history was not touched
        QVERIFY(!buffer.canUndo());
    }

    void emptyEditsAreIgnored()
    {
        TextBuffer buffer("abc");
        buffer.insert(1, "");
        buffer.erase(1, 0);
        buffer.replace(0, 0, "");
        QVERIFY(!buffer.canUndo());
        QVERIFY(!buffer.isModified());
        QCOMPARE(buffer.revision(), uint64_t(0));
    }

    void undoAndRedo()
    {
        TextBuffer buffer("abc");
        buffer.insert(3, "def");
        buffer.breakUndoCoalescing();
        buffer.erase(0, 2);
        QCOMPARE(buffer.text(), std::string("cdef"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("abcdef"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("abc"));
        QVERIFY(!buffer.undo());
        QVERIFY(buffer.redo());
        QVERIFY(buffer.redo());
        QCOMPARE(buffer.text(), std::string("cdef"));
        QVERIFY(!buffer.redo());
    }

    void newEditClearsRedo()
    {
        TextBuffer buffer("x");
        buffer.insert(1, "y");
        buffer.breakUndoCoalescing();
        QVERIFY(buffer.undo());
        QVERIFY(buffer.canRedo());
        buffer.insert(1, "z");
        QVERIFY(!buffer.canRedo());
        QCOMPARE(buffer.text(), std::string("xz"));
    }

    void typingJoinsIntoOneStep()
    {
        TextBuffer buffer;
        type(buffer, "hello");
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string());
        QVERIFY(!buffer.canUndo());
        QVERIFY(buffer.redo());
        QCOMPARE(buffer.text(), std::string("hello"));
    }

    void breakingCoalescingStartsANewStep()
    {
        TextBuffer buffer;
        type(buffer, "ab");
        buffer.breakUndoCoalescing();
        type(buffer, "cd");
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("ab"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string());
    }

    void newlinesAndPastesAreTheirOwnSteps()
    {
        TextBuffer buffer;
        type(buffer, "ab");
        buffer.insert(buffer.size(), "\n"); // newline: own step
        type(buffer, "cd");                 // typing after a newline starts afresh
        buffer.insert(buffer.size(), "a pasted line"); // too long to be typing
        QCOMPARE(buffer.text(), std::string("ab\ncda pasted line"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("ab\ncd"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("ab\n"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("ab"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string());
    }

    void backspaceAndForwardDeleteCoalesce()
    {
        TextBuffer buffer("abcdefgh");
        buffer.erase(7, 1); // backspace from the end
        buffer.erase(6, 1);
        buffer.erase(5, 1);
        QCOMPARE(buffer.text(), std::string("abcde"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("abcdefgh"));

        buffer.breakUndoCoalescing();
        buffer.erase(2, 1); // forward delete
        buffer.erase(2, 1);
        buffer.erase(2, 1);
        QCOMPARE(buffer.text(), std::string("abfgh"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("abcdefgh"));
    }

    void backspaceOverMultibyteCharacters()
    {
        TextBuffer buffer("x\xE6\x97\xA5\xF0\x9F\x98\x80");
        buffer.erase(4, 4); // the emoji
        buffer.erase(1, 3); // then the 3-byte character
        QCOMPARE(buffer.text(), std::string("x"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("x\xE6\x97\xA5\xF0\x9F\x98\x80"));
    }

    void changeOfDirectionStartsANewStep()
    {
        TextBuffer buffer("abcdef");
        buffer.erase(5, 1);
        buffer.insert(5, "Z"); // delete then insert
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("abcde"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("abcdef"));
    }

    void typingInTwoPlacesIsTwoSteps()
    {
        TextBuffer buffer("....");
        buffer.insert(0, "a");
        buffer.insert(1, "b");
        buffer.insert(5, "c"); // not next to the last insertion
        QCOMPARE(buffer.text(), std::string("ab...."  ).insert(5, "c"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("ab...."));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("...."));
    }

    void groupsAreOneStep()
    {
        TextBuffer buffer("aaa bbb ccc");
        buffer.beginGroup();
        buffer.replace(0, 3, "X");
        buffer.beginGroup(); // nesting is fine
        buffer.replace(2, 3, "Y");
        buffer.endGroup();
        buffer.replace(4, 3, "Z");
        buffer.endGroup();
        QCOMPARE(buffer.text(), std::string("X Y Z"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("aaa bbb ccc"));
        QVERIFY(!buffer.canUndo());
        QVERIFY(buffer.redo());
        QCOMPARE(buffer.text(), std::string("X Y Z"));
    }

    void anEmptyGroupLeavesNoStep()
    {
        TextBuffer buffer("a");
        buffer.beginGroup();
        buffer.endGroup();
        QVERIFY(!buffer.canUndo());
    }

    void typingAfterAGroupDoesNotJoinIt()
    {
        TextBuffer buffer("a");
        buffer.beginGroup();
        buffer.insert(1, "b");
        buffer.endGroup();
        buffer.insert(2, "c");
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("ab"));
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("a"));
    }

    void groupMisuseThrows()
    {
        TextBuffer buffer("a");
        QVERIFY_EXCEPTION_THROWN(buffer.endGroup(), std::logic_error);
        buffer.beginGroup();
        QVERIFY_EXCEPTION_THROWN(buffer.undo(), std::logic_error);
        QVERIFY_EXCEPTION_THROWN(buffer.reset("x"), std::logic_error);
        buffer.endGroup();
    }

    void modifiedFlagTracksTheSavedText()
    {
        TextBuffer buffer("abc");
        QVERIFY(!buffer.isModified());
        buffer.insert(3, "d");
        QVERIFY(buffer.isModified());
        QVERIFY(buffer.undo());
        QVERIFY(!buffer.isModified()); // back to the loaded text
        QVERIFY(buffer.redo());
        QVERIFY(buffer.isModified());

        buffer.markSaved();
        QVERIFY(!buffer.isModified());
        type(buffer, "e"); // typing after a save must not join the saved step
        QVERIFY(buffer.isModified());
        QVERIFY(buffer.undo());
        QVERIFY(!buffer.isModified());
        QCOMPARE(buffer.text(), std::string("abcd"));
        QVERIFY(buffer.undo()); // past the saved text
        QVERIFY(buffer.isModified());
        QVERIFY(buffer.redo());
        QVERIFY(!buffer.isModified());
    }

    void typingRightAfterASaveIsNotPartOfTheSavedStep()
    {
        TextBuffer buffer;
        type(buffer, "abc");
        buffer.markSaved(); // no undo or redo in between to close the step
        QVERIFY(!buffer.isModified());
        type(buffer, "d");
        QVERIFY(buffer.isModified());
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.text(), std::string("abc")); // only the new typing is undone
        QVERIFY(!buffer.isModified());
    }

    void savedTextThatIsNoLongerReachableStaysModified()
    {
        TextBuffer buffer("abc");
        buffer.insert(3, "d");
        buffer.markSaved(); // saved "abcd"
        buffer.breakUndoCoalescing();
        QVERIFY(buffer.undo());
        buffer.insert(3, "d"); // same text again, but through a new step
        QCOMPARE(buffer.text(), std::string("abcd"));
        // The saved step is gone, so we cannot prove the text is the saved text.
        QVERIFY(buffer.isModified());
    }

    void resetAndClearHistory()
    {
        TextBuffer buffer("old");
        buffer.insert(3, "x");
        buffer.reset("new text");
        QCOMPARE(buffer.text(), std::string("new text"));
        QVERIFY(!buffer.canUndo());
        QVERIFY(!buffer.isModified());

        buffer.insert(0, "q");
        buffer.clearHistory();
        QVERIFY(!buffer.canUndo());
        QVERIFY(buffer.isModified()); // cleared while modified: still differs from the file
        buffer.markSaved();
        QVERIFY(!buffer.isModified());
    }

    void observersSeeEveryChangeAndCanMirrorTheBuffer()
    {
        TextBuffer buffer("hello");
        std::string mirror = buffer.text();
        std::vector<TextChange> seen;
        int notifications = 0;
        const int id = buffer.addObserver([&](const TextChange &change) {
            ++notifications;
            seen.push_back(change);
            // Replaying the change on a copy must give the buffer's text.
            mirror.replace(change.offset, change.oldLength,
                           buffer.text(change.offset, change.newLength));
            QCOMPARE(mirror, buffer.text());
        });

        buffer.insert(5, " world");
        buffer.replace(0, 1, "J");
        buffer.beginGroup();
        buffer.erase(1, 1);
        buffer.insert(0, ">>");
        buffer.endGroup();
        QCOMPARE(notifications, 4);
        QCOMPARE(seen[0].offset, size_t(5));
        QCOMPARE(seen[0].oldLength, size_t(0));
        QCOMPARE(seen[0].newLength, size_t(6));

        QVERIFY(buffer.undo()); // two edits in the step: two notifications
        QCOMPARE(notifications, 6);
        QVERIFY(buffer.redo());
        QCOMPARE(notifications, 8);

        buffer.removeObserver(id);
        buffer.insert(0, "!");
        QCOMPARE(notifications, 8);
    }

    void observersCannotEditTheBuffer()
    {
        TextBuffer buffer("a");
        bool threw = false;
        buffer.addObserver([&](const TextChange &) {
            try {
                buffer.insert(0, "x");
            } catch (const std::logic_error &) {
                threw = true;
            }
        });
        buffer.insert(1, "b");
        QVERIFY(threw);
        QCOMPARE(buffer.text(), std::string("ab"));
    }

    void revisionCountsEveryChange()
    {
        TextBuffer buffer("a");
        const uint64_t start = buffer.revision();
        buffer.insert(1, "b");
        QCOMPARE(buffer.revision(), start + 1);
        QVERIFY(buffer.undo());
        QCOMPARE(buffer.revision(), start + 2);
        QVERIFY(buffer.redo());
        QCOMPARE(buffer.revision(), start + 3);
    }

    void snapshotsDoNotChange()
    {
        TextBuffer buffer("one\ntwo");
        const Rope snapshot = buffer.snapshot();
        buffer.insert(0, "zero\n");
        QVERIFY(buffer.undo());
        buffer.erase(0, buffer.size());
        QCOMPARE(snapshot.toString(), std::string("one\ntwo"));
        QCOMPARE(snapshot.lineCount(), size_t(2));
    }

    // With a break after every edit, each edit is exactly one undo step, so the
    // history must walk back through every earlier text in order.
    void fuzzUndoRedoAgainstSavedTexts()
    {
        Rope::setChunkSizesForTesting(6, 12);
        for (unsigned seed = 1; seed <= 40; ++seed) {
            std::mt19937 rng(seed);
            std::string reference = randomText(rng, rng() % 30);
            TextBuffer buffer(reference);
            std::vector<std::string> past; // texts before each undoable step
            std::vector<std::string> future;

            for (int step = 0; step < 400; ++step) {
                const unsigned action = rng() % 10;
                const QString where = QStringLiteral("seed %1 step %2").arg(seed).arg(step);
                if (action < 6) {
                    const size_t offset = snap(reference, rng() % (reference.size() + 1));
                    size_t length = 0;
                    if (rng() % 2 && !reference.empty())
                        length = snap(reference, std::min(reference.size(), offset + rng() % 10)) - offset;
                    const std::string text = rng() % 3 ? randomText(rng, rng() % 8) : std::string();
                    if (length == 0 && text.empty())
                        continue;
                    past.push_back(reference);
                    future.clear();
                    buffer.replace(offset, length, text);
                    reference.replace(offset, length, text);
                    buffer.breakUndoCoalescing();
                } else if (action < 8) {
                    const bool did = buffer.undo();
                    QVERIFY2(did == !past.empty(), qPrintable(where));
                    if (did) {
                        future.push_back(reference);
                        reference = past.back();
                        past.pop_back();
                    }
                } else {
                    const bool did = buffer.redo();
                    QVERIFY2(did == !future.empty(), qPrintable(where));
                    if (did) {
                        past.push_back(reference);
                        reference = future.back();
                        future.pop_back();
                    }
                }
                QVERIFY2(buffer.text() == reference, qPrintable(where));
                QVERIFY2(buffer.rope().checkInvariants(), qPrintable(where));
                QVERIFY2(buffer.canUndo() == !past.empty(), qPrintable(where));
                QVERIFY2(buffer.canRedo() == !future.empty(), qPrintable(where));
                // Modified means different from the text the buffer started with.
                if (past.empty())
                    QVERIFY2(!buffer.isModified(), qPrintable(where));
            }
        }
    }

    // Whatever the grouping, undoing everything gives back the start and redoing
    // everything gives back the end.
    void fuzzFullUndoThenFullRedoWithCoalescing()
    {
        Rope::setChunkSizesForTesting(6, 12);
        for (unsigned seed = 1; seed <= 60; ++seed) {
            std::mt19937 rng(seed);
            const std::string start = randomText(rng, rng() % 40);
            std::string reference = start;
            TextBuffer buffer(start);

            for (int step = 0; step < 300; ++step) {
                const unsigned action = rng() % 12;
                if (action < 4) { // type a character at the end of the last edit
                    const size_t offset = snap(reference, rng() % (reference.size() + 1));
                    const std::string c = randomText(rng, 1);
                    buffer.insert(offset, c);
                    reference.insert(offset, c);
                } else if (action < 7 && !reference.empty()) { // delete a character
                    const size_t offset = snap(reference, rng() % reference.size());
                    size_t end = offset + 1;
                    while (end < reference.size() && continuation(reference[end]))
                        ++end;
                    buffer.erase(offset, end - offset);
                    reference.erase(offset, end - offset);
                } else if (action == 7) {
                    buffer.breakUndoCoalescing();
                } else if (action == 8) {
                    buffer.beginGroup();
                    const size_t offset = snap(reference, rng() % (reference.size() + 1));
                    const std::string t = randomText(rng, 3);
                    buffer.insert(offset, t);
                    reference.insert(offset, t);
                    buffer.endGroup();
                } else if (action == 9) {
                    buffer.markSaved();
                }
                QVERIFY2(buffer.text() == reference, qPrintable(QString::number(seed)));
            }

            const std::string end = reference;
            while (buffer.undo()) {
                QVERIFY(buffer.rope().checkInvariants());
            }
            QCOMPARE(buffer.text(), start);
            while (buffer.redo()) {
            }
            QCOMPARE(buffer.text(), end);
        }
    }

    void largeDocumentIsFastEnoughForTyping()
    {
        std::string big;
        for (int i = 0; i < 200000; ++i)
            big += "let value = compute(i) + 1;\n"; // about 5 MB
        TextBuffer buffer(big);
        QCOMPARE(buffer.lineCount(), size_t(200001));

        QElapsedTimer timer;
        timer.start();
        const size_t middle = buffer.rope().lineStart(100000);
        for (int i = 0; i < 20000; ++i)
            buffer.insert(middle + size_t(i), "x");
        const qint64 typing = timer.elapsed();
        QVERIFY2(typing < 2000, qPrintable(QString::number(typing)));
        QCOMPARE(buffer.rope().lineStart(100000), middle);
        QVERIFY(buffer.rope().checkInvariants());
    }
};

QTEST_APPLESS_MAIN(tst_TextBuffer)
#include "tst_TextBuffer.moc"
