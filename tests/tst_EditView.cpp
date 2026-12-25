#include "EditView.h"

#include <QApplication>
#include <QClipboard>
#include <QImage>
#include <QMimeData>
#include <QScrollBar>
#include <QSignalSpy>
#include <QtTest>

class tst_EditView : public QObject
{
    Q_OBJECT

    static std::unique_ptr<EditView> make(const QString &text = {}, QSize size = {600, 300})
    {
        auto view = std::make_unique<EditView>();
        view->resize(size);
        view->setPlainText(text);
        view->show();
        view->setFocus();
        return view;
    }
    static void type(EditView &view, const QString &text)
    {
        for (const QChar c : text) {
            if (c == QLatin1Char('\n'))
                QTest::keyClick(&view, Qt::Key_Return);
            else
                QTest::keyClick(&view, c.toLatin1() ? c.toLatin1() : 'x');
        }
    }
    // Text that is not ASCII, the way an input method or compose key delivers it.
    static void typeText(EditView &view, const QString &text)
    {
        QKeyEvent event(QEvent::KeyPress, 0, Qt::NoModifier, text);
        QApplication::sendEvent(&view, &event);
    }
    static QPoint cellCenter(const EditView &view, size_t line, size_t column)
    {
        return view.pointForCell(line, column) + QPoint(2, view.lineHeight() / 2);
    }
    // The text with the carets drawn in: | for a caret, [ ] for a selection.
    static QString shown(const EditView &view)
    {
        const QString text = view.toPlainText();
        QString out;
        const auto &sels = view.selections().items();
        const std::string bytes = text.toStdString();
        size_t from = 0;
        auto piece = [&](size_t to) {
            out += QString::fromStdString(bytes.substr(from, to - from));
            from = to;
        };
        for (const Selection &s : sels) {
            piece(s.start());
            if (s.empty()) {
                out += '|';
            } else {
                out += '[';
                piece(s.end());
                out += ']';
            }
        }
        piece(bytes.size());
        return out;
    }

private slots:
    void typingEditsAndReportsChanges()
    {
        auto view = make();
        QSignalSpy text(view.get(), &EditView::textChanged);
        QSignalSpy modified(view.get(), &EditView::modifiedChanged);
        QSignalSpy cursor(view.get(), &EditView::cursorPositionChanged);
        type(*view, "ab");
        QCOMPARE(view->toPlainText(), QString("ab"));
        QCOMPARE(text.count(), 2);
        QCOMPARE(modified.count(), 1);
        QCOMPARE(modified.at(0).at(0).toBool(), true);
        QVERIFY(cursor.count() >= 2);
        QVERIFY(view->isModified());
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{0, 2}));
        view->setModified(false);
        QVERIFY(!view->isModified());
        QCOMPARE(modified.count(), 2);
        QCOMPARE(modified.at(1).at(0).toBool(), false);
    }

    void unicodeTextAndCursorColumnsAreUtf16()
    {
        auto view = make();
        typeText(*view, QString::fromUtf8("a\xC3\xA9"));
        typeText(*view, QString::fromUtf8("\xF0\x9F\x98\x80"));
        view->setCursorPosition({0, 0});
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{0, 0}));
        view->setCursorPosition({0, 99}); // clamped
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{0, 4})); // a, e-acute, and a surrogate pair
        view->setCursorPosition({0, 3}); // between the two halves: pulled back before the emoji
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{0, 2}));
        view->setCursorPosition({9, 0}); // past the last line
        QCOMPARE(view->cursorPosition().line, 0);
    }

    void undoAndRedoByKeyboard()
    {
        auto view = make("one two");
        view->setCursorPosition({0, 3});
        type(*view, "xyz");
        QCOMPARE(view->toPlainText(), QString("onexyz two"));
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("one two"));
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{0, 3}));
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(view->toPlainText(), QString("onexyz two"));
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(view.get(), Qt::Key_Y, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("onexyz two"));
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(!view->isModified()); // back at the loaded text
    }

    void arrowsHomeEndAndSelecting()
    {
        auto view = make("hello world\nsecond");
        QTest::keyClick(view.get(), Qt::Key_Right);
        QTest::keyClick(view.get(), Qt::Key_Right, Qt::ShiftModifier);
        QTest::keyClick(view.get(), Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(shown(*view), QString("h[el]lo world\nsecond"));
        QCOMPARE(view->selectedText(), QString("el"));
        QTest::keyClick(view.get(), Qt::Key_Left); // collapses to the left edge
        QCOMPARE(shown(*view), QString("h|ello world\nsecond"));
        QTest::keyClick(view.get(), Qt::Key_End);
        QCOMPARE(shown(*view), QString("hello world|\nsecond"));
        QTest::keyClick(view.get(), Qt::Key_Down);
        QCOMPARE(shown(*view), QString("hello world\nsecond|"));
        QTest::keyClick(view.get(), Qt::Key_Home);
        QCOMPARE(shown(*view), QString("hello world\n|second"));
        QTest::keyClick(view.get(), Qt::Key_Up, Qt::ShiftModifier);
        QCOMPARE(shown(*view), QString("[hello world\n]second"));
        QTest::keyClick(view.get(), Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(shown(*view), QString("[hello world\nsecond]"));
        QTest::keyClick(view.get(), Qt::Key_Home, Qt::ControlModifier);
        QCOMPARE(shown(*view), QString("|hello world\nsecond"));
        QTest::keyClick(view.get(), Qt::Key_Right, Qt::ControlModifier);
        QCOMPARE(shown(*view), QString("hello| world\nsecond"));
        QTest::keyClick(view.get(), Qt::Key_End, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(shown(*view), QString("hello[ world\nsecond]"));
    }

    void deletingAndNewlineAndTab()
    {
        auto view = make("  foo bar");
        QTest::keyClick(view.get(), Qt::Key_End);
        QTest::keyClick(view.get(), Qt::Key_Backspace, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("  foo "));
        QTest::keyClick(view.get(), Qt::Key_Backspace);
        QCOMPARE(view->toPlainText(), QString("  foo"));
        QTest::keyClick(view.get(), Qt::Key_Return);
        QCOMPARE(view->toPlainText(), QString("  foo\n  "));
        QTest::keyClick(view.get(), Qt::Key_Tab);
        QCOMPARE(view->toPlainText(), QString("  foo\n    "));
        QTest::keyClick(view.get(), Qt::Key_Backtab);
        QCOMPARE(view->toPlainText(), QString("  foo\n"));
        QTest::keyClick(view.get(), Qt::Key_Up);
        QTest::keyClick(view.get(), Qt::Key_Home, Qt::ControlModifier);
        QTest::keyClick(view.get(), Qt::Key_Delete);
        QCOMPARE(view->toPlainText(), QString(" foo\n"));
        QTest::keyClick(view.get(), Qt::Key_Delete, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("\n"));
    }

    void shortcutsWithControlAreNotTyped()
    {
        auto view = make("ab");
        QTest::keyClick(view.get(), Qt::Key_B, Qt::ControlModifier);
        QTest::keyClick(view.get(), Qt::Key_Q, Qt::MetaModifier);
        QCOMPARE(view->toPlainText(), QString("ab"));
        QVERIFY(!view->isModified());
        // Shift is just a capital letter.
        QTest::keyClick(view.get(), 'A');
        QCOMPARE(view->toPlainText(), QString("Aab"));
    }

    void clipboardCopyCutPaste()
    {
        auto view = make("one two three");
        QApplication::clipboard()->clear();
        view->select(4, 7);
        QTest::keyClick(view.get(), Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QApplication::clipboard()->text(), QString("two"));
        QTest::keyClick(view.get(), Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("one  three"));
        QCOMPARE(QApplication::clipboard()->text(), QString("two"));
        QTest::keyClick(view.get(), Qt::Key_End);
        QTest::keyClick(view.get(), Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("one  threetwo"));
        QCOMPARE(view->cursorPosition().column, 13);
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("one  three"));
    }

    void copyAndCutTakeTheWholeLineWhenNothingIsSelected()
    {
        auto view = make("one\ntwo\nthree");
        view->setCursorPosition({1, 1});
        QTest::keyClick(view.get(), Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QApplication::clipboard()->text(), QString("two\n"));
        QVERIFY(QApplication::clipboard()->mimeData()->hasFormat("application/x-panic-lines"));
        view->setCursorPosition({2, 2});
        QTest::keyClick(view.get(), Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("one\ntwo\ntwo\nthree")); // above the line, caret stays on "three"
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{3, 2}));
        QTest::keyClick(view.get(), Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("one\ntwo\ntwo")); // the last line goes with the newline before it
        QCOMPARE(QApplication::clipboard()->text(), QString("three\n"));
    }

    void pasteConvertsLineEndings()
    {
        auto view = make();
        QApplication::clipboard()->setText("a\r\nb\rc");
        QTest::keyClick(view.get(), Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("a\nb\nc"));
        QApplication::clipboard()->setText("one\n"); // plain text ending in a newline is just text
        view->setPlainText("x");
        QTest::keyClick(view.get(), Qt::Key_End);
        QTest::keyClick(view.get(), Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("xone\n"));
    }

    void altClickAddsACaretAndTypingActsOnAll()
    {
        auto view = make("aaa\nbbb\nccc");
        view->setCursorPosition({0, 1});
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::AltModifier, cellCenter(*view, 1, 2) - QPoint(2, 0));
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::AltModifier, cellCenter(*view, 2, 0) - QPoint(2, 0));
        QCOMPARE(shown(*view), QString("a|aa\nbb|b\n|ccc"));
        type(*view, "-");
        QCOMPARE(view->toPlainText(), QString("a-aa\nbb-b\n-ccc"));
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(*view), QString("a|aa\nbb|b\n|ccc")); // one step, all carets back
        QTest::keyClick(view.get(), Qt::Key_Escape);
        QVERIFY(view->selections().isSingle());
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{2, 0})); // the primary one stays
        QTest::keyClick(view.get(), Qt::Key_Escape); // nothing left to collapse
    }

    void altDragAddsASelection()
    {
        auto view = make("hello world\nsecond line");
        view->setCursorPosition({1, 0});
        QTest::mousePress(view->viewport(), Qt::LeftButton, Qt::AltModifier, cellCenter(*view, 0, 6) - QPoint(2, 0));
        QTest::mouseMove(view->viewport(), cellCenter(*view, 0, 11) - QPoint(2, 0));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, Qt::AltModifier, cellCenter(*view, 0, 11) - QPoint(2, 0));
        QCOMPARE(shown(*view), QString("hello [world]\n|second line"));
        QCOMPARE(view->selectedText(), QString("world"));
        QTest::keyClick(view.get(), Qt::Key_Delete);
        QCOMPARE(view->toPlainText(), QString("hello \necond line"));
        // Without Alt a click goes back to one caret.
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 0) - QPoint(2, 0));
        QVERIFY(view->selections().isSingle());
    }

    void controlAltArrowsAndControlD()
    {
        auto view = make("foo x\nfoo y\nfoo z");
        QTest::keyClick(view.get(), Qt::Key_Down, Qt::ControlModifier | Qt::AltModifier);
        QTest::keyClick(view.get(), Qt::Key_Down, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(shown(*view), QString("|foo x\n|foo y\n|foo z"));
        QTest::keyClick(view.get(), Qt::Key_Escape);
        view->setCursorPosition({0, 1});
        QTest::keyClick(view.get(), Qt::Key_D, Qt::ControlModifier);
        QCOMPARE(shown(*view), QString("[foo] x\nfoo y\nfoo z"));
        QTest::keyClick(view.get(), Qt::Key_D, Qt::ControlModifier);
        QTest::keyClick(view.get(), Qt::Key_D, Qt::ControlModifier);
        QCOMPARE(shown(*view), QString("[foo] x\n[foo] y\n[foo] z"));
        type(*view, "bar");
        QCOMPARE(view->toPlainText(), QString("bar x\nbar y\nbar z"));
    }

    void multiCaretPasteGivesEachItsLine()
    {
        auto view = make("a\nb\nc");
        QTest::keyClick(view.get(), Qt::Key_Down, Qt::ControlModifier | Qt::AltModifier);
        QTest::keyClick(view.get(), Qt::Key_Down, Qt::ControlModifier | Qt::AltModifier);
        QApplication::clipboard()->setText("1\n2\n3");
        QTest::keyClick(view.get(), Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("1a\n2b\n3c"));
    }

    void readOnlyViewsMoveAndCopyButDoNotChange()
    {
        auto view = make("hello");
        view->setReadOnly(true);
        QTest::keyClicks(view.get(), "x");
        QTest::keyClick(view.get(), Qt::Key_Backspace);
        QTest::keyClick(view.get(), Qt::Key_Return);
        QTest::keyClick(view.get(), Qt::Key_Tab);
        QTest::keyClick(view.get(), Qt::Key_Delete);
        QApplication::clipboard()->setText("zzz");
        QTest::keyClick(view.get(), Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("hello"));
        QVERIFY(!view->isModified());
        QTest::keyClick(view.get(), Qt::Key_End, Qt::ShiftModifier);
        QCOMPARE(view->selectedText(), QString("hello"));
        QTest::keyClick(view.get(), Qt::Key_X, Qt::ControlModifier); // cut only copies
        QCOMPARE(QApplication::clipboard()->text(), QString("hello"));
        QCOMPARE(view->toPlainText(), QString("hello"));
        view->setReadOnly(false);
        QTest::keyClicks(view.get(), "!");
        QCOMPARE(view->toPlainText(), QString("!"));
    }

    void mouseSelectionIsWhatTheNextEditReplaces()
    {
        auto view = make("hello world");
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 0) - QPoint(2, 0));
        QTest::mouseMove(view->viewport(), cellCenter(*view, 0, 5) - QPoint(2, 0));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 0, 5) - QPoint(2, 0));
        QCOMPARE(shown(*view), QString("[hello] world"));
        QCOMPARE(view->session().selections().primary().end(), size_t(5)); // the session knows
        QTest::keyClicks(view.get(), "J");
        QCOMPARE(view->toPlainText(), QString("J world"));
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(shown(*view), QString("[hello] world")); // the selection comes back
    }

    void movingTheCaretWithTheMouseStartsANewUndoStep()
    {
        auto view = make("ab\ncd");
        QTest::keyClicks(view.get(), "1");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, cellCenter(*view, 1, 2) - QPoint(2, 0));
        QTest::keyClicks(view.get(), "2");
        QCOMPARE(view->toPlainText(), QString("1ab\ncd2"));
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(view->toPlainText(), QString("1ab\ncd"));
    }

    void middleClickPastesThePrimarySelection()
    {
        QClipboard *clipboard = QApplication::clipboard();
        if (!clipboard->supportsSelection())
            QSKIP("no primary selection on this platform");
        auto view = make("abc");
        clipboard->setText("XY", QClipboard::Selection);
        QTest::mouseClick(view->viewport(), Qt::MiddleButton, {}, cellCenter(*view, 0, 1) - QPoint(2, 0));
        QCOMPARE(view->toPlainText(), QString("aXYbc"));
    }

    void theCaretIsKeptInView()
    {
        QString text;
        for (int i = 0; i < 200; ++i)
            text += QString("line %1\n").arg(i);
        auto view = make(text, {400, 200});
        QCOMPARE(view->firstVisibleLine(), size_t(0));
        QTest::keyClick(view.get(), Qt::Key_End, Qt::ControlModifier);
        const size_t last = 200;
        QVERIFY(view->firstVisibleLine() + size_t(view->visibleLineCount()) > last);
        QTest::keyClick(view.get(), Qt::Key_Home, Qt::ControlModifier);
        QCOMPARE(view->firstVisibleLine(), size_t(0));
        for (int i = 0; i < 40; ++i)
            QTest::keyClick(view.get(), Qt::Key_Down);
        QVERIFY(view->firstVisibleLine() > 0);
        QVERIFY(view->firstVisibleLine() <= 40);
        QTest::keyClick(view.get(), Qt::Key_PageUp);
        QVERIFY(view->cursorPosition().line < 40);
        QTest::keyClick(view.get(), Qt::Key_PageDown);
        QTest::keyClick(view.get(), Qt::Key_PageDown);
        QVERIFY(view->cursorPosition().line > 40);
    }

    void typingFarToTheRightScrollsAndWidensTheRange()
    {
        auto view = make(QString(), {300, 120});
        QCOMPARE(view->horizontalScrollBar()->maximum(), 0);
        QTest::keyClicks(view.get(), QString(120, 'x'));
        QVERIFY(view->horizontalScrollBar()->maximum() > 0);
        QCOMPARE(view->horizontalScrollBar()->value(), view->horizontalScrollBar()->maximum());
        QTest::keyClick(view.get(), Qt::Key_Home);
        QCOMPARE(view->horizontalScrollBar()->value(), 0);
    }

    void pasteOfManyLinesWidensAndShowsTheEnd()
    {
        auto view = make();
        QApplication::clipboard()->setText(QString(300, 'y') + "\nz");
        QTest::keyClick(view.get(), Qt::Key_V, Qt::ControlModifier);
        QVERIFY(view->horizontalScrollBar()->maximum() > 0);
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{1, 1}));
    }

    void settingTextResetsEverything()
    {
        auto view = make("old");
        type(*view, "x");
        QSignalSpy modified(view.get(), &EditView::modifiedChanged);
        QSignalSpy text(view.get(), &EditView::textChanged);
        view->setPlainText("fresh");
        QCOMPARE(view->toPlainText(), QString("fresh"));
        QVERIFY(!view->isModified());
        QVERIFY(!view->session().buffer().canUndo());
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{0, 0}));
        QCOMPARE(modified.count(), 1);
        QCOMPARE(text.count(), 1);
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier); // nothing to undo, no crash
        QCOMPARE(view->toPlainText(), QString("fresh"));
    }

    void paintsCaretsOnlyWithFocus()
    {
        auto view = make("abc");
        view->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(view.get()));
        QVERIFY(view->hasFocus());
        const QPoint caretPoint = view->pointForCell(0, 1) + QPoint(0, view->lineHeight() / 2);
        view->setCursorPosition({0, 1});
        const QImage withFocus = view->viewport()->grab().toImage();
        const QColor text = view->palette().color(QPalette::Text);
        QCOMPARE(withFocus.pixelColor(caretPoint).rgb(), text.rgb());
        view->clearFocus();
        const QImage without = view->viewport()->grab().toImage();
        QVERIFY(without.pixelColor(caretPoint).rgb() != text.rgb());
    }

    void hugeSelectionsAndManyCaretsStayResponsive()
    {
        QString text;
        for (int i = 0; i < 2000; ++i)
            text += "x\n";
        auto view = make(text);
        for (int i = 0; i < 300; ++i)
            QTest::keyClick(view.get(), Qt::Key_Down, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(view->selections().size(), size_t(301));
        QElapsedTimer timer;
        timer.start();
        QTest::keyClick(view.get(), Qt::Key_A);
        QVERIFY2(timer.elapsed() < 500, "one keystroke with 301 carets is slow");
        QCOMPARE(view->toPlainText().count('a'), 301);
        view->grab();
    }
};

QTEST_MAIN(tst_EditView)
#include "tst_EditView.moc"
