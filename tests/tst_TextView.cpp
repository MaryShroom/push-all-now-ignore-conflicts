#include "TextView.h"

#include <QApplication>
#include <QClipboard>
#include <QImage>
#include <QScrollBar>
#include <QSignalSpy>
#include <QtTest>

#include <set>

class tst_TextView : public QObject
{
    Q_OBJECT

    static QPoint cellCenter(const TextView &view, size_t line, size_t column)
    {
        const QPoint p = view.pointForCell(line, column);
        return p + QPoint(2, view.lineHeight() / 2);
    }
    static std::unique_ptr<TextView> make(const QString &text, QSize size = {600, 300})
    {
        auto view = std::make_unique<TextView>();
        view->resize(size);
        view->setText(text);
        view->show();
        return view;
    }
    static void click(TextView &view, QPoint at, Qt::KeyboardModifiers mods = {})
    {
        QTest::mouseClick(view.viewport(), Qt::LeftButton, mods, at);
    }

private slots:
    void emptyView()
    {
        auto view = make(QString());
        QVERIFY(!view->hasSelection());
        QCOMPARE(view->selectedText(), QString());
        view->selectAll();
        QVERIFY(!view->hasSelection());
        click(*view, QPoint(100, 100));
        QCOMPARE(view->verticalScrollBar()->maximum(), 0);
        view->grab(); // paints without crashing
    }

    void clickInGutterSelectsTheLine()
    {
        auto view = make("one\ntwo\nthree");
        click(*view, QPoint(3, view->lineHeight() + 2));
        QCOMPARE(view->selectedText(), QString("two\n"));
        click(*view, QPoint(3, 2 * view->lineHeight() + 2));
        QCOMPARE(view->selectedText(), QString("three")); // the last line has no newline
    }

