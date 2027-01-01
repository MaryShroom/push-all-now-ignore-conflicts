#include "EditView.h"

#include <QApplication>
#include <QClipboard>
#include <QAction>
#include <QContextMenuEvent>
#include <QImage>
#include <QMenu>
#include <QMimeData>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTextCharFormat>
#include <QLineEdit>
#include <QVBoxLayout>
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

    // What an input method sends: text being composed, with its caret.
    static void compose(EditView &view, const QString &preedit, int cursor = -1)
    {
        QList<QInputMethodEvent::Attribute> attributes;
        attributes << QInputMethodEvent::Attribute(QInputMethodEvent::Cursor, cursor < 0 ? int(preedit.size()) : cursor, 1);
        QInputMethodEvent event(preedit, attributes);
        QApplication::sendEvent(&view, &event);
    }
    static void commit(EditView &view, const QString &text, int replaceFrom = 0, int replaceLength = 0,
                       const QString &preedit = {})
    {
        QInputMethodEvent event(preedit, {});
        event.setCommitString(text, replaceFrom, replaceLength);
        QApplication::sendEvent(&view, &event);
    }
    static QString japanese() { return QString::fromUtf8("\xE6\x97\xA5\xE6\x9C\xAC"); }      // two wide characters
    static QString kana() { return QString::fromUtf8("\xE3\x81\xAB\xE3\x81\xBB"); }         // two more

    template<class Condition>
    static bool waitUntil(Condition condition, int milliseconds = 10000)
    {
        QElapsedTimer timer;
        timer.start();
        while (!condition()) {
            if (timer.elapsed() > milliseconds)
                return false;
            QTest::qWait(5);
        }
        return true;
    }
    // The colors of all the text, as the view would draw it.
    static QList<QRgb> colorsOf(const EditView &view)
    {
        QList<QRgb> colors;
        const size_t size = view.rope().size();
        for (size_t i = 0; i < size; ++i)
            colors.push_back(view.syntaxColorAt(i).isValid() ? view.syntaxColorAt(i).rgb() : 0);
        return colors;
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

    void tabStaysInTheEditorWhateverElseCanTakeFocus()
    {
        QWidget window;
        auto *layout = new QVBoxLayout(&window);
        auto *before = new QLineEdit(&window);
        auto *view = new EditView(&window);
        auto *after = new QLineEdit(&window);
        layout->addWidget(before);
        layout->addWidget(view);
        layout->addWidget(after);
        window.resize(500, 300);
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        view->setPlainText("one\ntwo");
        view->setFocus();
        QTRY_VERIFY(view->hasFocus());
        QTest::keyClick(view, Qt::Key_Tab); // at the start: an indent
        QCOMPARE(view->toPlainText(), QString("    one\ntwo"));
        QVERIFY(view->hasFocus());
        QVERIFY(!after->hasFocus());
        QTest::keyClick(view, Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(view->toPlainText(), QString("one\ntwo"));
        QVERIFY(view->hasFocus());
        QVERIFY(!before->hasFocus());
    }
    void tabAndShiftTabIndentAndOutdentSeveralLines()
    {
        auto view = make("a\nb\n\nc");
        QTest::keyClick(view.get(), Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(view.get(), Qt::Key_Tab);
        QCOMPARE(view->toPlainText(), QString("    a\n    b\n\n    c"));
        QTest::keyClick(view.get(), Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(view->toPlainText(), QString("a\nb\n\nc"));
    }
    void enterAfterABraceIndentsInCodeFiles()
    {
        auto view = make();
        view->setFileName("main.cpp");
        view->setPlainText("if (true) {");
        QTest::keyClick(view.get(), Qt::Key_End);
        QTest::keyClick(view.get(), Qt::Key_Return);
        QCOMPARE(view->toPlainText(), QString("if (true) {\n    "));
        QTest::keyClicks(view.get(), "if (false) {");
        QTest::keyClick(view.get(), Qt::Key_Return);
        QTest::keyClicks(view.get(), "}");
        QCOMPARE(view->toPlainText(), QString("if (true) {\n    if (false) {\n    }"));
        QTest::keyClick(view.get(), Qt::Key_Return);
        QTest::keyClicks(view.get(), "}");
        QCOMPARE(view->toPlainText(), QString("if (true) {\n    if (false) {\n    }\n}"));
    }
    void enterBetweenBracesMakesALineForTheCloser()
    {
        auto view = make();
        view->setFileName("a.cpp");
        view->setPlainText("void f() {}");
        QTest::keyClick(view.get(), Qt::Key_End);
        QTest::keyClick(view.get(), Qt::Key_Left);
        QTest::keyClick(view.get(), Qt::Key_Return);
        QCOMPARE(view->toPlainText(), QString("void f() {\n    \n}"));
        QTest::keyClicks(view.get(), "return;");
        QCOMPARE(view->toPlainText(), QString("void f() {\n    return;\n}"));
    }
    void enterIsPlainInFilesThatAreNotCode()
    {
        auto view = make();
        view->setFileName("notes.txt");
        view->setPlainText("see (below");
        QTest::keyClick(view.get(), Qt::Key_End);
        QTest::keyClick(view.get(), Qt::Key_Return);
        QCOMPARE(view->toPlainText(), QString("see (below\n"));
        view->setFileName("Makefile"); // no suffix: unknown, so plain
        view->setPlainText("all: {");
        QTest::keyClick(view.get(), Qt::Key_End);
        QTest::keyClick(view.get(), Qt::Key_Return);
        QCOMPARE(view->toPlainText(), QString("all: {\n"));
    }
    void aFileKeepsItsOwnIndentUnit()
    {
        auto view = make();
        view->setFileName("a.cpp");
        view->setPlainText("f() {\n  x;\n  if (y) {\n    z;\n  }\n}\n");
        QCOMPARE(view->indentUnit(), QString("  "));
        view->setPlainText("f() {\n\tx;\n}\n");
        QCOMPARE(view->indentUnit(), QString("\t"));
        view->setPlainText("f() {\n        x;\n}\n"); // eight is a level here
        QCOMPARE(view->indentUnit(), QString("        "));
        view->setPlainText("no indentation at all\n"); // nothing to learn from: as it was
        QCOMPARE(view->indentUnit(), QString("        "));
        view->setPlainText("f() {\n    x;\n}\n");
        QCOMPARE(view->indentUnit(), QString("    "));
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
        QTest::keyClick(view.get(), Qt::Key_Backtab); // the text is indented by two, so that is a level
        QCOMPARE(view->toPlainText(), QString("  foo\n  "));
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

    // ---- input methods ----

    void composedTextIsShownButIsNotInTheDocument()
    {
        auto view = make("ab");
        view->setCursorPosition({0, 1});
        compose(*view, kana());
        QVERIFY(view->hasPreedit());
        QCOMPARE(view->preeditText(), kana());
        QCOMPARE(view->preeditOffset(), size_t(1));
        QCOMPARE(view->toPlainText(), QString("ab"));
        QVERIFY(!view->isModified());
        QVERIFY(!view->session().buffer().canUndo());
    }

    void aCommitTypesTheTextAndEndsTheComposition()
    {
        auto view = make("ab");
        view->setCursorPosition({0, 1});
        compose(*view, kana());
        commit(*view, japanese());
        QVERIFY(!view->hasPreedit());
        QCOMPARE(view->toPlainText(), QString("a") + japanese() + "b");
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{0, 3}));
        QVERIFY(view->isModified());
        view->undo();
        QCOMPARE(view->toPlainText(), QString("ab"));
    }

    void aCommitCanStartTheNextComposition()
    {
        auto view = make();
        compose(*view, kana());
        commit(*view, kana().left(1), 0, 0, kana().mid(1));
        QCOMPARE(view->toPlainText(), kana().left(1));
        QCOMPARE(view->preeditText(), kana().mid(1));
        QCOMPARE(view->preeditOffset(), view->toPlainText().toUtf8().size() * 1u);
    }

    void anEmptyEventCancelsTheComposition()
    {
        auto view = make("ab");
        compose(*view, kana());
        QInputMethodEvent empty;
        QApplication::sendEvent(view.get(), &empty);
        QVERIFY(!view->hasPreedit());
        QCOMPARE(view->toPlainText(), QString("ab"));
        QVERIFY(!view->isModified());
    }

    void composingHappensAtThePrimaryCaretAndACommitIsTypedAtEveryCaret()
    {
        auto view = make("a\nb\nc");
        view->setCursorPosition({0, 1});
        QTest::keyClick(view.get(), Qt::Key_Down, Qt::ControlModifier | Qt::AltModifier);
        QTest::keyClick(view.get(), Qt::Key_Down, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(view->selections().size(), size_t(3));
        compose(*view, kana());
        QCOMPARE(view->preeditOffset(), view->selections().primary().head);
        commit(*view, "X");
        QCOMPARE(view->toPlainText(), QString("aX\nbX\ncX"));
        QCOMPARE(view->selections().size(), size_t(3));
    }

    void composingOverASelectionReplacesIt()
    {
        auto view = make("one two three");
        view->select(4, 7);
        compose(*view, kana());
        QCOMPARE(view->toPlainText(), QString("one  three"));
        QCOMPARE(view->preeditOffset(), size_t(4));
        commit(*view, "2");
        QCOMPARE(view->toPlainText(), QString("one 2 three"));
    }

    void aCommitCanReplaceTextAroundTheCaret()
    {
        auto view = make("abcdef");
        view->setCursorPosition({0, 4});
        commit(*view, "X", -2, 3); // from c, three characters: cde
        QCOMPARE(view->toPlainText(), QString("abXf"));
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{0, 3}));
        // Positions count UTF-16 units, and a range past the text is cut to it.
        view->setPlainText(QString::fromUtf8("\xF0\x9F\x98\x80x"));
        view->setCursorPosition({0, 3});
        commit(*view, "Y", -3, 99);
        QCOMPARE(view->toPlainText(), QString("Y"));
    }

    void composedTextPushesTheRestOfTheLineAside()
    {
        // The same line drawn with the text composed and with it typed: apart from
        // the underline, the characters are in the same places.
        auto composing = make("ab");
        composing->clearFocus();
        composing->setCursorPosition({0, 1});
        auto typed = make(QString("a") + japanese().left(1) + "b");
        typed->clearFocus();
        // Focus is gone, so composing from here goes through the event directly.
        composing->setCursorPosition({0, 1});
        compose(*composing, japanese().left(1));
        QVERIFY(composing->hasPreedit());
        const QImage a = composing->viewport()->grab().toImage();
        const QImage b = typed->viewport()->grab().toImage();
        const int glyphRows = composing->lineHeight() * 6 / 10;
        const int from = composing->gutterWidth();
        for (int y = 0; y < glyphRows; ++y)
            for (int x = from; x < a.width(); ++x)
                QVERIFY2(a.pixel(x, y) == b.pixel(x, y), qPrintable(QString("pixel %1,%2 differs").arg(x).arg(y)));
        // And the composed part is underlined.
        int underlined = 0;
        for (int y = glyphRows; y < composing->lineHeight(); ++y)
            for (int x = from; x < a.width(); ++x)
                underlined += a.pixel(x, y) != b.pixel(x, y);
        QVERIFY(underlined > 0);
    }

    void composedTextWithFormatsDrawsOnlyWhatItIsToldTo()
    {
        auto view = make("ab");
        view->clearFocus();
        view->setCursorPosition({0, 1});
        QTextCharFormat plain; // no underline, but a background
        plain.setBackground(QBrush(Qt::red));
        QList<QInputMethodEvent::Attribute> attributes;
        attributes << QInputMethodEvent::Attribute(QInputMethodEvent::TextFormat, 0, 1, plain);
        QInputMethodEvent event(japanese().left(1), attributes);
        QApplication::sendEvent(view.get(), &event);
        const QImage image = view->viewport()->grab().toImage();
        const QPoint inside = view->pointForCell(0, 1) + QPoint(1, 1);
        QVERIFY(image.pixelColor(inside).red() > 200);
        QVERIFY(image.pixelColor(inside).green() < 60);
        // The cell after the wide character is not.
        const QPoint after = view->pointForCell(0, 3) + QPoint(1, 1);
        QVERIFY(image.pixelColor(after) != QColor(Qt::red));
    }

    void theComposedTextHasTheCaretAndTheOrdinaryOneIsHidden()
    {
        auto view = make("ab");
        view->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(view.get()));
        view->setCursorPosition({0, 1});
        const QColor text = view->palette().color(QPalette::Text);
        const QPoint start = view->pointForCell(0, 1) + QPoint(0, 1);
        // The input method hides its caret (length 0): nothing is drawn where the text began.
        QList<QInputMethodEvent::Attribute> attributes;
        attributes << QInputMethodEvent::Attribute(QInputMethodEvent::Cursor, 0, 0);
        QInputMethodEvent hidden(japanese(), attributes);
        QApplication::sendEvent(view.get(), &hidden);
        QVERIFY(view->hasFocus());
        QVERIFY(view->viewport()->grab().toImage().pixelColor(start).rgb() != text.rgb());
        // With it at the end, it is drawn there, two cells per character on.
        compose(*view, japanese());
        const QPoint end = view->pointForCell(0, 5) + QPoint(0, 1);
        QCOMPARE(view->viewport()->grab().toImage().pixelColor(end).rgb(), text.rgb());
    }

    void selectionsAfterTheComposedTextMoveAsideToo()
    {
        // "c" is selected, after the place where text is being composed.
        auto composing = make("abcd");
        composing->clearFocus();
        SelectionSet two(Selection{2, 3, std::nullopt});
        two.add(Selection{1, 1, std::nullopt}, true);
        composing->setSelections(two);
        QCOMPARE(composing->selections().primary().head, size_t(1));
        compose(*composing, japanese().left(1));
        // The same, typed: the wide character is three bytes, so "c" is at 5..6.
        auto typed = make(QString("a") + japanese().left(1) + "bcd");
        typed->clearFocus();
        typed->select(5, 6);
        const QImage a = composing->viewport()->grab().toImage();
        const QImage b = typed->viewport()->grab().toImage();
        const int glyphRows = composing->lineHeight() * 6 / 10;
        for (int y = 0; y < glyphRows; ++y)
            for (int x = composing->gutterWidth(); x < a.width(); ++x)
                QVERIFY2(a.pixel(x, y) == b.pixel(x, y), qPrintable(QString("pixel %1,%2 differs").arg(x).arg(y)));
    }

    void keysAndClicksFlushWhatIsBeingComposed()
    {
        auto view = make("ab");
        view->setCursorPosition({0, 1});
        compose(*view, kana());
        QTest::keyClick(view.get(), Qt::Key_Right); // the input method did not want it
        QVERIFY(!view->hasPreedit());
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{0, 2}));

        compose(*view, kana());
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(view->gutterWidth() + 6, 4));
        QVERIFY(!view->hasPreedit());
        QCOMPARE(view->toPlainText(), QString("ab"));
    }

    void aModifierKeyAloneDoesNotEndTheComposition()
    {
        auto view = make("ab");
        compose(*view, kana());
        QTest::keyClick(view.get(), Qt::Key_Shift);
        QTest::keyClick(view.get(), Qt::Key_Control);
        QVERIFY(view->hasPreedit());
    }

    void loadingTextAndLosingFocusDropWhatIsBeingComposed()
    {
        auto view = make("ab");
        compose(*view, kana());
        view->setPlainText("zz");
        QVERIFY(!view->hasPreedit());
        compose(*view, kana());
        QFocusEvent out(QEvent::FocusOut); // clearFocus() sends none while the window is not the active one
        QApplication::sendEvent(view.get(), &out);
        QVERIFY(!view->hasPreedit());
        QCOMPARE(view->toPlainText(), QString("zz"));
    }

    void aReadOnlyViewIgnoresInputMethods()
    {
        auto view = make("ab");
        view->setReadOnly(true);
        compose(*view, kana());
        QVERIFY(!view->hasPreedit());
        commit(*view, "x");
        QCOMPARE(view->toPlainText(), QString("ab"));
        QCOMPARE(view->inputMethodQuery(Qt::ImEnabled).toBool(), false);
    }

    void theInputMethodCanAskWhereTheCaretIsAndWhatIsAroundIt()
    {
        auto view = make("first\nsecond line\nthird");
        view->setCursorPosition({1, 3});
        QCOMPARE(view->inputMethodQuery(Qt::ImEnabled).toBool(), true);
        QCOMPARE(view->inputMethodQuery(Qt::ImSurroundingText).toString(), QString("second line"));
        QCOMPARE(view->inputMethodQuery(Qt::ImCursorPosition).toInt(), 3);
        QCOMPARE(view->inputMethodQuery(Qt::ImAnchorPosition).toInt(), 3);
        QCOMPARE(view->inputMethodQuery(Qt::ImTextBeforeCursor, 2).toString(), QString("ec"));
        QCOMPARE(view->inputMethodQuery(Qt::ImTextAfterCursor, 4).toString(), QString("ond "));
        view->select(7, 12); // "econd" ("first\n" is 6 bytes)
        QCOMPARE(view->inputMethodQuery(Qt::ImCurrentSelection).toString(), QString("econd"));
        QCOMPARE(view->inputMethodQuery(Qt::ImAnchorPosition).toInt(), 1);
        QCOMPARE(view->inputMethodQuery(Qt::ImCursorPosition).toInt(), 6);
        // The rectangle is where the cell is, in the widget's coordinates.
        view->setCursorPosition({1, 3});
        const QRect rect = view->inputMethodQuery(Qt::ImCursorRectangle).toRect();
        const QPoint cell = view->pointForCell(1, 3) + view->viewport()->pos();
        QCOMPARE(rect.topLeft(), cell);
        QCOMPARE(rect.height(), view->lineHeight());
        // Through the invokable form too, the way the platform asks.
        QVariant answer;
        QVERIFY(QMetaObject::invokeMethod(view.get(), "inputMethodQuery", Q_RETURN_ARG(QVariant, answer),
                                          Q_ARG(Qt::InputMethodQuery, Qt::ImTextBeforeCursor), Q_ARG(QVariant, 1)));
        QCOMPARE(answer.toString(), QString("c"));
    }

    void theCandidateWindowFollowsTheCaretInsideTheComposition()
    {
        auto view = make("ab");
        view->setCursorPosition({0, 1});
        const QRect before = view->inputMethodQuery(Qt::ImCursorRectangle).toRect();
        compose(*view, kana(), 1); // caret after the first wide character: two cells on
        const QRect middle = view->inputMethodQuery(Qt::ImCursorRectangle).toRect();
        QCOMPARE(middle.x() - before.x(), qRound(2 * view->cellWidth()));
        compose(*view, kana()); // at the end: four cells on
        const QRect end = view->inputMethodQuery(Qt::ImCursorRectangle).toRect();
        QCOMPARE(end.x() - before.x(), qRound(4 * view->cellWidth()));
    }

    void inputMethodQueriesSurviveASelectionOutsideTheCaretLine()
    {
        // Select all: the caret is on the last line, the anchor is far above it.
        // This used to throw (Rope::utf16Distance) when an input method asked.
        auto view = make("first line\nsecond \xc3\xa9 line\nthird");
        view->session().selectAll();
        view->setSelections(view->session().selections());
        const QString text = view->inputMethodQuery(Qt::ImSurroundingText).toString();
        QCOMPARE(text, QString("third"));
        QCOMPARE(view->inputMethodQuery(Qt::ImCursorPosition).toInt(), 5);
        QCOMPARE(view->inputMethodQuery(Qt::ImAnchorPosition).toInt(), 0); // before the window
        QCOMPARE(view->inputMethodQuery(Qt::ImCurrentSelection).toString(),
                 QString("first line\nsecond \u00e9 line\nthird"));
        // The other way round: the caret at the top, the anchor below it.
        view->setSelections(SelectionSet(Selection{size_t(view->toPlainText().toUtf8().size()), 0, std::nullopt}));
        QCOMPARE(view->inputMethodQuery(Qt::ImSurroundingText).toString(), QString("first line"));
        QCOMPARE(view->inputMethodQuery(Qt::ImCursorPosition).toInt(), 0);
        QCOMPARE(view->inputMethodQuery(Qt::ImAnchorPosition).toInt(), 10); // after the window
        view->inputMethodQuery(Qt::ImTextBeforeCursor, 5);
        view->inputMethodQuery(Qt::ImTextAfterCursor, 5);
    }

    void aHugeSelectionIsNotHandedToTheInputMethod()
    {
        auto view = make(QString("x").repeated(300 * 1024) + "\nend");
        view->session().selectAll();
        view->setSelections(view->session().selections());
        QVERIFY(view->inputMethodQuery(Qt::ImCurrentSelection).toString().isEmpty());
        QVERIFY(view->inputMethodQuery(Qt::ImCursorPosition).toInt() >= 0);
    }

    void selectAllAndCopyFromTheMenuDoNotThrowWithAnInputMethodAskingAfterwards()
    {
        auto view = make("one\ntwo\nthree");
        std::unique_ptr<QMenu> menu(view->createContextMenu());
        menuAction(menu.get(), "selectAllAction")->trigger();
        view->inputMethodQuery(Qt::ImQueryAll);
        menu.reset(view->createContextMenu());
        menuAction(menu.get(), "copyAction")->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QString("one\ntwo\nthree"));
        view->inputMethodQuery(Qt::ImSurroundingText);
    }

    static QAction *menuAction(QMenu *menu, const char *name)
    {
        return menu->findChild<QAction *>(name);
    }

    void theContextMenuEnablesWhatApplies()
    {
        auto view = make("hello world");
        QApplication::clipboard()->setText("clip");
        {
            std::unique_ptr<QMenu> menu(view->createContextMenu());
            QVERIFY(!menuAction(menu.get(), "cutAction")->isEnabled());  // nothing selected
            QVERIFY(!menuAction(menu.get(), "copyAction")->isEnabled());
            QVERIFY(!menuAction(menu.get(), "deleteAction")->isEnabled());
            QVERIFY(menuAction(menu.get(), "pasteAction")->isEnabled());
            QVERIFY(menuAction(menu.get(), "selectAllAction")->isEnabled());
            QVERIFY(!menuAction(menu.get(), "undoAction")->isEnabled()); // nothing to undo
            QVERIFY(!menuAction(menu.get(), "redoAction")->isEnabled());
        }
        view->session().selectAll();
        type(*view, "x"); // now there is something to undo
        view->undo();
        view->session().selectAll();
        {
            std::unique_ptr<QMenu> menu(view->createContextMenu());
            QVERIFY(menuAction(menu.get(), "cutAction")->isEnabled());
            QVERIFY(menuAction(menu.get(), "copyAction")->isEnabled());
            QVERIFY(menuAction(menu.get(), "deleteAction")->isEnabled());
            QVERIFY(menuAction(menu.get(), "undoAction")->isEnabled() == false);
            QVERIFY(menuAction(menu.get(), "redoAction")->isEnabled());
        }
        view->setReadOnly(true);
        {
            std::unique_ptr<QMenu> menu(view->createContextMenu());
            QVERIFY(menuAction(menu.get(), "copyAction")->isEnabled());
            QVERIFY(menuAction(menu.get(), "selectAllAction")->isEnabled());
            for (const char *name : {"cutAction", "pasteAction", "deleteAction", "undoAction", "redoAction"})
                QVERIFY2(!menuAction(menu.get(), name)->isEnabled(), name);
        }
    }

    void theContextMenuActionsDoTheirJob()
    {
        auto view = make("hello world");
        view->session().selectAll();
        std::unique_ptr<QMenu> menu(view->createContextMenu());
        menuAction(menu.get(), "copyAction")->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QString("hello world"));
        menuAction(menu.get(), "cutAction")->trigger();
        QCOMPARE(view->toPlainText(), QString());
        QApplication::clipboard()->setText("abc");
        menu.reset(view->createContextMenu());
        menuAction(menu.get(), "pasteAction")->trigger();
        QCOMPARE(view->toPlainText(), QString("abc"));
        menu.reset(view->createContextMenu());
        menuAction(menu.get(), "selectAllAction")->trigger();
        QCOMPARE(view->selectedText(), QString("abc"));
        menu.reset(view->createContextMenu());
        menuAction(menu.get(), "deleteAction")->trigger();
        QCOMPARE(view->toPlainText(), QString());
        menu.reset(view->createContextMenu());
        menuAction(menu.get(), "undoAction")->trigger();
        QCOMPARE(view->toPlainText(), QString("abc"));
        menu.reset(view->createContextMenu());
        menuAction(menu.get(), "redoAction")->trigger();
        QCOMPARE(view->toPlainText(), QString());
    }

    void rightClickPlacesTheCaretUnlessItIsInTheSelection()
    {
        auto view = make("hello world");
        const QPoint at = view->pointForCell(0, 8) + QPoint(2, view->lineHeight() / 2);
        QContextMenuEvent outside(QContextMenuEvent::Mouse, at, view->viewport()->mapToGlobal(at));
        QApplication::sendEvent(view->viewport(), &outside);
        QCOMPARE(view->session().selections().primary().head, size_t(8));
        QVERIFY(QApplication::activePopupWidget() || view->findChild<QMenu *>());
        for (QMenu *menu : view->findChildren<QMenu *>())
            menu->close();

        // Inside a selection the selection stays, so Cut and Copy act on it.
        view->setSelections(SelectionSet(Selection{6, 11, std::nullopt}));
        QContextMenuEvent inside(QContextMenuEvent::Mouse, at, view->viewport()->mapToGlobal(at));
        QApplication::sendEvent(view->viewport(), &inside);
        QCOMPARE(view->selectedText(), QString("world"));
        for (QMenu *menu : view->findChildren<QMenu *>())
            menu->close();

        // Outside it, the selection goes.
        const QPoint start = view->pointForCell(0, 1) + QPoint(2, view->lineHeight() / 2);
        QContextMenuEvent elsewhere(QContextMenuEvent::Mouse, start, view->viewport()->mapToGlobal(start));
        QApplication::sendEvent(view->viewport(), &elsewhere);
        QCOMPARE(view->selectedText(), QString());
        QCOMPARE(view->session().selections().primary().head, size_t(1));
        for (QMenu *menu : view->findChildren<QMenu *>())
            menu->close();
    }

    void theMenuKeyOpensTheMenuAndKeepsTheCaret()
    {
        auto view = make("hello");
        view->setCursorPosition({0, 3});
        QContextMenuEvent event(QContextMenuEvent::Keyboard, QPoint(), QPoint());
        QApplication::sendEvent(view->viewport(), &event);
        QCOMPARE(view->session().selections().primary().head, size_t(3));
        QVERIFY(!view->findChildren<QMenu *>().isEmpty());
        for (QMenu *menu : view->findChildren<QMenu *>())
            menu->close();
    }

    void theScrollWidthOfAVeryLongLineBecomesExactAfterTheEdit()
    {
        // 30000 wide characters: 90000 bytes but 60000 columns. Right after an
        // edit the byte count stands in for the width; then the exact one arrives.
        auto view = make(QString(30000, QChar(0x6F22)) + "\nshort");
        const int exact = view->horizontalScrollBar()->maximum();
        QTest::keyClick(view.get(), Qt::Key_X);
        const int estimate = view->horizontalScrollBar()->maximum();
        QVERIFY(estimate > exact); // the estimate overshoots
        // The typed character adds one column (a few pixels) to the exact width.
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(view->horizontalScrollBar()->maximum() - exact) < 40, 5000);
        QVERIFY(view->horizontalScrollBar()->maximum() < estimate);
    }

    void aLineOfTabsGetsItsRealWidthAfterTheEdit()
    {
        // 70000 tabs are 70000 bytes but 280000 columns: the estimate is too small.
        auto view = make(QString(70000, QLatin1Char('\t')) + "\nshort");
        const int exact = view->horizontalScrollBar()->maximum();
        QTest::keyClick(view.get(), Qt::Key_X);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(view->horizontalScrollBar()->maximum() - exact) < 40, 5000);
        QVERIFY(exact > 100000);
    }

    void aVeryLongLineIsOnlyReportedNearTheCaret()
    {
        auto view = make(QString(100000, 'x') + "\nshort");
        view->setCursorPosition({0, 50000});
        const QString around = view->inputMethodQuery(Qt::ImSurroundingText).toString();
        QVERIFY(around.size() < 10000);
        const int cursor = view->inputMethodQuery(Qt::ImCursorPosition).toInt();
        QVERIFY(cursor > 0 && cursor < around.size());
        // Replacing around the caret still lands in the right place.
        commit(*view, "Y", -1, 1);
        QCOMPARE(view->toPlainText().count('Y'), 1);
        QCOMPARE(view->toPlainText().indexOf('Y'), 49999);
        QCOMPARE(view->toPlainText().size(), 100000 + 1 + 5);
    }

    void anEmojiCommitsAsOneCharacter()
    {
        auto view = make("ab");
        view->setCursorPosition({0, 1});
        commit(*view, QString::fromUtf8("\xF0\x9F\x98\x80"));
        QCOMPARE(view->cursorPosition(), (EditView::CursorPosition{0, 3}));
        QTest::keyClick(view.get(), Qt::Key_Backspace);
        QCOMPARE(view->toPlainText(), QString("ab"));
    }

    // ---- current line ----

    void theCaretsLineIsTintedAndItsNumberIsDarker()
    {
        auto view = make("one\ntwo\nthree\n");
        view->setCaretVisible(false);
        view->setCursorPosition({1, 0});
        auto tinted = [&](int line) {
            const QImage image = view->viewport()->grab().toImage();
            const QPoint inside = view->pointForCell(size_t(line), 40) + QPoint(0, 2); // empty space on the line
            return image.pixelColor(inside) != view->palette().color(QPalette::Base);
        };
        QVERIFY(!tinted(0));
        QVERIFY(tinted(1));
        QVERIFY(!tinted(2));
        view->setCursorPosition({2, 1});
        QVERIFY(!tinted(1));
        QVERIFY(tinted(2));
        // Only the primary caret counts.
        view->setCursorPosition({0, 0});
        QTest::keyClick(view.get(), Qt::Key_Down, Qt::ControlModifier | Qt::AltModifier);
        QVERIFY(tinted(1));
        QVERIFY(!tinted(0));
        view->setHighlightCurrentLine(false);
        QVERIFY(!tinted(1));
    }

    // ---- syntax highlighting ----

    void aFileNameTurnsHighlightingOnAndOff()
    {
        auto view = make("int x = 1;\nreturn x;\n");
        QCOMPARE(view->languageName(), QString());
        view->setFileName("main.c");
        QCOMPARE(view->languageName(), QString("c"));
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid(); }));
        view->setFileName("main.cpp");
        QCOMPARE(view->languageName(), QString("cpp"));
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid(); }));
        view->setFileName("notes.txt");
        QCOMPARE(view->languageName(), QString());
        QVERIFY(!view->syntaxColorAt(0).isValid());
    }

    void colorsFollowTheCode()
    {
        auto view = make("int x = 1; // note\nreturn x;\n");
        view->setFileName("a.c");
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid(); }));
        const QColor type = view->syntaxColorAt(0);                 // int
        const QColor keyword = view->syntaxColorAt(19);             // return
        const QColor number = view->syntaxColorAt(8);               // 1
        const QColor comment = view->syntaxColorAt(12);             // // note
        QVERIFY(keyword.isValid() && number.isValid() && comment.isValid());
        QVERIFY(type != keyword);
        QVERIFY(number != comment);
        QVERIFY(!view->syntaxColorAt(4).isValid()); // x is plain
        QCOMPARE(view->syntaxColorAt(13), comment);
    }

    void typingKeepsTheColorsWhereTheyAreAndThenCatchesUp()
    {
        auto view = make("return 1;\n");
        view->setFileName("a.c");
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid(); }));
        const QColor keyword = view->syntaxColorAt(0);
        view->setCursorPosition({0, 0});
        QTest::keyClick(view.get(), Qt::Key_Return); // everything moves down a line
        // At once, with no round trip to the worker: "return" is still colored, one line down.
        QCOMPARE(view->syntaxColorAt(1), keyword);
        QVERIFY(!view->syntaxColorAt(0).isValid());
        // Type a comment in front of it; later it is all comment.
        view->setCursorPosition({0, 0});
        typeText(*view, "// ");
        QVERIFY(waitUntil([&] {
            return view->syntaxColorAt(0).isValid() && view->syntaxColorAt(0) != keyword &&
                   view->syntaxColorAt(2) == view->syntaxColorAt(0);
        }));
        QCOMPARE(view->syntaxColorAt(4), keyword); // the next line is code again
    }

    void editingThenUndoingEndsUpWithTheColorsOfAFreshLoad()
    {
        const QString original = "int main() {\n    return 0;\n}\n";
        auto view = make(original);
        view->setFileName("a.cpp");
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid(); }));
        view->setCursorPosition({1, 4});
        typeText(*view, "if (x) /* c */ ");
        QTest::keyClick(view.get(), Qt::Key_Return);
        view->selectAll();
        typeText(*view, "class A { int f() { return 1; } };");
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(view.get(), Qt::Key_Z, Qt::ControlModifier);
        auto fresh = make(view->toPlainText());
        fresh->setFileName("a.cpp");
        QVERIFY(waitUntil([&] { return colorsOf(*view) == colorsOf(*fresh) && view->syntaxColorAt(0).isValid(); }));
        // And all the way back.
        for (int i = 0; i < 100; ++i)
            view->undo();
        QCOMPARE(view->toPlainText(), original);
        auto original_ = make(original);
        original_->setFileName("a.cpp");
        QVERIFY(waitUntil([&] { return colorsOf(*view) == colorsOf(*original_) && view->syntaxColorAt(0).isValid(); }));
    }

    void loadingNewTextStartsOver()
    {
        auto view = make("int a;\n");
        view->setFileName("a.c");
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid(); }));
        view->setPlainText("// only a comment\n");
        // The whole comment gets one color; the answer for the old text may still be on its way.
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid() && view->syntaxColorAt(0) == view->syntaxColorAt(10); }));
        QCOMPARE(view->syntaxColorAt(0), view->syntaxColorAt(10));
    }

    void colorsOfALongFileFollowTheScrolling()
    {
        QString text;
        for (int i = 0; i < 5000; ++i)
            text += QString("int v%1 = %1; // line\n").arg(i);
        auto view = make(text);
        view->setFileName("a.c");
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid(); }));
        // Far from the top nothing has been asked for yet.
        const size_t far = view->rope().lineStart(4000);
        QVERIFY(!view->syntaxColorAt(far).isValid());
        view->verticalScrollBar()->setValue(3990);
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(far).isValid(); }));
    }

    void colorsAreDrawn()
    {
        auto view = make("int f() { return 1; return 2; return 3; }\n");
        view->setCaretVisible(false); // it is drawn in the text color
        const QColor plainText = view->palette().color(QPalette::Text);
        const QImage before = view->viewport()->grab().toImage();
        view->setFileName("a.c");
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid(); }));
        const QColor keyword = view->syntaxColorAt(10); // "return"
        QVERIFY(keyword.isValid());
        auto closeTo = [](const QColor &a, const QColor &b) {
            return std::abs(a.red() - b.red()) < 30 && std::abs(a.green() - b.green()) < 30 &&
                   std::abs(a.blue() - b.blue()) < 30;
        };
        auto count = [&](const QImage &image, const QColor &color) {
            int n = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = view->gutterWidth(); x < image.width(); ++x) // not the line numbers
                    n += closeTo(image.pixelColor(x, y), color);
            return n;
        };
        QVERIFY(count(before, plainText) > 20);
        const QImage after = view->viewport()->grab().toImage();
        QVERIFY(count(after, keyword) > 20);
        QVERIFY(count(after, plainText) < count(before, plainText) / 2); // most of it changed color
    }

    // ---- git change marks ----

    // One entry per line: A (added) or M (modified) or . for none, with "v"
    // before it if lines were removed just above, and "^" after it if just below.
    static QString marksOf(const EditView &view)
    {
        QString out;
        const size_t lines = view.rope().lineCount();
        for (size_t line = 0; line < lines; ++line) {
            const auto mark = view.gutterMarkFor(line);
            if (mark.deletedAbove)
                out += 'v';
            out += !mark.bar.isValid() ? '.' : (mark.bar.blue() > mark.bar.green() ? 'M' : 'A');
            if (mark.deletedBelow)
                out += '^';
        }
        return out;
    }
    // Delivered without running the event loop, so no worker result can arrive in between.
    static void press(EditView &view, int key, Qt::KeyboardModifiers mods = {})
    {
        QKeyEvent event(QEvent::KeyPress, key, mods);
        QApplication::sendEvent(&view, &event);
    }

    void changeMarksFollowTheBase()
    {
        auto view = make("a\nB\nc\nnew\nd\n");
        QCOMPARE(marksOf(*view), QString("......")); // no base: no marks
        view->setChangeBase(QString("a\nb\nc\nd\ne\n"));
        // b changed, a line was added, e was removed (above the empty last line)
        QTRY_COMPARE(marksOf(*view), QString(".M.A.v."));
    }

    void changeMarksForDeletionAtTheEnd()
    {
        auto view = make("a");
        view->setChangeBase(QString("a\nb"));
        QTRY_COMPARE(marksOf(*view), QString(".^"));
    }

    void noBaseOrAnUnchangedTextHasNoMarks()
    {
        auto view = make("a\nb\n");
        view->setChangeBase(QString("a\nb\n"));
        QTest::qWait(100);
        QCOMPARE(marksOf(*view), QString("..."));
        view->setChangeBase(QString("zzz\n"));
        QTRY_VERIFY(marksOf(*view) != QString("..."));
        view->setChangeBase(std::nullopt);
        QCOMPARE(marksOf(*view), QString("...")); // gone at once
        QTest::qWait(100);
        QCOMPARE(marksOf(*view), QString("..."));
    }

    void changeMarksFollowEditsAtOnce()
    {
        auto view = make("a\nb\nc\nDD\n");
        view->setChangeBase(QString("a\nb\nc\nd\n"));
        QTRY_COMPARE(marksOf(*view), QString("...M."));
        // A new first line pushes the mark down before the comparison has run.
        press(*view, Qt::Key_Return);
        QCOMPARE(marksOf(*view), QString("....M."));
        press(*view, Qt::Key_Backspace);
        QCOMPARE(marksOf(*view), QString("...M."));
        // The settled answer is the same.
        QTest::qWait(100);
        QCOMPARE(marksOf(*view), QString("...M."));
    }

    void changeMarksGrowWhenTypingInAnAddedLine()
    {
        auto view = make("a\nx\nb\n");
        view->setChangeBase(QString("a\nb\n"));
        QTRY_COMPARE(marksOf(*view), QString(".A.."));
        press(*view, Qt::Key_Down);
        press(*view, Qt::Key_End);
        press(*view, Qt::Key_Return);
        QCOMPARE(marksOf(*view), QString(".AA.."));
        QTest::qWait(100);
        QCOMPARE(marksOf(*view), QString(".AA.."));
    }

    void changeMarksFollowUndo()
    {
        auto view = make("a\nb\n");
        view->setChangeBase(QString("a\nb\n"));
        press(*view, Qt::Key_Down);
        type(*view, "z");
        QTRY_COMPARE(marksOf(*view), QString(".M."));
        view->undo();
        QTRY_COMPARE(marksOf(*view), QString("..."));
        view->redo();
        QTRY_COMPARE(marksOf(*view), QString(".M."));
    }

    void anOldBaseDoesNotWinOverANewOne()
    {
        auto view = make("x\n");
        view->setChangeBase(QString("x\n")); // no marks for this one
        view->setChangeBase(QString("y\n")); // right away replaced
        QTRY_COMPARE(marksOf(*view), QString("M."));
        view->setChangeBase(QString("x\n"));
        QTRY_COMPARE(marksOf(*view), QString(".."));
    }

    void setPlainTextRecomputesAgainstTheBase()
    {
        auto view = make("a\n");
        view->setChangeBase(QString("a\n"));
        view->setPlainText("a\nb\n");
        QTRY_COMPARE(marksOf(*view), QString(".A."));
    }

    void destroyingWhileTheComparisonRuns()
    {
        QString big;
        for (int i = 0; i < 100000; ++i)
            big += QString("line %1\n").arg(i);
        for (int round = 0; round < 5; ++round) {
            auto view = make(big + "x");
            view->setChangeBase(big);
            view.reset(); // joins the worker; must not crash or hang
        }
    }

    void marksArePaintedInTheGutter()
    {
        auto view = make("a\nb\n");
        view->setCaretVisible(false);
        view->setChangeBase(QString("a\n"));
        QTRY_COMPARE(marksOf(*view), QString(".A."));
        const QImage image = view->viewport()->grab().toImage();
        const int lh = view->lineHeight();
        const QColor bar = view->gutterMarkFor(1).bar;
        QCOMPARE(image.pixelColor(1, lh + lh / 2), bar);
        QVERIFY(image.pixelColor(1, lh / 2) != bar);
    }

    // ---- folding ----

    static std::vector<FoldRange> rangesOf(const EditView &view) { return view.foldRanges(); }

    void textFoldsByIndentation()
    {
        auto view = make("a\n  b\n  c\nd\ne\n");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 2}}));
        view->setPlainText("x\n  y\nz\n  w\n");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 1}, {2, 3}}));
    }

    void cAndCppFoldBySyntax()
    {
        auto view = make("int f(int a) {\n"        // 0
                         "    if (a) {\n"           // 1
                         "        return 1;\n"      // 2
                         "    } else {\n"           // 3
                         "        return 2;\n"      // 4
                         "    }\n"                  // 5
                         "}\n"                      // 6
                         "struct S\n"               // 7
                         "{\n"                      // 8
                         "    int x;\n"             // 9
                         "};\n"                     // 10
                         "/* one\n"                 // 11
                         "   two */\n"              // 12
                         "int g() { return 0; }\n"); // 13: nothing to fold
        view->setFileName("a.c");
        // The if block stops short of "} else {", which opens the next block;
        // the brace of the struct is alone on its line, so the struct's line is its header.
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 6}, {1, 2}, {3, 5}, {7, 10}, {11, 12}}));
    }

    void preprocessorBlocksAndCasesFold()
    {
        auto view = make("#ifdef X\n"   // 0
                         "int a;\n"
                         "#endif\n"     // 2
                         "void f(int v) {\n" // 3
                         "    switch (v) {\n"     // 4
                         "    case 1:\n"           // 5
                         "        v++;\n"
                         "        break;\n"
                         "    default:\n"          // 8
                         "        break;\n"
                         "    }\n"                 // 10
                         "}\n");                   // 11
        view->setFileName("a.cpp");
        QTRY_VERIFY(!rangesOf(*view).empty());
        const auto ranges = rangesOf(*view);
        auto has = [&](size_t h, size_t l) { return std::find(ranges.begin(), ranges.end(), FoldRange{h, l}) != ranges.end(); };
        QVERIFY(has(0, 2));   // #ifdef .. #endif
        QVERIFY(has(3, 11));  // the function
        QVERIFY(has(4, 10));  // the switch
        QVERIFY(has(5, 7));   // case 1: its lines
    }

    void foldedLinesAreSkippedByTheCaret()
    {
        auto view = make("a\n  b\n  c\nd\ne\n");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 2}}));
        view->toggleFold(0);
        QCOMPARE(view->foldMap().folds(), (std::vector<FoldRange>{{0, 2}}));
        QTest::keyClick(view.get(), Qt::Key_Down);
        QCOMPARE(view->rope().lineOfOffset(view->selections().primary().head), size_t(3));
        QTest::keyClick(view.get(), Qt::Key_Up);
        QCOMPARE(view->rope().lineOfOffset(view->selections().primary().head), size_t(0));
        QTest::keyClick(view.get(), Qt::Key_PageDown);
        QCOMPARE(view->rope().lineOfOffset(view->selections().primary().head), size_t(5)); // the empty last line
    }

    void shortcutsFoldAndUnfoldAroundTheCaret()
    {
        auto view = make("a\n  b\n  c\nd\n");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 2}}));
        QTest::keyClick(view.get(), Qt::Key_Down); // on b
        QTest::keyClick(view.get(), Qt::Key_BraceLeft, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(view->isFolded(0));
        QCOMPARE(view->rope().lineOfOffset(view->selections().primary().head), size_t(0)); // moved out
        QTest::keyClick(view.get(), Qt::Key_BraceRight, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(!view->isFolded(0));
    }

    void foldsFollowEditsAbove()
    {
        auto view = make("x\na\n  b\n  c\nd\n");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{1, 3}}));
        view->toggleFold(1);
        // A line break at the very start pushes everything down. No event loop runs
        // here, so this is the view's own bookkeeping and not a new answer from the worker.
        press(*view, Qt::Key_Return);
        QVERIFY(view->isFolded(2));
        QVERIFY(!view->isFolded(1));
        QCOMPARE(rangesOf(*view), (std::vector<FoldRange>{{2, 4}}));
        press(*view, Qt::Key_Backspace);
        QVERIFY(view->isFolded(1));
        QCOMPARE(rangesOf(*view), (std::vector<FoldRange>{{1, 3}}));
        QTest::qWait(100);
        QVERIFY(view->isFolded(1)); // and the worker agrees
        QCOMPARE(rangesOf(*view), (std::vector<FoldRange>{{1, 3}}));
    }

    void typingOnAFoldedHeaderKeepsTheFold()
    {
        auto view = make("a\n  b\n  c\nd\n");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 2}}));
        view->toggleFold(0);
        QTest::keyClick(view.get(), Qt::Key_End);
        type(*view, "z");
        QVERIFY(view->isFolded(0));
        QTest::qWait(100);
        QVERIFY(view->isFolded(0));
        QCOMPARE(view->toPlainText(), QString("az\n  b\n  c\nd\n"));
    }

    void aLineBreakInAFoldedHeaderOpensTheFold()
    {
        auto view = make("a\n  b\n  c\nd\n");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 2}}));
        view->toggleFold(0);
        QTest::keyClick(view.get(), Qt::Key_End);
        press(*view, Qt::Key_Return);
        QVERIFY(!view->isFolded(0));
    }

    void replacingEverythingDropsFolds()
    {
        auto view = make("a\n  b\n  c\nd\n");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 2}}));
        view->toggleFold(0);
        view->selectAll();
        type(*view, "q");
        QVERIFY(view->foldMap().empty());
        view->setPlainText("a\n  b\n");
        QVERIFY(view->foldMap().empty());
    }

    void syntaxFoldsSurviveReparsing()
    {
        auto view = make("int f() {\n    return 1;\n}\nint g() {\n    return 2;\n}\n");
        view->setFileName("a.c");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 2}, {3, 5}}));
        view->toggleFold(3);
        QTest::keyClick(view.get(), Qt::Key_End);
        type(*view, " "); // on the header of the first function
        QTRY_COMPARE(view->toPlainText().left(10), QString("int f() { "));
        QTest::qWait(300); // the new parse has come and gone
        QVERIFY(view->isFolded(3));
        QCOMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 2}, {3, 5}}));
        // Breaking the header's brace away takes its range with it.
        view->selectAll();
        type(*view, "int h;\n");
        QTRY_VERIFY(rangesOf(*view).empty());
        QVERIFY(view->foldMap().empty());
    }

    void switchingToAGrammarChangesTheSource()
    {
        auto view = make("int f()\n{\n  int a;\n}\n");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{1, 2}}));   // by indentation
        view->setFileName("a.c");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 3}}));   // by syntax
        view->setFileName("a.txt");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{1, 2}}));
    }

    void foldingPaintsAndTheGutterShowsArrows()
    {
        auto view = make("a\n  b\n  c\nd\n");
        QTRY_COMPARE(rangesOf(*view), (std::vector<FoldRange>{{0, 2}}));
        view->setCaretVisible(false);
        const int lh = view->lineHeight();
        auto arrowInk = [&](int row) {
            const QImage image = view->viewport()->grab().toImage();
            const int right = view->gutterWidth();
            int ink = 0;
            for (int x = right - lh; x < right; ++x)
                for (int y = row * lh; y < (row + 1) * lh; ++y)
                    ink += image.pixelColor(x, y) != image.pixelColor(right - lh, row * lh) ? 1 : 0;
            return ink;
        };
        QVERIFY(arrowInk(0) > 4);  // an arrow on the foldable line
        QCOMPARE(arrowInk(1), 0);  // none on a line inside it
        view->toggleFold(0);
        QVERIFY(arrowInk(0) > 4);  // the other arrow
        QCOMPARE(arrowInk(1), 0);  // row 1 is now "d"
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

    // ---- soft wrap ----

    void typingKeepsTheRowsRight()
    {
        auto view = make("one\ntwo\nthree");
        view->setWordWrap(true);
        const size_t cols = view->wrapColumns();
        QCOMPARE(view->displayRowCount(), size_t(3));
        QTest::keyClick(view.get(), Qt::Key_End, Qt::ControlModifier); // end of the text
        for (size_t i = 0; i < cols + 2; ++i)
            typeText(*view, "x");
        QCOMPARE(view->displayRowCount(), size_t(4));
        // A new line in the middle of the long one, then deleting it again.
        QTest::keyClick(view.get(), Qt::Key_Return);
        QCOMPARE(view->displayRowCount(), size_t(5));
        QTest::keyClick(view.get(), Qt::Key_Backspace);
        QCOMPARE(view->displayRowCount(), size_t(4));
        for (size_t i = 0; i < 7; ++i) // the line is "three" and cols + 2 x's: down to cols characters
            QTest::keyClick(view.get(), Qt::Key_Backspace);
        QCOMPARE(view->displayRowCount(), size_t(3));
        // Undo brings the rows back, and the counts agree with a fresh count.
        view->undo();
        const size_t rows = view->displayRowCount();
        view->setWordWrap(false);
        view->setWordWrap(true);
        QCOMPARE(view->displayRowCount(), rows);
    }

    void upAndDownMoveByRows()
    {
        auto view = make("x");
        view->setWordWrap(true);
        const size_t cols = view->wrapColumns();
        view->setPlainText(QString(int(cols * 2 + 4), QLatin1Char('a')) + "\nend");
        QTest::keyClick(view.get(), Qt::Key_Home, Qt::ControlModifier);
        // Move right 3 cells, then down: the same column on the next row.
        for (int i = 0; i < 3; ++i)
            QTest::keyClick(view.get(), Qt::Key_Right);
        QTest::keyClick(view.get(), Qt::Key_Down);
        QCOMPARE(view->selections().primary().head, size_t(cols + 3));
        QTest::keyClick(view.get(), Qt::Key_Down);
        QCOMPARE(view->selections().primary().head, size_t(2 * cols + 3));
        QTest::keyClick(view.get(), Qt::Key_Down); // "end" is shorter than column 3
        QCOMPARE(view->selections().primary().head, size_t(2 * cols + 4 + 1 + 3));
        QTest::keyClick(view.get(), Qt::Key_Up);
        QCOMPARE(view->selections().primary().head, size_t(2 * cols + 3));
        QTest::keyClick(view.get(), Qt::Key_Up);
        QTest::keyClick(view.get(), Qt::Key_Up);
        QCOMPARE(view->selections().primary().head, size_t(3));
        // Up on the first row goes to the start, as it does without wrap.
        QTest::keyClick(view.get(), Qt::Key_Up);
        QCOMPARE(view->selections().primary().head, size_t(0));
    }

    void theCaretScrollsIntoViewOnAContinuationRow()
    {
        QString text;
        for (int i = 0; i < 30; ++i)
            text += "line\n";
        auto view = make(text + QString(2000, QLatin1Char('b')), {400, 160});
        view->setWordWrap(true);
        QTest::keyClick(view.get(), Qt::Key_End, Qt::ControlModifier);
        const QRect caret = view->caretRect(view->selections().primary().head);
        QVERIFY(caret.top() >= 0);
        QVERIFY(caret.bottom() <= view->viewport()->height());
        QCOMPARE(view->horizontalScrollBar()->value(), 0);
    }

    void rowsStayRightWithSeveralCaretsAndFolds()
    {
        auto view = make("x");
        view->setWordWrap(true);
        const size_t cols = view->wrapColumns();
        QString text;
        for (int i = 0; i < 4; ++i)
            text += QString(int(cols + 3), QLatin1Char('a')) + "\n";
        view->setPlainText(text);
        QCOMPARE(view->displayRowCount(), size_t(8 + 1));
        // A caret at the start of every line; typing makes each line cols longer.
        const size_t length = cols + 4;
        std::vector<Selection> carets;
        for (size_t i = 0; i < 4; ++i)
            carets.push_back(Selection{i * length, i * length, std::nullopt});
        view->setSelections(SelectionSet(carets, 0));
        QCOMPARE(view->selections().size(), size_t(4));
        for (size_t i = 0; i < cols; ++i)
            typeText(*view, "y");
        QCOMPARE(view->displayRowCount(), size_t(12 + 1)); // each line is now 3 rows
        view->setWordWrap(false);
        view->setWordWrap(true);
        QCOMPARE(view->displayRowCount(), size_t(12 + 1));
    }

    void theBracketNextToTheCaretAndItsPartnerAreMarked()
    {
        using P = std::pair<size_t, size_t>;
        const P none(SIZE_MAX, SIZE_MAX);
        auto view = make();
        view->setFileName("main.cpp");
        view->setPlainText("f(a[1], {2});\n");
        auto at = [&](int column) {
            view->setCursorPosition({0, column});
            return view->bracketMarks();
        };
        QCOMPARE(at(2), P(1, 11));  // just after "(": the bracket before the caret
        QCOMPARE(at(1), P(1, 11));  // just before it: the one after the caret
        QCOMPARE(at(4), P(3, 5));   // [ ]
        QCOMPARE(at(11), P(10, 8)); // after "}": back to its "{"
        QCOMPARE(at(12), P(11, 1)); // after ")": back to its "("
        QCOMPARE(at(0), none);
        view->setPlainText("()\n");
        QCOMPARE(at(1), P(0, 1)); // a pair with nothing between
        view->setPlainText("f(a[1], {2});\n");
        QCOMPARE(at(7), none);
        // a selection has no caret to match
        view->setCursorPosition({0, 2});
        QTest::keyClick(view.get(), Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(view->bracketMarks(), none);
        // it follows edits
        view->setCursorPosition({0, 13});
        QTest::keyClick(view.get(), Qt::Key_Left);
        QTest::keyClick(view.get(), Qt::Key_Left); // between ")" and ";": caret 11... after "}"
        QCOMPARE(view->bracketMarks(), P(10, 8));
        QTest::keyClick(view.get(), Qt::Key_Home);
        QTest::keyClicks(view.get(), "((");
        QCOMPARE(view->bracketMarks(), P(1, SIZE_MAX)); // two new "(" with no partner; the caret is after the second
    }
    void aBracketWithoutAPartnerIsMarkedOnItsOwn()
    {
        auto view = make();
        view->setFileName("main.cpp");
        view->setPlainText("f(a\n");
        view->setCursorPosition({0, 2});
        QCOMPARE(view->bracketMarks(), std::make_pair(size_t(1), SIZE_MAX));
        view->setPlainText("a)\n");
        view->setCursorPosition({0, 2});
        QCOMPARE(view->bracketMarks(), std::make_pair(size_t(1), SIZE_MAX));
    }
    void bracketsInStringsAndCommentsDoNotCount()
    {
        auto view = make();
        view->setFileName("main.cpp");
        view->setPlainText("f(\"x)\", 1); // )\n");
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(4).isValid(); }));
        view->setCursorPosition({0, 2});
        QCOMPARE(view->bracketMarks(), std::make_pair(size_t(1), size_t(9)));
        // a bracket inside a string has no match of its own
        view->setCursorPosition({0, 5});
        QCOMPARE(view->bracketMarks(), std::make_pair(SIZE_MAX, SIZE_MAX));
    }
    void nestedBracketsOfOneKindPairUpByDepth()
    {
        auto view = make();
        view->setFileName("main.cpp");
        view->setPlainText("{ { } ( } ) }\n");
        view->setCursorPosition({0, 1});
        QCOMPARE(view->bracketMarks(), std::make_pair(size_t(0), size_t(8))); // the parentheses in between are another kind
        view->setCursorPosition({0, 3});
        QCOMPARE(view->bracketMarks(), std::make_pair(size_t(2), size_t(4)));
    }
    void filesThatAreNotCodeMarkNoBrackets()
    {
        auto view = make();
        view->setFileName("notes.txt");
        view->setPlainText("a (b) c\n");
        view->setCursorPosition({0, 3});
        QCOMPARE(view->bracketMarks(), std::make_pair(SIZE_MAX, SIZE_MAX));
        view->setLanguageOverride("cpp");
        QCOMPARE(view->bracketMarks(), std::make_pair(size_t(2), size_t(4)));
    }
    void aLanguageChosenByHandBeatsTheFileName()
    {
        auto view = make("int x = 1;\nreturn x;\n");
        view->setFileName("notes.txt");
        QCOMPARE(view->languageName(), QString());
        QCOMPARE(view->detectedLanguage(), QString());
        view->setLanguageOverride("cpp");
        QCOMPARE(view->languageName(), QString("cpp"));
        QCOMPARE(view->languageOverride(), QString("cpp"));
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid(); }));
        // it stays through a new name and a new text
        view->setFileName("other.txt");
        QCOMPARE(view->languageName(), QString("cpp"));
        view->setPlainText("int y = 2;\n");
        QCOMPARE(view->languageName(), QString("cpp"));
        // Enter indents after a brace, as in any C++ file
        view->setPlainText("if (true) {");
        QTest::keyClick(view.get(), Qt::Key_End);
        QTest::keyClick(view.get(), Qt::Key_Return);
        QCOMPARE(view->toPlainText(), QString("if (true) {\n    "));
        // another language, and none at all
        view->setLanguageOverride("python");
        QCOMPARE(view->languageName(), QString("python"));
        view->setLanguageOverride("none");
        QCOMPARE(view->languageName(), QString());
        QVERIFY(!view->syntaxColorAt(0).isValid());
        view->setPlainText("if (true) {");
        QTest::keyClick(view.get(), Qt::Key_End);
        QTest::keyClick(view.get(), Qt::Key_Return);
        QCOMPARE(view->toPlainText(), QString("if (true) {\n"));
        // and back to the file name
        view->setLanguageOverride(QString());
        QCOMPARE(view->languageName(), QString());
        view->setFileName("main.c");
        QCOMPARE(view->languageName(), QString("c"));
        QCOMPARE(view->detectedLanguage(), QString("c"));
    }
    void noneTurnsOffTheColorsOfACodeFile()
    {
        auto view = make("int x = 1;\n");
        view->setFileName("main.cpp");
        QVERIFY(waitUntil([&] { return view->syntaxColorAt(0).isValid(); }));
        view->setLanguageOverride("none");
        QCOMPARE(view->languageName(), QString());
        QCOMPARE(view->detectedLanguage(), QString("cpp"));
        QVERIFY(!view->syntaxColorAt(0).isValid());
    }

    void hugeTextGetsNoSyntaxWork()
    {
        auto view = make("int x;\n");
        view->setFileName("main.cpp");
        QCOMPARE(view->languageName(), QString("cpp"));
        // Too large to parse: the colors go, and come back with a small text.
        view->setPlainText(QString(17 * 1024 * 1024, QLatin1Char('a')));
        QCOMPARE(view->languageName(), QString());
        view->setPlainText("int y;\n");
        QCOMPARE(view->languageName(), QString("cpp"));
        // Set before the file name is known, too.
        auto other = make(QString(17 * 1024 * 1024, QLatin1Char('a')));
        other->setFileName("main.cpp");
        QCOMPARE(other->languageName(), QString());
    }
};

QTEST_MAIN(tst_EditView)
#include "tst_EditView.moc"
