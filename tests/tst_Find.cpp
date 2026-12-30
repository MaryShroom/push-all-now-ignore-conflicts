#include "EditView.h"
#include "FindBar.h"

#include <QApplication>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtTest>

namespace {
Editor::FindOptions opts(bool matchCase = false, bool word = false, bool regex = false)
{
    return {matchCase, word, regex};
}

void settled(EditView &view)
{
    QTRY_VERIFY(!view.findStatus().searching);
}
} // namespace

class tst_Find : public QObject
{
    Q_OBJECT

    static std::unique_ptr<EditView> make(const QString &text)
    {
        auto view = std::make_unique<EditView>();
        view->resize(600, 300);
        view->setPlainText(text);
        view->show();
        view->setFocus();
        return view;
    }

private slots:
    void countsMatchesOffTheUiThread()
    {
        auto v = make("one two one two one");
        v->setFindQuery("one", opts());
        QTRY_COMPARE(v->findStatus().total, size_t(3));
        QVERIFY(v->findStatus().hasQuery);
        QVERIFY(v->findStatus().valid);
        v->setFindQuery("", opts());
        QCOMPARE(v->findStatus().total, size_t(0));
        QVERIFY(!v->findStatus().hasQuery);
    }

    void findNextSelectsAndGoesRound()
    {
        auto v = make("one two one two");
        v->setFindQuery("two", opts());
        settled(*v);
        QVERIFY(v->findNext());
        QCOMPARE(v->selectedText(), QString("two"));
        QCOMPARE(v->selectionStart(), size_t(4));
        QCOMPARE(v->findStatus().current, 1);
        QVERIFY(v->findNext());
        QCOMPARE(v->selectionStart(), size_t(12));
        QCOMPARE(v->findStatus().current, 2);
        QVERIFY(v->findNext()); // round
        QCOMPARE(v->selectionStart(), size_t(4));
        QVERIFY(v->findPrevious()); // back round
        QCOMPARE(v->selectionStart(), size_t(12));
        QVERIFY(v->findPrevious());
        QCOMPARE(v->selectionStart(), size_t(4));
    }

    void includeCurrentKeepsTheSelectedMatch()
    {
        auto v = make("foo foobar foo");
        v->setFindQuery("foo", opts());
        settled(*v);
        QVERIFY(v->findNext(true));
        QCOMPARE(v->selectionStart(), size_t(0));
        QVERIFY(v->findNext(true)); // still the same match
        QCOMPARE(v->selectionStart(), size_t(0));
        QVERIFY(v->findNext(false));
        QCOMPARE(v->selectionStart(), size_t(4));
    }

    void findWorksBeforeTheCountIsReady()
    {
        // The list of matches is cleared at once by an edit; Next must not use it
        // or wait for it.
        auto v = make("a a a");
        v->setFindQuery("a", opts());
        settled(*v);
        v->setCursorPosition({0, 5});
        QTest::keyClicks(v.get(), "a "); // text is now "a a aa "
        QVERIFY(v->findStatus().searching || v->findStatus().total > 0);
        v->setCursorPosition({0, 0});
        QVERIFY(v->findNext());
        QCOMPARE(v->selectionStart(), size_t(0));
        QVERIFY(v->findNext());
        QCOMPARE(v->selectionStart(), size_t(2));
    }

    void countFollowsEdits()
    {
        auto v = make("ab ab");
        v->setFindQuery("ab", opts());
        QTRY_COMPARE(v->findStatus().total, size_t(2));
        v->setCursorPosition({0, 5});
        QTest::keyClicks(v.get(), " ab");
        QTRY_COMPARE(v->findStatus().total, size_t(3));
        v->undo();
        QTRY_COMPARE(v->findStatus().total, size_t(2));
    }

    void invalidRegexReports()
    {
        auto v = make("abc");
        v->setFindQuery("(", opts(false, false, true));
        const auto st = v->findStatus();
        QVERIFY(!st.valid);
        QVERIFY(!st.error.isEmpty());
        QVERIFY(!v->findNext());
        QVERIFY(!st.searching);
    }