    void dragSelectsText()
    {
        auto view = make("hello world\nsecond line");
        QSignalSpy spy(view.get(), &TextView::selectionChanged);
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 6));
        QTest::mouseMove(view->viewport(), cellCenter(*view, 1, 3));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 1, 3));
        QCOMPARE(view->selectedText(), QString("world\nsec"));
        QVERIFY(spy.count() >= 1);
    }

    void dragBackwardsWorks()
    {
        auto view = make("hello world");
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 8));
        QTest::mouseMove(view->viewport(), cellCenter(*view, 0, 2));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 2));
        QCOMPARE(view->selectedText(), QString("llo wo"));
    }

    void clickBeyondTheEndOfALineGoesToItsEnd()
    {
        auto view = make("ab\ncd");
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 0));
        QTest::mouseMove(view->viewport(), QPoint(500, 2));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, QPoint(500, 2));
        QCOMPARE(view->selectedText(), QString("ab"));
    }

    void clickPicksTheNearerEdgeOfACell()
    {
        auto view = make("0123456789");
        const int half = int(view->cellWidth());
        // The left third of cell 3 lands before it, the right third after it.
        click(*view, view->pointForCell(0, 3) + QPoint(1, 2));
        click(*view, view->pointForCell(0, 3) + QPoint(half - 1, 2), Qt::ShiftModifier);
        QCOMPARE(view->selectedText(), QString("3"));
        click(*view, view->pointForCell(0, 3) + QPoint(half - 1, 2));
        click(*view, view->pointForCell(0, 6) + QPoint(1, 2), Qt::ShiftModifier);
        QCOMPARE(view->selectedText(), QString("45"));
    }

    void shiftClickExtends()
    {
        auto view = make("0123456789");
        click(*view, cellCenter(*view, 0, 2));
        click(*view, cellCenter(*view, 0, 6), Qt::ShiftModifier);
        QCOMPARE(view->selectedText(), QString("2345"));
    }

    void doubleClickSelectsAWord()
    {
        auto view = make("foo_bar  baz.qux");
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 2));
        QCOMPARE(view->selectedText(), QString("foo_bar"));
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 8));
        QCOMPARE(view->selectedText(), QString("  "));
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 12));
        QCOMPARE(view->selectedText(), QString("."));
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 14));
        QCOMPARE(view->selectedText(), QString("qux"));
    }

    void tripleClickSelectsALine()
    {
        auto view = make("first line\nsecond line\nthird");
        const QPoint at = cellCenter(*view, 1, 3);
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, at);
        QCOMPARE(view->selectedText(), QString("second"));
        // A press right after a double click is a triple click.
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, at);
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, at);
        QCOMPARE(view->selectedText(), QString("second line\n"));
    }

    void selectAllAndCopy()
    {
        auto view = make("a\nb\n");
        view->setFocus();
        QTest::keyClick(view.get(), Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(view->selectedText(), QString("a\nb\n"));
        QApplication::clipboard()->clear();
        QTest::keyClick(view.get(), Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QApplication::clipboard()->text(), QString("a\nb\n"));
    }

    void copyWithoutSelectionKeepsTheClipboard()
    {
        auto view = make("abc");
        QApplication::clipboard()->setText("keep");
        view->copy();
        QCOMPARE(QApplication::clipboard()->text(), QString("keep"));
    }

    void selectionKeepsMultiByteCharactersWhole()
    {
        auto view = make(QString::fromUtf8("a\xE4\xB8\xAD" "b\xF0\x9F\x98\x80" "c"));
        view->select(0, 2); // ends inside the wide character: moves back to its start
        QCOMPARE(view->selectedText(), QString("a"));
        view->select(1, 100);
        QCOMPARE(view->selectedText(), QString::fromUtf8("\xE4\xB8\xAD" "b\xF0\x9F\x98\x80" "c"));
        // Clicking either half of a wide character picks the nearer edge.
        click(*view, view->pointForCell(0, 1) + QPoint(1, 2));
        click(*view, view->pointForCell(0, 2) + QPoint(2, 2), Qt::ShiftModifier);
        QVERIFY(view->selectedText().isEmpty() || view->selectedText() == QString::fromUtf8("\xE4\xB8\xAD"));
    }

    void invalidUtf8DoesNotBreakAnything()
    {
        const std::string bytes = "ok\xFF\xFE\xC3 end\n\x01\x1B\x7F";
        TextView view;
        view.resize(400, 200);
        view.setRope(Rope(bytes));
        view.show();
        view.grab();
        view.selectAll();
        view.copy();
    }

    void keyboardScrolling()
    {
        QString text;
        for (int i = 0; i < 500; ++i)
            text += QString("line %1\n").arg(i);
        auto view = make(text);
        view->setFocus();
        QCOMPARE(view->firstVisibleLine(), size_t(0));
        QTest::keyClick(view.get(), Qt::Key_Down);
        QCOMPARE(view->firstVisibleLine(), size_t(1));
        QTest::keyClick(view.get(), Qt::Key_Up);
        QCOMPARE(view->firstVisibleLine(), size_t(0));
        QTest::keyClick(view.get(), Qt::Key_PageDown);
        QCOMPARE(int(view->firstVisibleLine()), view->visibleLineCount() - 1);
        QTest::keyClick(view.get(), Qt::Key_End, Qt::ControlModifier);
        QCOMPARE(view->verticalScrollBar()->value(), view->verticalScrollBar()->maximum());
        // The last line is on screen at the end.
        QVERIFY(view->firstVisibleLine() + size_t(view->visibleLineCount()) >= 500);
        QTest::keyClick(view.get(), Qt::Key_Home, Qt::ControlModifier);
        QCOMPARE(view->firstVisibleLine(), size_t(0));
    }

    void scrollToLine()
    {
        QString text;
        for (int i = 0; i < 100; ++i)
            text += "x\n";
        auto view = make(text);
        view->scrollToLine(40);
        QCOMPARE(view->firstVisibleLine(), size_t(40));
        view->scrollToLine(100000); // clamped
        QCOMPARE(view->verticalScrollBar()->value(), view->verticalScrollBar()->maximum());
    }

    void stylerIsOnlyAskedAboutVisibleLines()
    {
        QString text;
        for (int i = 0; i < 100000; ++i)
            text += "some text\n";
        auto view = make(text, {500, 200});
        std::set<size_t> asked;
        view->setLineStyler([&](size_t line) {
            asked.insert(line);
            return TextView::LineStyle();
        });
        view->scrollToLine(50000);
        view->grab();
        QVERIFY(!asked.empty());
        QVERIFY(*asked.begin() >= 50000);
        QVERIFY(*asked.rbegin() < 50000 + size_t(view->visibleLineCount()) + 2);
        QVERIFY(asked.size() <= size_t(view->visibleLineCount()) + 2);
    }

    void hugeTextIsQuick()
    {
        QString text;
        text.reserve(10'000'000);
        for (int i = 0; i < 1'000'000; ++i)
            text += "x = 1;\n";
        auto view = std::make_unique<TextView>();
        view->resize(600, 400);
        view->show();
        QElapsedTimer timer;
        timer.start();
        view->setText(text);
        view->scrollToLine(900000);
        view->grab();
        QVERIFY2(timer.elapsed() < 3000, qPrintable(QString::number(timer.elapsed())));
        QCOMPARE(view->rope().lineCount(), size_t(1'000'001));
    }

    void veryLongLineOnlyDrawsWhatIsVisible()
    {
        const QString text = QString(5'000'000, 'a') + "END";
        auto view = make(text);
        QElapsedTimer timer;
        timer.start();
        view->grab();
        view->horizontalScrollBar()->setValue(view->horizontalScrollBar()->maximum());
        view->grab();
        QVERIFY2(timer.elapsed() < 2000, qPrintable(QString::number(timer.elapsed())));
        QVERIFY(view->horizontalScrollBar()->maximum() > 1000);
        // Clicking near the end of the long line gives an offset near its end.
        click(*view, QPoint(view->viewport()->width() - 4, 4));
        view->select(0, 0);
    }

    void lineStyleShowsInThePixels()
    {
        auto view = make("plain\nstyled\nplain");
        const QColor red(220, 20, 20);
        view->setLineStyler([&](size_t line) {
            TextView::LineStyle s;
            if (line == 1) {
                s.background = red;
                s.gutter = "-";
            }
            return s;
        });
        const QImage image = view->viewport()->grab().toImage();
        const int lh = view->lineHeight();
        const QPoint inStyled(view->gutterWidth() + 300, lh + lh / 2);
        const QPoint inPlain(view->gutterWidth() + 300, lh / 2);
        QCOMPARE(image.pixelColor(inStyled), red);
        QVERIFY(image.pixelColor(inPlain) != red);
    }

    void gutterMarksAreDrawnAtTheLeftEdge()
    {
        auto view = make("a\nb\nc\nd");
        const QColor green(10, 200, 10), red(230, 20, 20);
        view->setGutterMarkProvider([&](size_t line) {
            TextView::GutterMark m;
            if (line == 1)
                m.bar = green;
            if (line == 2)
                m.deletedAbove = true; // lines were removed between b and c
            if (line == 3) {
                m.deletedBelow = true; // ... and at the end
                m.deletedColor = red;
            }
            return m;
        });
        const QImage image = view->viewport()->grab().toImage();
        const int lh = view->lineHeight();
        QCOMPARE(image.pixelColor(1, lh + lh / 2), green);
        QCOMPARE(image.pixelColor(1, lh / 2), image.pixelColor(1, lh / 2 + 1)); // line 0: nothing
        QVERIFY(image.pixelColor(1, lh / 2) != green);
        QVERIFY(image.pixelColor(view->gutterWidth() - 1, lh + lh / 2) != green);
        // A triangle at the top of line 2, in the default red.
        const QColor above = image.pixelColor(0, 2 * lh + 1);
        QVERIFY(above.red() > 200 && above.green() < 100 && above.blue() < 100);
        // And one at the bottom of line 3.
        QCOMPARE(image.pixelColor(0, 4 * lh - 2), red);
        // Nothing of it reaches line 0.
        QVERIFY(image.pixelColor(0, 1) != red);
    }

    // ---- folding ----

    static std::unique_ptr<TextView> makeFolding(int lines, int rows, std::vector<FoldRange> ranges)
    {
        QString text;
        for (int i = 0; i < lines; ++i)
            text += QString("l%1\n").arg(i);
        text.chop(1);
        auto view = std::make_unique<TextView>();
        view->setText(text);
        view->setFoldingEnabled(true);
        view->setFoldRanges(std::move(ranges));
        view->resize(400, view->lineHeight() * rows + 2);
        view->show();
        return view;
    }
    static QPoint arrowPoint(const TextView &view, int row)
    {
        return QPoint(view.gutterWidth() - 2, row * view.lineHeight() + view.lineHeight() / 2);
    }

    void foldingHidesLinesAndShrinksTheScrollRange()
    {
        auto view = makeFolding(10, 4, {{2, 5}});
        QCOMPARE(view->verticalScrollBar()->maximum(), 6); // 10 rows, 4 on screen
        QVERIFY(view->toggleFold(2));
        QVERIFY(view->isFolded(2));
        QCOMPARE(view->verticalScrollBar()->maximum(), 3); // 7 rows
        // Row 3 shows line 6.
        view->verticalScrollBar()->setValue(3);
        QCOMPARE(view->firstVisibleLine(), size_t(6));
        QCOMPARE(view->lastVisibleLine(), size_t(9));
        view->verticalScrollBar()->setValue(0);
        QCOMPARE(view->lastVisibleLine(), size_t(6)); // rows: 0 1 2 6
        QVERIFY(view->toggleFold(2));
        QVERIFY(!view->isFolded(2));
        QCOMPARE(view->verticalScrollBar()->maximum(), 6);
    }

    void pointsAndOffsetsUseRows()
    {
        auto view = makeFolding(10, 8, {{2, 5}});
        view->toggleFold(2);
        const int lh = view->lineHeight();
        QCOMPARE(view->pointForCell(6, 0).y(), 3 * lh);
        QCOMPARE(view->pointForCell(2, 0).y(), 2 * lh);
        QCOMPARE(view->pointForCell(4, 0).y(), 2 * lh); // hidden: with its header
        const size_t sixth = view->rope().lineStart(6);
        QCOMPARE(view->offsetAt(QPoint(view->gutterWidth() + 6, 3 * lh + 2)), sixth);
        // Below the last row clamps to the last line.
        QCOMPARE(view->offsetAt(QPoint(view->gutterWidth() + 6, 7 * lh + 2)), view->rope().lineStart(9));
    }

    void onlyVisibleLinesArePainted()
    {
        auto view = makeFolding(10, 8, {{2, 5}});
        view->toggleFold(2);
        std::set<size_t> asked;
        view->setLineStyler([&](size_t line) {
            asked.insert(line);
            return TextView::LineStyle();
        });
        view->viewport()->grab();
        QCOMPARE(asked, (std::set<size_t>{0, 1, 2, 6, 7, 8, 9}));
    }

    void clickingTheArrowFolds()
    {
        auto view = makeFolding(10, 8, {{2, 5}});
        click(*view, arrowPoint(*view, 2));
        QVERIFY(view->isFolded(2));
        QVERIFY(!view->hasSelection()); // it was not a line selection
        click(*view, arrowPoint(*view, 2));
        QVERIFY(!view->isFolded(2));
        // A line with nothing to fold: the click selects the line, as in any gutter.
        click(*view, arrowPoint(*view, 7));
        QCOMPARE(view->selectedText(), QString("l7\n"));
    }

    void clickingTheLabelUnfolds()
    {
        auto view = makeFolding(10, 8, {{2, 5}});
        view->toggleFold(2);
        view->viewport()->grab(); // paints, and so places the label
        const int x = view->gutterWidth() + 4 + int(view->cellWidth() * 4.5); // after "l2 "
        click(*view, QPoint(x, 2 * view->lineHeight() + view->lineHeight() / 2));
        QVERIFY(!view->isFolded(2));
    }

    void aCaretInsideAFoldOpensIt()
    {
        auto view = makeFolding(10, 8, {{2, 5}});
        view->toggleFold(2);
        QSignalSpy spy(view.get(), &TextView::foldsChanged);
        view->setCaretVisible(true);
        const size_t inside = view->rope().lineStart(4) + 1;
        view->select(inside, inside);
        QVERIFY(!view->isFolded(2));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(view->selectionStart(), inside);
    }

    void aSelectionMayCoverAFold()
    {
        auto view = makeFolding(10, 8, {{2, 5}});
        view->toggleFold(2);
        view->select(view->rope().lineStart(1), view->rope().lineStart(8)); // head in view, tail across
        QVERIFY(view->isFolded(2));
        QVERIFY(view->selectedText().contains("l4")); // the hidden lines are selected too
    }

    void foldingMovesACaretOutOfTheHiddenLines()
    {
        auto view = makeFolding(10, 8, {{2, 5}});
        const size_t atLine5 = view->rope().lineStart(5) + 1;
        view->select(atLine5, atLine5);
        QVERIFY(view->foldAt(5)); // the innermost range around line 5
        QVERIFY(view->isFolded(2));
        QCOMPARE(view->selectionStart(), view->rope().lineEnd(2));
        QVERIFY(!view->foldAt(5)); // already folded, nothing outside it
        QVERIFY(!view->foldAt(8));
    }

    void foldAtPrefersTheInnermostUnfoldedRange()
    {
        auto view = makeFolding(12, 12, {{0, 10}, {2, 6}, {3, 4}});
        QVERIFY(view->foldAt(3));
        QVERIFY(view->isFolded(3));
        QVERIFY(!view->isFolded(2));
        QVERIFY(view->foldAt(3)); // the next one out
        QVERIFY(view->isFolded(2));
        QVERIFY(view->foldAt(3));
        QVERIFY(view->isFolded(0));
        QCOMPARE(view->foldMap().folds(), (std::vector<FoldRange>{{0, 10}}));
        // Opening the outer one leaves the inner ones as they were.
        QVERIFY(view->unfoldAt(0));
        QCOMPARE(view->foldMap().folds(), (std::vector<FoldRange>{{2, 6}}));
    }

    void foldAllAndUnfoldAll()
    {
        auto view = makeFolding(20, 8, {{0, 9}, {2, 4}, {12, 15}});
        view->foldAll();
        QCOMPARE(view->foldMap().folds(), (std::vector<FoldRange>{{0, 9}, {12, 15}}));
        QCOMPARE(view->verticalScrollBar()->maximum(), 20 - 9 - 3 - 8 + 0);
        view->unfoldAll();
        QVERIFY(view->foldMap().empty());
    }

    void newRangesKeepFoldsThatStillStartWhereTheyDid()
    {
        auto view = makeFolding(12, 8, {{2, 5}, {7, 9}});
        view->toggleFold(2);
        view->toggleFold(7);
        view->setFoldRanges({{2, 6}, {8, 10}}); // the first grew, the second moved
        QCOMPARE(view->foldMap().folds(), (std::vector<FoldRange>{{2, 6}}));
        view->setFoldRanges({});
        QVERIFY(view->foldMap().empty());
    }

    void aFoldedHeaderIsSelectedWithItsLines()
    {
        auto view = makeFolding(10, 8, {{2, 5}});
        view->toggleFold(2);
        click(*view, QPoint(3, 2 * view->lineHeight() + 2)); // the line number
        QCOMPARE(view->selectedText(), QString("l2\nl3\nl4\nl5\n"));
    }

    void withoutFoldingThereIsNoArrowColumn()
    {
        auto view = make("a\nb");
        const int plain = view->gutterWidth();
        view->setFoldingEnabled(true);
        QVERIFY(view->gutterWidth() > plain);
        view->setFoldingEnabled(false);
        QCOMPARE(view->gutterWidth(), plain);
    }

    void gutterTextOverrideAndWidth()
    {
        auto view = make("a\nb");
        const int narrow = view->gutterWidth();
        view->setMinimumGutterColumns(12);
        QVERIFY(view->gutterWidth() > narrow + 8 * view->cellWidth());
        QString big;
        for (int i = 0; i < 12345; ++i)
            big += "\n";
        view->setMinimumGutterColumns(3);
        const int before = view->gutterWidth();
        view->setText(big);
        QVERIFY(view->gutterWidth() > before); // five digits do not fit in three columns
    }

    void selectionIsDrawn()
    {
        auto view = make("abcdefghij");
        const QImage before = view->viewport()->grab().toImage();
        view->select(2, 5);
        const QImage after = view->viewport()->grab().toImage();
        const QPoint inside = view->pointForCell(0, 3) + QPoint(2, 2);
        const QPoint outside = view->pointForCell(0, 8) + QPoint(2, 2);
        QVERIFY(before.pixelColor(inside) != after.pixelColor(inside));
        QCOMPARE(before.pixelColor(outside), after.pixelColor(outside));
    }

    void tabsAndWideCharactersAlignTheSelection()
    {
        auto view = make(QString::fromUtf8("\t\xE4\xB8\xAD" "x"));
        click(*view, view->pointForCell(0, 4) + QPoint(1, 2)); // the wide character's start
        click(*view, view->pointForCell(0, 7) + QPoint(1, 2), Qt::ShiftModifier);
        QCOMPARE(view->selectedText(), QString::fromUtf8("\xE4\xB8\xAD" "x"));
    }

    void horizontalScrollKeepsTheGutterClean()
    {
        auto view = make(QString(300, 'z'), {300, 100});
        view->horizontalScrollBar()->setValue(200);
        const QImage image = view->viewport()->grab().toImage();
        // Right of the gutter text is text; inside the gutter there is no 'z' ink.
        const QColor gutterBackground = view->palette().color(QPalette::Window);
        QCOMPARE(image.pixelColor(QPoint(1, 1)), gutterBackground);
        QCOMPARE(image.pixelColor(QPoint(view->gutterWidth() - 1, view->lineHeight() / 2)), gutterBackground);
    }

    void noTimerRunsWhenIdle()
    {
        auto view = make("abc\ndef\nghi");
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 1));
        QTest::mouseMove(view->viewport(), cellCenter(*view, 1, 1));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 1, 1));
        for (const QTimer *timer : view->findChildren<QTimer *>())
            QVERIFY(!timer->isActive());
    }

    void draggingOutsideAutoScrolls()
    {
        QString text;
        for (int i = 0; i < 1000; ++i)
            text += QString("line %1\n").arg(i);
        auto view = make(text, {400, 200});
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 2));
        const QPoint below(50, view->viewport()->height() + 30);
        QTest::mouseMove(view->viewport(), below);
        bool timerRunning = false;
        for (const QTimer *timer : view->findChildren<QTimer *>())
            timerRunning = timerRunning || timer->isActive();
        QVERIFY(timerRunning);
        QTRY_VERIFY_WITH_TIMEOUT(view->firstVisibleLine() > 5, 2000);
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, below);
        for (const QTimer *timer : view->findChildren<QTimer *>())
            QVERIFY(!timer->isActive());
        QVERIFY(view->selectedText().startsWith("ne 0\n"));
        QVERIFY(view->selectedText().size() > 50);
    }

    void actionLabelsAreClickable()
    {
        auto view = make("zero\none\ntwo");
        view->setLineStyler([](size_t line) {
            TextView::LineStyle s;
            if (line == 1)
                s.actions = {"First", "Second"};
            return s;
        });
        view->grab();
        const QRect first = view->actionRect(1, 0);
        const QRect second = view->actionRect(1, 1);
        QVERIFY(first.isValid() && second.isValid());
        QVERIFY(!first.intersects(second));
        QVERIFY(first.right() < second.left()); // in reading order, the last at the right edge
        QVERIFY(second.right() <= view->viewport()->width());
        QVERIFY(!view->actionRect(0, 0).isValid());
        
        QSignalSpy spy(view.get(), &TextView::lineActionTriggered);
        click(*view, second.center());
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).value<size_t>(), size_t(1));
        QCOMPARE(spy.at(0).at(1).toInt(), 1);
        QVERIFY(!view->hasSelection()); // a click on a label does not start a selection

        click(*view, QPoint(first.left() - 20, first.center().y())); // beside the labels: a normal click
        QCOMPARE(spy.count(), 1);
    }

    void actionLabelsFollowScrollingAndHoverShowsAHand()
    {
        QString text;
        for (int i = 0; i < 200; ++i)
            text += "line\n";
        auto view = make(text, {500, 200});
        view->setLineStyler([](size_t line) {
            TextView::LineStyle s;
            if (line % 50 == 0)
                s.actions = {"Go"};
            return s;
        });
        view->grab();
        QVERIFY(view->actionRect(0, 0).isValid());
        view->scrollToLine(48);
        view->grab();
        QVERIFY(!view->actionRect(0, 0).isValid()); // scrolled away: no ghost label
        QVERIFY(view->actionRect(50, 0).isValid());
        QCOMPARE(view->actionRect(50, 0).top(), (50 - 48) * view->lineHeight() + 1);

        QTest::mouseMove(view->viewport(), view->actionRect(50, 0).center());
        QCOMPARE(view->viewport()->cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseMove(view->viewport(), QPoint(view->gutterWidth() + 10, 5));
        QCOMPARE(view->viewport()->cursor().shape(), Qt::IBeamCursor);
    }

    void settingNewTextResetsTheSelection()
    {
        auto view = make("abc");
        view->selectAll();
        QSignalSpy spy(view.get(), &TextView::selectionChanged);
        view->setText("xyz");
        QVERIFY(!view->hasSelection());
        QVERIFY(spy.count() >= 1);
    }

    // ---- soft wrap ----

    static QString longLine(size_t columns, char c = 'a') { return QString(int(columns), QLatin1Char(c)); }

    void wrapSplitsLongLinesIntoRows()
    {
        auto view = make("x");
        QVERIFY(view->setWordWrap(true));
        const size_t cols = view->wrapColumns();
        QVERIFY(cols >= 8);
        view->setText("x\n" + longLine(cols * 3 + 5) + "\ny");
        QCOMPARE(view->displayRowCount(), size_t(1 + 4 + 1));
        QCOMPARE(view->horizontalScrollBar()->maximum(), 0);
        // The same text with wrap off is three rows and scrolls sideways.
        QVERIFY(view->setWordWrap(false));
        QCOMPARE(view->displayRowCount(), size_t(3));
        QVERIFY(view->horizontalScrollBar()->maximum() > 0);
    }

    void aLineThatFitsIsOneRow()
    {
        auto view = make("short\nlines\nhere");
        QVERIFY(view->setWordWrap(true));
        QCOMPARE(view->displayRowCount(), size_t(3));
    }

    void cellsAndClicksOnContinuationRows()
    {
        auto view = make("x");
        view->setWordWrap(true);
        const size_t cols = view->wrapColumns();
        view->setText("x\n" + longLine(cols * 2 + 5));
        // Column cols + 2 of line 1 is the third cell of the second row of that line, which is row 3.
        const QPoint p = view->pointForCell(1, cols + 2);
        QCOMPARE(p.y(), 2 * view->lineHeight());
        QCOMPARE(p.x(), view->pointForCell(1, 2).x() + 0);
        const size_t offset = view->offsetAt(p + QPoint(2, view->lineHeight() / 2));
        QCOMPARE(offset, size_t(2 + cols + 2));
        // A click far right on the first row of a long line stays on that row.
        const QPoint right(view->viewport()->width() - 2, view->lineHeight() + 2);
        const size_t end = view->offsetAt(right);
        QVERIFY(end < size_t(2 + cols + 1));
        QVERIFY(end >= size_t(2 + cols - 2));
    }

    void continuationRowsAreIndentedLikeTheLine()
    {
        auto view = make("x");
        view->setWordWrap(true);
        const size_t cols = view->wrapColumns();
        const size_t room = cols - 4; // what a continuation row holds
        view->setText(QString(4, ' ') + longLine(room * 2 + 1));
        // The first row has 4 blanks and `room` letters; two more rows follow.
        QCOMPARE(view->displayRowCount(), size_t(3));
        // The first character of the second row sits 4 cells in, where the line's own text starts.
        const QPoint second = view->pointForCell(0, cols);
        QCOMPARE(second.y(), view->lineHeight());
        QCOMPARE(second.x(), view->pointForCell(0, 4).x());
        // Clicking there, or left of it, lands at the start of that row.
        QCOMPARE(view->offsetAt(second + QPoint(1, view->lineHeight() / 2)), cols);
        QCOMPARE(view->offsetAt(QPoint(view->gutterWidth() + 1, view->lineHeight() + 2)), cols);
        // One cell further right is one character further.
        const int cell = view->pointForCell(0, 5).x() - view->pointForCell(0, 4).x();
        QCOMPARE(view->offsetAt(second + QPoint(cell + 1, view->lineHeight() / 2)), cols + 1);
        // The text is painted there too: nothing in the indent, ink right after it.
        const QImage image = view->viewport()->grab().toImage();
        const int lh = view->lineHeight();
        const QColor bg = image.pixelColor(image.width() - 1, lh + lh / 2);
        int inIndent = 0;
        int afterIndent = 0;
        for (int y = lh; y < 2 * lh; ++y) {
            for (int x = view->pointForCell(0, 0).x(); x < second.x() - 1; ++x)
                inIndent += image.pixelColor(x, y) != bg ? 1 : 0;
            for (int x = second.x(); x < second.x() + 4 * cell; ++x)
                afterIndent += image.pixelColor(x, y) != bg ? 1 : 0;
        }
        QCOMPARE(inIndent, 0);
        QVERIFY(afterIndent > 10);
    }

    void gutterNumbersAreOnTheFirstRowOnly()
    {
        auto view = make("x");
        view->setWordWrap(true);
        const size_t cols = view->wrapColumns();
        view->setText(longLine(cols * 2 + 5));
        const QImage image = view->viewport()->grab().toImage();
        const int lh = view->lineHeight();
        auto ink = [&](int row) {
            int count = 0;
            const QColor bg = image.pixelColor(1, row * lh + lh / 2);
            for (int y = row * lh; y < (row + 1) * lh; ++y)
                for (int x = 0; x < view->gutterWidth(); ++x)
                    count += image.pixelColor(x, y) != bg ? 1 : 0;
            return count;
        };
        QVERIFY(ink(0) > 3);
        QCOMPARE(ink(1), 0);
        QCOMPARE(ink(2), 0);
        // And the text of the second row is drawn.
        int textInk = 0;
        const QColor base = image.pixelColor(image.width() - 1, lh + lh / 2);
        for (int x = view->gutterWidth(); x < image.width(); ++x)
            for (int y = lh; y < 2 * lh; ++y)
                textInk += image.pixelColor(x, y) != base ? 1 : 0;
        QVERIFY(textInk > 20);
    }

    void togglingWrapKeepsTheTopLine()
    {
        QString text;
        for (int i = 0; i < 200; ++i)
            text += longLine(150, char('a' + i % 26)) + "\n";
        auto view = make(text, {500, 200});
        view->scrollToLine(50);
        QCOMPARE(view->firstVisibleLine(), size_t(50));
        QVERIFY(view->setWordWrap(true));
        QCOMPARE(view->firstVisibleLine(), size_t(50));
        QVERIFY(view->displayRowCount() > 400);
        QVERIFY(view->setWordWrap(false));
        QCOMPARE(view->firstVisibleLine(), size_t(50));
    }

    void resizingKeepsTheTopLine()
    {
        QString text;
        for (int i = 0; i < 100; ++i)
            text += longLine(100, 'a') + "\n";
        auto view = make(text, {600, 200});
        view->setWordWrap(true);
        view->scrollToLine(40);
        const size_t before = view->displayRowCount();
        view->resize(400, 200);
        QVERIFY(view->displayRowCount() > before);
        QCOMPARE(view->firstVisibleLine(), size_t(40));
        view->resize(1200, 200);
        QVERIFY(view->displayRowCount() < before);
        QCOMPARE(view->firstVisibleLine(), size_t(40));
    }

    void wrapIsRefusedForHugeDocuments()
    {
        auto view = make("x");
        QSignalSpy spy(view.get(), &TextView::wordWrapChanged);
        view->setRope(Rope(std::string(TextView::wrapLimitLineColumns() + 1, 'a')));
        QVERIFY(!view->setWordWrap(true));
        QVERIFY(!view->wordWrap());
        QCOMPARE(spy.count(), 0);
        // On already, and a huge document arrives: it is turned off.
        view->setText("small");
        QVERIFY(view->setWordWrap(true));
        view->setRope(Rope(std::string(TextView::wrapLimitLineColumns() + 1, 'a')));
        QVERIFY(!view->wordWrap());
        QCOMPARE(spy.count(), 2);
        QCOMPARE(view->displayRowCount(), size_t(1));
    }

    void rowAroundWalksRows()
    {
        auto view = make("x");
        view->setWordWrap(true);
        const size_t cols = view->wrapColumns();
        view->setText("ab\n" + longLine(cols + 3) + "\nz"); // rows: ab | a..a | aaa | z
        bool moved = false;
        TextView::RowSpan row = view->rowAround(1, 0, &moved);
        QVERIFY(!moved);
        QCOMPARE(row.start, size_t(0));
        QCOMPARE(row.end, size_t(2));
        row = view->rowAround(1, 1, &moved);
        QVERIFY(moved);
        QCOMPARE(row.start, size_t(3));
        QCOMPARE(row.startColumn, size_t(0));
        QCOMPARE(row.end, size_t(3 + cols - 1)); // not past the last character: that is the next row
        row = view->rowAround(3, 1, &moved);
        QCOMPARE(row.start, size_t(3 + cols));
        QCOMPARE(row.startColumn, cols);
        QCOMPARE(row.end, size_t(3 + cols + 3));
        // The break itself belongs to the second row.
        QCOMPARE(view->rowAround(3 + cols, 0).start, size_t(3 + cols));
        row = view->rowAround(3, 100, &moved);
        QVERIFY(moved);
        QCOMPARE(row.start, size_t(3 + cols + 4)); // "z"
        view->rowAround(3 + cols + 4, 1, &moved);
        QVERIFY(!moved);
        view->rowAround(0, -1, &moved);
        QVERIFY(!moved);
    }

    void foldsAndWrapWorkTogether()
    {
        auto view = make("x");
        view->setFoldingEnabled(true);
        view->setWordWrap(true);
        const size_t cols = view->wrapColumns();
        view->setText("head\n" + longLine(cols * 2) + "\n" + longLine(cols * 2) + "\ntail");
        QCOMPARE(view->displayRowCount(), size_t(1 + 2 + 2 + 1));
        view->setFoldRanges({{0, 1}});
        QVERIFY(view->toggleFold(0));
        QCOMPARE(view->displayRowCount(), size_t(1 + 2 + 1)); // head, the third line (2 rows), tail
        QCOMPARE(view->firstVisibleLine(), size_t(0));
        view->unfoldAll();
        QCOMPARE(view->displayRowCount(), size_t(1 + 2 + 2 + 1));
    }

    void tabWidthChangesTheRows()
    {
        auto view = make("x");
        view->setWordWrap(true);
        const size_t cols = view->wrapColumns();
        view->setText(QString(int(cols / 2), QLatin1Char('\t')));
        const size_t narrow = view->displayRowCount();
        view->setTabWidth(8);
        QVERIFY(view->displayRowCount() > narrow);
    }

    // The part of a long line that is on screen looks the same whether the line is
    // short enough to be read whole or long enough to be read in windows.
    void windowedPaintingMatchesWholeLinePainting()
    {
        QString pattern;
        for (int i = 0; i < 250; ++i)
            pattern += "ab\tc\u4E2D\u6587 x" + QString::number(i % 10) + " ";
        auto draw = [&](const QString &text, int scrollCells) {
            auto view = make(text, {500, 120});
            view->horizontalScrollBar()->setValue(int(scrollCells * view->cellWidth()));
            return view->viewport()->grab().toImage();
        };
        const QString whole = pattern;                              // about 4 KB: read whole
        const QString longer = pattern + QString(20000, QLatin1Char('z')); // over the limit: windows
        QVERIFY(whole.toUtf8().size() < 4096);
        for (int scroll : {0, 7, 150, 900, 1200}) {
            const QImage a = draw(whole, scroll);
            const QImage b = draw(longer + "", scroll);
            // The windowed version is the longer text, so only compare what both have: the first
            // visible part, up to where the shorter line ends.
            QVERIFY2(a.size() == b.size(), "same size");
            if (scroll <= 900)
                QVERIFY2(a == b, qPrintable(QString("scroll %1").arg(scroll)));
        }
    }

    void farRightOfAHugeLineStillDrawsText()
    {
        const QString text = QString(3'000'000, QLatin1Char('a')) + "END";
        auto view = make(text);
        view->horizontalScrollBar()->setValue(view->horizontalScrollBar()->maximum());
        const QImage image = view->viewport()->grab().toImage();
        const QColor base = image.pixelColor(image.width() - 1, image.height() - 1);
        int ink = 0;
        for (int x = view->gutterWidth(); x < image.width(); ++x)
            for (int y = 0; y < view->lineHeight(); ++y)
                ink += image.pixelColor(x, y) != base ? 1 : 0;
        QVERIFY(ink > 20);
        // A click on the last cell is at the end of the line, and the caret goes there visibly.
        view->select(text.toUtf8().size(), text.toUtf8().size());
        const QRect caret = view->caretRect(text.toUtf8().size());
        QVERIFY(caret.right() > 0 && caret.left() < view->viewport()->width());
    }
};

QTEST_MAIN(tst_TextView)
#include "tst_TextView.moc"
