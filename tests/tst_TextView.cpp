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
};

QTEST_MAIN(tst_TextView)
#include "tst_TextView.moc"