    void noMatchIsNotAnError()
    {
        auto v = make("abc");
        v->setFindQuery("zzz", opts());
        QTRY_VERIFY(!v->findStatus().searching);
        QVERIFY(v->findStatus().valid);
        QCOMPARE(v->findStatus().total, size_t(0));
        QVERIFY(!v->findNext());
        QVERIFY(!v->findPrevious());
    }

    void revealsTheMatch()
    {
        QString text;
        for (int i = 0; i < 1000; ++i)
            text += QString("line %1\n").arg(i);
        auto v = make(text);
        v->setFindQuery("line 800", opts());
        settled(*v);
        QCOMPARE(v->verticalScrollBar()->value(), 0);
        QVERIFY(v->findNext());
        QVERIFY(v->verticalScrollBar()->value() > 0);
        QCOMPARE(v->cursorPosition().line, 800);
    }

    void matchesAreDrawn()
    {
        auto v = make("xx aa xx aa");
        v->setCursorPosition({0, 11}); // the caret is not over the cells looked at
        v->setFindQuery("aa", opts());
        settled(*v);
        QCoreApplication::processEvents();
        const QImage img = v->viewport()->grab().toImage();
        // The top-left corner of a cell is background: the same colour anywhere
        // there is no match, and different where there is one.
        auto corner = [&](int column) {
            const QPoint p = v->pointForCell(0, size_t(column)) + QPoint(1, 1);
            return img.pixelColor(p);
        };
        const QColor plain = corner(0);
        QCOMPARE(corner(1), plain);
        QCOMPARE(corner(2), plain); // the space before the match
        QVERIFY(corner(3) != plain);
        QVERIFY(corner(4) != plain);
        QCOMPARE(corner(5), plain);
        QVERIFY(corner(9) != plain);

        // The match that is selected is drawn another way than the others.
        QVERIFY(v->findNext());
        QCoreApplication::processEvents();
        const QImage img2 = v->viewport()->grab().toImage();
        // (the selection tint also covers it, so only check the other match did not change)
        QCOMPARE(img2.pixelColor(v->pointForCell(0, 9) + QPoint(1, 1)), corner(9));
    }

    void clearingTheQueryRemovesMarks()
    {
        auto v = make("aa");
        v->setCursorPosition({0, 2});
        v->setFindQuery("aa", opts());
        settled(*v);
        QCoreApplication::processEvents();
        const QPoint p = v->pointForCell(0, 0) + QPoint(1, 1);
        const QColor marked = v->viewport()->grab().toImage().pixelColor(p);
        v->setFindQuery("", opts());
        QCoreApplication::processEvents();
        QVERIFY(v->viewport()->grab().toImage().pixelColor(p) != marked);
    }

    void replaceCurrentReplacesOnlyAMatchSelection()
    {
        auto v = make("cat dog cat");
        v->setFindQuery("cat", opts());
        settled(*v);
        // Nothing selected: Replace selects the first match, it does not replace.
        QVERIFY(v->replaceCurrent("bird"));
        QCOMPARE(v->toPlainText(), QString("cat dog cat"));
        QCOMPARE(v->selectedText(), QString("cat"));
        // Now it is a match: replaced, and the next one is selected.
        QVERIFY(v->replaceCurrent("bird"));
        QCOMPARE(v->toPlainText(), QString("bird dog cat"));
        QCOMPARE(v->selectedText(), QString("cat"));
        QCOMPARE(v->selectionStart(), size_t(9));
        QVERIFY(v->replaceCurrent("bird"));
        QCOMPARE(v->toPlainText(), QString("bird dog bird"));
        QVERIFY(!v->hasSelection()); // nothing left to select
    }

    void replaceCurrentIgnoresASelectionThatIsNotAMatch()
    {
        auto v = make("cat concat");
        v->setFindQuery("cat", opts(false, true)); // whole word
        settled(*v);
        v->select(7, 10); // the "cat" inside "concat"
        QVERIFY(v->replaceCurrent("X"));
        QCOMPARE(v->toPlainText(), QString("cat concat"));
        QCOMPARE(v->selectionStart(), size_t(0)); // went to a real match
    }

