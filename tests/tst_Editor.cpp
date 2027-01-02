#include "Editor.h"

#include <QSignalSpy>
#include <QtTest>

// These tests only use the Editor interface, apart from typing, which needs
// the real widget. They describe what any implementation has to do.
class tst_Editor : public QObject
{
    Q_OBJECT

    // Types text as a user would: through the widget's input.
    static void typeText(Editor *editor, const QString &text)
    {
        QTest::keyClicks(editor->widget(), text);
    }

private slots:
    void createsAnEditorThatOwnsItsWidget()
    {
        QPointer<QWidget> widget;
        QPointer<Editor> editor = createEditor();
        widget = editor->widget();
        QVERIFY(widget);
        QCOMPARE(Editor::fromWidget(widget), editor.data());
        QCOMPARE(Editor::fromWidget(nullptr), static_cast<Editor *>(nullptr));
        QCOMPARE(Editor::fromWidget(new QWidget(widget)), static_cast<Editor *>(nullptr));

        delete widget.data();
        QVERIFY(!editor); // went with its widget
    }

    void emptyEditor()
    {
        std::unique_ptr<QWidget> holder;
        Editor *editor = createEditor();
        holder.reset(editor->widget());
        QCOMPARE(editor->text(), QString());
        QVERIFY(!editor->isModified());
        QVERIFY(!editor->isReadOnly());
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{0, 0}));
    }

    void textComesBackExactly_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("empty") << QString();
        QTest::newRow("one line") << QStringLiteral("hello");
        QTest::newRow("trailing newline") << QStringLiteral("a\nb\n");
        QTest::newRow("blank lines") << QStringLiteral("\n\n\n");
        QTest::newRow("only newline") << QStringLiteral("\n");
        QTest::newRow("leading spaces and tabs") << QStringLiteral("  \tindented\n\t\tmore");
        QTest::newRow("trailing spaces") << QStringLiteral("a  \nb\t");
        QTest::newRow("non-breaking space") << QStringLiteral("a\u00A0b");
        QTest::newRow("line separator") << QStringLiteral("a\u2028b");
        QTest::newRow("unicode") << QString::fromUtf8("é 日本語 😀 \xE2\x9C\x93");
        QTest::newRow("zero width and bidi") << QStringLiteral("a\u200Bb\u202Ec");
        QTest::newRow("long line") << QString(200000, QLatin1Char('x'));
        QTest::newRow("many lines") << QString(QStringLiteral("line\n")).repeated(50000);
    }

    void textComesBackExactly()
    {
        QFETCH(QString, text);
        Editor *editor = createEditor();
        std::unique_ptr<QWidget> holder(editor->widget());
        editor->setText(text);
        QCOMPARE(editor->text(), text);
        QVERIFY(!editor->isModified());
    }

    void editingSetsModifiedAndNotifies()
    {
        Editor *editor = createEditor();
        std::unique_ptr<QWidget> holder(editor->widget());
        editor->widget()->show();
        editor->setText(QStringLiteral("abc"));

        QSignalSpy modified(editor, &Editor::modifiedChanged);
        typeText(editor, QStringLiteral("x"));
        QVERIFY(editor->isModified());
        QCOMPARE(modified.count(), 1);
        QCOMPARE(modified[0][0].toBool(), true);
        QCOMPARE(editor->text(), QStringLiteral("xabc"));

        typeText(editor, QStringLiteral("y")); // already modified: no second signal
        QCOMPARE(modified.count(), 1);

        editor->setModified(false);
        QVERIFY(!editor->isModified());
        QCOMPARE(modified.count(), 2);
        QCOMPARE(modified[1][0].toBool(), false);
    }

    void undoingBackToTheSavedTextClearsModified()
    {
        Editor *editor = createEditor();
        std::unique_ptr<QWidget> holder(editor->widget());
        editor->widget()->show();
        editor->setText(QStringLiteral("abc"));
        typeText(editor, QStringLiteral("x"));
        QVERIFY(editor->isModified());
        QTest::keyClick(editor->widget(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(editor->text(), QStringLiteral("abc"));
        QVERIFY(!editor->isModified());
    }

    void replaceAllTextIsAnUndoableEditOfWhatWasShown()
    {
        Editor *editor = createEditor();
        std::unique_ptr<QWidget> holder(editor->widget());
        editor->widget()->show();
        editor->setText(QStringLiteral("from disk\nline two\n"));
        QSignalSpy textSpy(editor, &Editor::textChanged);
        editor->replaceAllText(QStringLiteral("my edit\nline two\nand more\n"));
        QCOMPARE(editor->text(), QStringLiteral("my edit\nline two\nand more\n"));
        QVERIFY(editor->isModified());
        QVERIFY(textSpy.count() >= 1);
        QTest::keyClick(editor->widget(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(editor->text(), QStringLiteral("from disk\nline two\n")); // one step back to it
        QVERIFY(!editor->isModified());
        // From nothing, and with nothing at all.
        Editor *empty = createEditor();
        std::unique_ptr<QWidget> holder2(empty->widget());
        empty->replaceAllText(QString());
        QVERIFY(!empty->isModified());
        empty->replaceAllText(QStringLiteral("abc"));
        QVERIFY(empty->isModified());
        QCOMPARE(empty->text(), QStringLiteral("abc"));
    }

    void setTextResetsEverything()
    {
        Editor *editor = createEditor();
        std::unique_ptr<QWidget> holder(editor->widget());
        editor->widget()->show();
        editor->setText(QStringLiteral("one\ntwo"));
        editor->setCursorPosition({1, 2});
        typeText(editor, QStringLiteral("!"));
        QVERIFY(editor->isModified());

        editor->setText(QStringLiteral("fresh"));
        QVERIFY(!editor->isModified());
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{0, 0}));
        // Nothing to undo: the old text must not come back.
        QTest::keyClick(editor->widget(), Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(editor->text(), QStringLiteral("fresh"));
    }

    void readOnlyBlocksTyping()
    {
        Editor *editor = createEditor();
        std::unique_ptr<QWidget> holder(editor->widget());
        editor->widget()->show();
        editor->setText(QStringLiteral("abc"));
        editor->setReadOnly(true);
        QVERIFY(editor->isReadOnly());
        typeText(editor, QStringLiteral("x"));
        QCOMPARE(editor->text(), QStringLiteral("abc"));
        QVERIFY(!editor->isModified());
        editor->setReadOnly(false);
        typeText(editor, QStringLiteral("x"));
        QCOMPARE(editor->text(), QStringLiteral("xabc"));
    }

    void cursorPositionFollowsTheCursorAndNotifies()
    {
        Editor *editor = createEditor();
        std::unique_ptr<QWidget> holder(editor->widget());
        editor->widget()->show();
        editor->setText(QStringLiteral("first\nsecond line\n\nfourth"));

        QSignalSpy moved(editor, &Editor::cursorPositionChanged);
        editor->setCursorPosition({1, 3});
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{1, 3}));
        QVERIFY(moved.count() >= 1);

        moved.clear();
        QTest::keyClick(editor->widget(), Qt::Key_Right);
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{1, 4}));
        QCOMPARE(moved.count(), 1);
        QTest::keyClick(editor->widget(), Qt::Key_Down);
        QTest::keyClick(editor->widget(), Qt::Key_Down);
        QCOMPARE(editor->cursorPosition().line, 3);
    }

    void cursorColumnsCountUtf16Units()
    {
        Editor *editor = createEditor();
        std::unique_ptr<QWidget> holder(editor->widget());
        editor->setText(QString::fromUtf8("a😀b")); // the emoji is two UTF-16 units
        editor->setCursorPosition({0, 3});
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{0, 3}));
        editor->setCursorPosition({0, 4});
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{0, 4}));
    }

    void outOfRangeCursorIsClamped()
    {
        Editor *editor = createEditor();
        std::unique_ptr<QWidget> holder(editor->widget());
        editor->setText(QStringLiteral("ab\ncd"));
        editor->setCursorPosition({99, 99});
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{1, 2}));
        editor->setCursorPosition({-5, -5});
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{0, 0}));
        editor->setCursorPosition({0, 99});
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{0, 2}));
        editor->setText(QString());
        editor->setCursorPosition({3, 3});
        QCOMPARE(editor->cursorPosition(), (Editor::CursorPosition{0, 0}));
    }
};

QTEST_MAIN(tst_Editor)
#include "tst_Editor.moc"