    void replaceCurrentIgnoresAPartOfAMatch()
    {
        auto v = make("cat dog");
        v->setFindQuery("cat", opts());
        settled(*v);
        v->select(0, 2); // "ca": starts like the match but is not all of it
        QVERIFY(v->replaceCurrent("X"));
        QCOMPARE(v->toPlainText(), QString("cat dog"));
        QCOMPARE(v->selectedText(), QString("cat"));
        QCOMPARE(v->findStatus().current, 1);
    }

    void currentNumberNeedsTheWholeMatchSelected()
    {
        auto v = make("cat cat");
        v->setFindQuery("cat", opts());
        settled(*v);
        v->select(0, 2);
        QCOMPARE(v->findStatus().current, 0);
        v->select(0, 3);
        QCOMPARE(v->findStatus().current, 1);
        v->select(4, 7);
        QCOMPARE(v->findStatus().current, 2);
    }

    void nextAfterAnEditDoesNotUseTheOldMatchList()
    {
        auto v = make("xx a");
        v->setFindQuery("a", opts());
        settled(*v);
        v->setCursorPosition({0, 0});
        QTest::keyClicks(v.get(), "yyy "); // "yyy xx a": the match moved from 3 to 7
        QVERIFY(v->findNext());
        QCOMPARE(v->selectedText(), QString("a"));
        QCOMPARE(v->selectionStart(), size_t(7));
        v->setCursorPosition({0, 8});
        QVERIFY(v->findPrevious());
        QCOMPARE(v->selectionStart(), size_t(7));
    }

    void marksAreNotDrawnAtOldPlacesAfterAnEdit()
    {
        auto v = make("xx aa");
        v->setCursorPosition({0, 5});
        v->setFindQuery("aa", opts());
        settled(*v);
        QCoreApplication::processEvents();
        auto corner = [&](int column) {
            const QPoint p = v->pointForCell(0, size_t(column)) + QPoint(1, 1);
            return v->viewport()->grab().toImage().pixelColor(p);
        };
        const QColor plain = corner(0);
        QVERIFY(corner(3) != plain); // marked
        v->setCursorPosition({0, 0});
        QTest::keyClicks(v.get(), "yyyy "); // "yyyy xx aa": nothing is at columns 3-4 any more
        // drawn at once, before the new count is in
        QCOMPARE(corner(3), plain);
        QCOMPARE(corner(4), plain);
    }

    void anOldSearchResultIsNotKeptForAPatternThatIsNoLongerSearched()
    {
        QString text;
        for (int i = 0; i < 100000; ++i)
            text += QString("row %1 value\n").arg(i);
        auto v = make(text);
        v->setFindQuery("row", opts()); // the answer is on its way...
        v->setFindQuery("(", opts(false, false, true)); // ...but this is not a pattern
        QTest::qWait(400);
        QCOMPARE(v->findStatus().total, size_t(0));
        QVERIFY(!v->findStatus().valid);

        v->setFindQuery("row", opts());
        v->setFindQuery("", opts()); // cleared
        QTest::qWait(400);
        QCOMPARE(v->findStatus().total, size_t(0));
        QVERIFY(!v->findStatus().hasQuery);
    }

    void anOldSearchResultIsNotShownForANewPattern()
    {
        QString text;
        for (int i = 0; i < 100000; ++i)
            text += QString("row %1 value\n").arg(i);
        auto v = make(text);
        bool wrong = false;
        connect(v.get(), &EditView::findStatusChanged, v.get(), [&] {
            const auto st = v->findStatus();
            // A finished count must belong to the pattern now set ("zzzz": none).
            if (!st.searching && st.total != 0)
                wrong = true;
        });
        v->setFindQuery("row", opts()); // slow: a hundred thousand matches
        v->setFindQuery("zzzz", opts());
        QTRY_VERIFY(!v->findStatus().searching);
        QTest::qWait(200); // let a late answer for "row" arrive, if it is going to
        QVERIFY(!wrong);
        QCOMPARE(v->findStatus().total, size_t(0));
    }

    void replaceCurrentUsesGroupsAndIsOneUndo()
    {
        auto v = make("john smith");
        v->setFindQuery("(\\w+) (\\w+)", opts(true, false, true));
        settled(*v);
        QVERIFY(v->findNext(true));
        QVERIFY(v->replaceCurrent("\\2 \\1"));
        QCOMPARE(v->toPlainText(), QString("smith john"));
        v->undo();
        QCOMPARE(v->toPlainText(), QString("john smith"));
    }

    void replaceAllIsOneUndoStep()
    {
        auto v = make("a b a b a");
        v->setFindQuery("a", opts(true));
        settled(*v);
        QSignalSpy done(v.get(), &EditView::replaceFinished);
        v->replaceAll("xyz");
        QVERIFY(done.wait(5000));
        QCOMPARE(done.first().first().toInt(), 3);
        QCOMPARE(v->toPlainText(), QString("xyz b xyz b xyz"));
        QVERIFY(v->isModified());
        v->undo();
        QCOMPARE(v->toPlainText(), QString("a b a b a"));
        v->undo(); // nothing more to undo
        QCOMPARE(v->toPlainText(), QString("a b a b a"));
        v->redo();
        QCOMPARE(v->toPlainText(), QString("xyz b xyz b xyz"));
        // the marks follow the new text
        QTRY_COMPARE(v->findStatus().total, size_t(0));
    }

    void replaceAllWithRegexGroups()
    {
        auto v = make("2024-12-29\n2025-01-02");
        v->setFindQuery("(\\d+)-(\\d+)-(\\d+)", opts(true, false, true));
        settled(*v);
        QSignalSpy done(v.get(), &EditView::replaceFinished);
        v->replaceAll("$3/$2/$1");
        QVERIFY(done.wait(5000));
        QCOMPARE(done.first().first().toInt(), 2);
        QCOMPARE(v->toPlainText(), QString("29/12/2024\n02/01/2025"));
    }

    void replaceAllWithNothingToReplace()
    {
        auto v = make("abc");
        v->setFindQuery("zzz", opts());
        settled(*v);
        QSignalSpy done(v.get(), &EditView::replaceFinished);
        v->replaceAll("x");
        QVERIFY(done.wait(5000));
        QCOMPARE(done.first().first().toInt(), 0);
        QVERIFY(!v->isModified());
    }

    void replaceAllRefusedWhenReadOnlyOrInvalid()
    {
        auto v = make("abc");
        v->setFindQuery("a", opts());
        settled(*v);
        v->setReadOnly(true);
        QSignalSpy done(v.get(), &EditView::replaceFinished);
        v->replaceAll("x");
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.first().first().toInt(), -1);
        QCOMPARE(v->toPlainText(), QString("abc"));
        QVERIFY(!v->replaceCurrent("x"));

        v->setReadOnly(false);
        v->setFindQuery("(", opts(false, false, true));
        v->replaceAll("x");
        QCOMPARE(done.count(), 2);
        QCOMPARE(done.last().first().toInt(), -1);
    }

    void replaceAllIsDroppedWhenTheTextChangedMeanwhile()
    {
        auto v = make("a a a");
        v->setFindQuery("a", opts());
        settled(*v);
        QSignalSpy done(v.get(), &EditView::replaceFinished);
        v->replaceAll("b");
        // The result is delivered from the event loop; edit before it gets there.
        v->setCursorPosition({0, 5});
        QTest::keyClicks(v.get(), "!");
        QVERIFY(done.wait(5000));
        QCOMPARE(done.first().first().toInt(), -1);
        QCOMPARE(v->toPlainText(), QString("a a a!"));
    }

    void secondReplaceAllWhileRunningIsRefused()
    {
        auto v = make("a a a");
        v->setFindQuery("a", opts());
        settled(*v);
        QSignalSpy done(v.get(), &EditView::replaceFinished);
        v->replaceAll("b");
        v->replaceAll("c");
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.first().first().toInt(), -1);
        QVERIFY(done.wait(5000));
        QCOMPARE(v->toPlainText(), QString("b b b"));
    }

    void replacementCanMakeNewLines()
    {
        auto v = make("a,b,c");
        v->setFindQuery(",", opts());
        settled(*v);
        QSignalSpy done(v.get(), &EditView::replaceFinished);
        v->replaceAll("\n");
        QVERIFY(done.wait(5000));
        QCOMPARE(v->toPlainText(), QString("a\nb\nc"));
        QCOMPARE(v->session().buffer().lineCount(), size_t(3));
    }

    void huge()
    {
        QString text;
        text.reserve(6 * 1000 * 1000);
        for (int i = 0; i < 200000; ++i)
            text += QString("row %1 value\n").arg(i);
        auto v = make(text);
        v->setFindQuery("value", opts());
        QTRY_COMPARE_WITH_TIMEOUT(v->findStatus().total, size_t(100000), 10000);
        QVERIFY(v->findStatus().limited);
        QVERIFY(v->findNext());
        QCOMPARE(v->cursorPosition().line, 0);
    }
};

// ---- the bar ------------------------------------------------------------------

class tst_FindBar : public QObject
{
    Q_OBJECT

    struct Fixture {
        QWidget window;
        Editor *editor = nullptr;
        FindBar *bar = nullptr;
        QLineEdit *pattern = nullptr;
        QLineEdit *replacement = nullptr;
        QLabel *status = nullptr;
    };

    static std::unique_ptr<Fixture> make(const QString &text)
    {
        QSettings("PANIC", "panic").remove("find"); // each test starts with the default options
        auto f = std::make_unique<Fixture>();
        auto *layout = new QVBoxLayout(&f->window);
        f->editor = createEditor();
        f->editor->setText(text);
        f->bar = new FindBar;
        layout->addWidget(f->editor->widget(), 1);
        layout->addWidget(f->bar);
        f->window.resize(700, 400);
        f->window.show();
        f->bar->setEditor(f->editor);
        f->pattern = f->bar->findChild<QLineEdit *>("findPattern");
        f->replacement = f->bar->findChild<QLineEdit *>("findReplacement");
        f->status = f->bar->findChild<QLabel *>("findStatus");
        return f;
    }
    static void click(FindBar *bar, const char *name)
    {
        auto *button = bar->findChild<QAbstractButton *>(name);
        QVERIFY2(button, name);
        button->click();
    }

private slots:
    void initTestCase()
    {
        // The bar remembers its options in the settings: not the real ones.
        QVERIFY(m_config.isValid());
        qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
    }

    void startsHidden()
    {
        auto f = make("abc");
        QVERIFY(f->bar->isHidden());
        QVERIFY(!f->bar->replaceRowVisible());
    }

    void findShowsTheBarAndFocusesIt()
    {
        auto f = make("abc");
        f->bar->openFind();
        QVERIFY(!f->bar->isHidden());
        QVERIFY(!f->bar->replaceRowVisible());
        QTRY_VERIFY(f->pattern->hasFocus());
    }

    void replaceShowsTheReplaceRow()
    {
        auto f = make("abc");
        f->bar->openReplace();
        QVERIFY(f->bar->replaceRowVisible());
        f->bar->openFind(); // Ctrl+F again: back to find only
        QVERIFY(!f->bar->replaceRowVisible());
    }

    void seedFillsThePattern()
    {
        auto f = make("abc abc");
        f->bar->openFind("abc");
        QCOMPARE(f->pattern->text(), QString("abc"));
        QTRY_COMPARE(f->editor->findStatus().total, size_t(2));
        // a multi-line selection is not used
        f->bar->openFind("a\nb");
        QCOMPARE(f->pattern->text(), QString("abc"));
    }

    void typingMarksSelectsAndCounts()
    {
        auto f = make("one two one two one");
        f->bar->openFind();
        QTest::keyClicks(f->pattern, "one");
        QTRY_COMPARE(f->status->text(), QString("1 of 3"));
        QCOMPARE(f->editor->selectedText(), QString("one"));
        QTest::keyClicks(f->pattern, " two");
        QTRY_COMPARE(f->status->text(), QString("1 of 2"));
    }

    void showMatchSelectsTheMatchAtTheCaretWithTheGivenOptions()
    {
        auto f = make("Foo foo FOO\nfoo");
        f->editor->setCursorPosition({0, 4});
        f->bar->showMatch("foo", Editor::FindOptions{true, false, false}); // match case
        QVERIFY(f->bar->isVisible());
        QCOMPARE(f->pattern->text(), QString("foo"));
        QTRY_COMPARE(f->status->text(), QString("1 of 2"));
        QCOMPARE(f->editor->selectedText(), QString("foo"));
        QCOMPARE(f->editor->cursorPosition().column, 7); // the selection ends after the match at column 4
        QVERIFY(f->bar->options().matchCase);
        QVERIFY(!f->bar->options().regex);
        QTRY_VERIFY(!f->pattern->hasFocus());
    }

    void enterGoesToNextAndShiftEnterToPrevious()
    {
        auto f = make("a a a");
        f->bar->openFind();
        QTest::keyClicks(f->pattern, "a");
        QTRY_COMPARE(f->status->text(), QString("1 of 3"));
        QTest::keyClick(f->pattern, Qt::Key_Return);
        QTRY_COMPARE(f->status->text(), QString("2 of 3"));
        QTest::keyClick(f->pattern, Qt::Key_Return);
        QTRY_COMPARE(f->status->text(), QString("3 of 3"));
        QTest::keyClick(f->pattern, Qt::Key_Return);
        QTRY_COMPARE(f->status->text(), QString("1 of 3"));
        QTest::keyClick(f->pattern, Qt::Key_Return, Qt::ShiftModifier);
        QTRY_COMPARE(f->status->text(), QString("3 of 3"));
    }

    void noMatchShowsIt()
    {
        auto f = make("abc");
        f->bar->openFind();
        QTest::keyClicks(f->pattern, "zzz");
        QTRY_COMPARE(f->status->text(), QString("No matches"));
    }

    void invalidRegexShowsIt()
    {
        auto f = make("abc");
        f->bar->openFind();
        click(f->bar, "findRegex");
        QTest::keyClicks(f->pattern, "(");
        QTRY_COMPARE(f->status->text(), QString("Invalid pattern"));
        QVERIFY(!f->status->toolTip().isEmpty());
        QTest::keyClicks(f->pattern, "a)"); // now "(a)"
        QTRY_COMPARE(f->status->text(), QString("1 of 1"));
        QVERIFY(f->status->toolTip().isEmpty());
    }

    void optionsApplyAtOnce()
    {
        auto f = make("Cat cat CAT");
        f->bar->openFind();
        QTest::keyClicks(f->pattern, "cat");
        QTRY_COMPARE(f->status->text(), QString("1 of 3"));
        click(f->bar, "findCase");
        QTRY_COMPARE(f->status->text(), QString("1 of 1"));
        QVERIFY(f->bar->options().matchCase);
        click(f->bar, "findCase");
        QTRY_COMPARE(f->status->text(), QString("2 of 3")); // the selected match stays
    }

    void wholeWordOption()
    {
        auto f = make("cat concat cat");
        f->bar->openFind();
        QTest::keyClicks(f->pattern, "cat");
        QTRY_COMPARE(f->status->text(), QString("1 of 3"));
        click(f->bar, "findWord");
        QTRY_COMPARE(f->status->text(), QString("1 of 2"));
    }

    void escapeClosesClearsAndReturnsFocus()
    {
        auto f = make("a a");
        f->editor->widget()->setFocus();
        f->bar->openFind();
        QTest::keyClicks(f->pattern, "a");
        QTRY_COMPARE(f->editor->findStatus().total, size_t(2));
        QSignalSpy closed(f->bar, &FindBar::closed);
        QTest::keyClick(f->pattern, Qt::Key_Escape);
        QVERIFY(f->bar->isHidden());
        QCOMPARE(closed.count(), 1);
        QVERIFY(!f->editor->findStatus().hasQuery);
        QTRY_VERIFY(f->editor->widget()->hasFocus());
    }

    void f3WorksWithTheBarClosed()
    {
        auto f = make("one two one");
        f->bar->openFind();
        QTest::keyClicks(f->pattern, "one");
        QTRY_COMPARE(f->status->text(), QString("1 of 2"));
        f->bar->closeBar();
        QVERIFY(f->bar->isHidden());
        f->bar->findNext();
        QCOMPARE(f->editor->selectedText(), QString("one"));
        QCOMPARE(f->editor->cursorPosition().column, 11); // the second one: the first was selected
        f->bar->findPrevious();
        QCOMPARE(f->editor->cursorPosition().column, 3);
    }

    void f3WithNoPatternOpensTheBar()
    {
        auto f = make("abc");
        QVERIFY(f->pattern->text().isEmpty());
        f->bar->findNext();
        QVERIFY(!f->bar->isHidden());
    }

    void replaceButtonsWork()
    {
        auto f = make("x y x y x");
        f->bar->openReplace();
        QTest::keyClicks(f->pattern, "x");
        QTest::keyClicks(f->replacement, "zz");
        QTRY_COMPARE(f->status->text(), QString("1 of 3"));
        click(f->bar, "replaceOne");
        QCOMPARE(f->editor->text(), QString("zz y x y x"));
        QTRY_COMPARE(f->status->text(), QString("1 of 2"));
        click(f->bar, "replaceAll");
        QTRY_COMPARE(f->editor->text(), QString("zz y zz y zz"));
        QTRY_COMPARE(f->status->text(), QString("Replaced 2 matches"));
        // the notice goes with the next change
        QTest::keyClicks(f->pattern, "q");
        QTRY_VERIFY(f->status->text() != "Replaced 2 matches");
    }

    void enterInReplaceFieldReplacesOne()
    {
        auto f = make("a a");
        f->bar->openReplace();
        QTest::keyClicks(f->pattern, "a");
        QTest::keyClicks(f->replacement, "b");
        QTRY_COMPARE(f->status->text(), QString("1 of 2"));
        QTest::keyClick(f->replacement, Qt::Key_Return);
        QCOMPARE(f->editor->text(), QString("b a"));
    }

    void replaceAllWithOneMatchSaysSo()
    {
        auto f = make("only one");
        f->bar->openReplace();
        QTest::keyClicks(f->pattern, "one");
        QTest::keyClicks(f->replacement, "two");
        QTRY_COMPARE(f->status->text(), QString("1 of 1"));
        click(f->bar, "replaceAll");
        QTRY_COMPARE(f->status->text(), QString("Replaced 1 match"));
    }

    void readOnlyEditorCannotReplace()
    {
        auto f = make("a a");
        f->editor->setReadOnly(true);
        f->bar->openReplace();
        QTest::keyClicks(f->pattern, "a");
        QTRY_COMPARE(f->status->text(), QString("1 of 2"));
        QVERIFY(!f->bar->findChild<QAbstractButton *>("replaceAll")->isEnabled());
        QVERIFY(!f->bar->findChild<QAbstractButton *>("replaceOne")->isEnabled());
    }

    void switchingEditorsMovesTheSearch()
    {
        auto f = make("one one");
        std::unique_ptr<Editor> other(createEditor());
        other->setText("one one one");
        other->widget()->resize(300, 200);
        other->widget()->show();
        f->bar->openFind();
        QTest::keyClicks(f->pattern, "one");
        QTRY_COMPARE(f->status->text(), QString("1 of 2"));
        f->bar->setEditor(other.get());
        QVERIFY(!f->editor->findStatus().hasQuery); // the old one is cleared
        QTRY_COMPARE(other->findStatus().total, size_t(3));
        f->bar->setEditor(nullptr);
        QVERIFY(!other->findStatus().hasQuery);
        QVERIFY(f->status->text().isEmpty() || f->status->text() == "");
        QVERIFY(!f->bar->findChild<QAbstractButton *>("findNext")->isEnabled());
    }

    void closingTheEditorIsSafe()
    {
        auto f = make("a");
        f->bar->openFind();
        QTest::keyClicks(f->pattern, "a");
        delete f->editor->widget(); // takes the Editor with it
        f->bar->findNext();
        f->bar->setEditor(nullptr);
        f->bar->closeBar();
    }

    void optionsAreRemembered()
    {
        {
            auto f = make("a");
            f->bar->openFind();
            click(f->bar, "findRegex");
            click(f->bar, "findWord");
        }
        FindBar later; // a bar made afterwards reads what the first one saved
        QVERIFY(later.options().regex);
        QVERIFY(later.options().wholeWord);
        QVERIFY(!later.options().matchCase);
    }

private:
    QTemporaryDir m_config;
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    int status = 0;
    {
        tst_Find a;
        status |= QTest::qExec(&a, argc, argv);
    }
    {
        tst_FindBar b;
        status |= QTest::qExec(&b, argc, argv);
    }
    return status;
}

#include "tst_Find.moc"
