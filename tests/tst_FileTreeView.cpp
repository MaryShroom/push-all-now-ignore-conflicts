#include "FileOps.h"
#include "DragEvents.h"
#include "FileTreeView.h"

#include <QDir>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QMimeData>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

namespace {

bool touch(const QString &path)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write("x");
    return true;
}

} // namespace

class tst_FileTreeView : public QObject
{
    Q_OBJECT

    // A tree over a temporary folder with  a.txt, docs/ (with readme.md, inner/) and empty/ .
    struct Fixture {
        QTemporaryDir dir;
        QString root;
        QFileSystemModel model;
        FileTreeView view;
        bool ok = false;

        Fixture()
        {
            if (!dir.isValid())
                return;
            root = QFileInfo(dir.path()).canonicalFilePath();
            if (!touch(root + "/a.txt") || !touch(root + "/docs/readme.md") || !QDir().mkpath(root + "/docs/inner") ||
                !QDir().mkpath(root + "/empty"))
                return;
            model.setRootPath(root);
            view.setModel(&model);
            view.setRootIndex(model.index(root));
            view.setDropRoot(root);
            view.resize(300, 400);
            view.show();
            ok = QTest::qWaitForWindowExposed(&view);
            // the model fills in from a thread
            const QModelIndex top = model.index(root);
            ok = ok && QTest::qWaitFor([&] { return model.rowCount(top) == 3; }, 5000);
        }
        QModelIndex index(const QString &relative) const { return model.index(root + "/" + relative); }
        QPoint center(const QString &relative) { return view.visualRect(index(relative)).center(); }
    };

    // Drops `paths` at `pos` (in the viewport) with the given modifier; true when the tree accepted.
    static bool dropAt(FileTreeView &view, const QStringList &paths, const QPoint &pos, Qt::KeyboardModifiers modifiers)
    {
        std::unique_ptr<QMimeData> mime(FileTreeView::clipboardData(paths, false));
        auto enter = makeDragEvent<QDragEnterEvent>(pos, Qt::CopyAction | Qt::MoveAction | Qt::LinkAction, mime.get(), Qt::LeftButton, modifiers);
        QCoreApplication::sendEvent(view.viewport(), &enter);
        QDropEvent drop(QPointF(pos), Qt::CopyAction | Qt::MoveAction | Qt::LinkAction, mime.get(), Qt::LeftButton, modifiers);
        drop.setDropAction(drop.proposedAction());
        QCoreApplication::sendEvent(view.viewport(), &drop);
        return drop.isAccepted();
    }

private slots:
    void initTestCase() { QVERIFY(m_home.isValid()); }

    void theClipboardFormIsWhatFileManagersWrite()
    {
        std::unique_ptr<QMimeData> copy(FileTreeView::clipboardData({"/tmp/a b.txt", "/tmp/dir"}, false));
        QCOMPARE(copy->urls().size(), 2);
        QCOMPARE(copy->urls().first(), QUrl::fromLocalFile("/tmp/a b.txt"));
        QVERIFY(copy->data("x-special/gnome-copied-files").startsWith("copy\nfile:///tmp/a%20b.txt\nfile:///tmp/dir"));
        QVERIFY(!copy->hasFormat("application/x-kde-cutselection"));
        QCOMPARE(copy->text(), QString("/tmp/a b.txt\n/tmp/dir"));
        std::unique_ptr<QMimeData> cut(FileTreeView::clipboardData({"/tmp/a"}, true));
        QVERIFY(cut->data("x-special/gnome-copied-files").startsWith("cut\n"));
        QCOMPARE(cut->data("application/x-kde-cutselection"), QByteArray("1"));
    }

    void pathsAndTheCutFlagComeBack()
    {
        bool cut = true;
        std::unique_ptr<QMimeData> copy(FileTreeView::clipboardData({"/tmp/a b.txt", "/tmp/dir"}, false));
        QCOMPARE(FileTreeView::pathsFrom(copy.get(), &cut), (QStringList{"/tmp/a b.txt", "/tmp/dir"}));
        QVERIFY(!cut);
        std::unique_ptr<QMimeData> moved(FileTreeView::clipboardData({"/tmp/a"}, true));
        QCOMPARE(FileTreeView::pathsFrom(moved.get(), &cut), QStringList{"/tmp/a"});
        QVERIFY(cut);
        // only one of the two markers is enough
        QMimeData kde;
        kde.setUrls({QUrl::fromLocalFile("/tmp/k")});
        kde.setData("application/x-kde-cutselection", "1");
        FileTreeView::pathsFrom(&kde, &cut);
        QVERIFY(cut);
        QMimeData gnome;
        gnome.setUrls({QUrl::fromLocalFile("/tmp/g")});
        gnome.setData("x-special/gnome-copied-files", "cut\nfile:///tmp/g");
        FileTreeView::pathsFrom(&gnome, &cut);
        QVERIFY(cut);
    }

    void onlyLocalFilesCount()
    {
        QMimeData web;
        web.setUrls({QUrl("https://example.com/a.txt"), QUrl::fromLocalFile("/tmp/a"), QUrl::fromLocalFile("/tmp/a")});
        QCOMPARE(FileTreeView::pathsFrom(&web), QStringList{"/tmp/a"});
        QMimeData text;
        text.setText("/tmp/a");
        QVERIFY(FileTreeView::pathsFrom(&text).isEmpty());
        QVERIFY(FileTreeView::pathsFrom(nullptr).isEmpty());
        bool cut = true;
        FileTreeView::pathsFrom(&text, &cut);
        QVERIFY(!cut);
    }

    void selectedPathsLeaveOutWhatIsInsideAnotherSelectedRow()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.view.expandAll();
        QVERIFY(QTest::qWaitFor([&] { return f.model.rowCount(f.index("docs")) == 2; }, 5000));
        auto *selection = f.view.selectionModel();
        selection->select(f.index("docs"), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        selection->select(f.index("docs/readme.md"), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        selection->select(f.index("a.txt"), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        QCOMPARE(f.view.selectedPaths(), (QStringList{f.root + "/a.txt", f.root + "/docs"}));
    }

    void droppingOnAFolderRowAsksForAMoveOrACopy()
    {
        Fixture f;
        QVERIFY(f.ok);
        QSignalSpy spy(&f.view, &FileTreeView::pathsDropped);
        QVERIFY(dropAt(f.view, {f.root + "/a.txt"}, f.center("docs"), Qt::ShiftModifier));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toStringList(), QStringList{f.root + "/a.txt"});
        QCOMPARE(spy.at(0).at(1).toString(), f.root + "/docs");
        QCOMPARE(spy.at(0).at(2).toBool(), true);
        QVERIFY(dropAt(f.view, {f.root + "/a.txt"}, f.center("docs"), Qt::ControlModifier));
        QCOMPARE(spy.count(), 2);
        QCOMPARE(spy.at(1).at(2).toBool(), false);
        // with no key held, a program that does not ask for a move gets a copy
        QVERIFY(dropAt(f.view, {f.root + "/a.txt"}, f.center("empty"), Qt::NoModifier));
        QCOMPARE(spy.at(2).at(2).toBool(), false);
    }

    void droppingOnAFileUsesItsFolder()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.view.expand(f.index("docs"));
        QVERIFY(QTest::qWaitFor([&] { return f.model.rowCount(f.index("docs")) == 2; }, 5000));
        QSignalSpy spy(&f.view, &FileTreeView::pathsDropped);
        QVERIFY(dropAt(f.view, {f.root + "/a.txt"}, f.center("docs/readme.md"), Qt::ShiftModifier));
        QCOMPARE(spy.at(0).at(1).toString(), f.root + "/docs");
    }

    void droppingOnEmptySpaceUsesTheOpenedFolder()
    {
        Fixture f;
        QVERIFY(f.ok);
        QSignalSpy spy(&f.view, &FileTreeView::pathsDropped);
        const QPoint below(10, f.view.viewport()->height() - 5);
        QVERIFY(!f.view.indexAt(below).isValid());
        QVERIFY(dropAt(f.view, {f.root + "/docs/readme.md"}, below, Qt::ShiftModifier));
        QCOMPARE(spy.at(0).at(1).toString(), f.root);
    }

    void dropsThatCannotWorkAreRefused()
    {
        Fixture f;
        QVERIFY(f.ok);
        QSignalSpy spy(&f.view, &FileTreeView::pathsDropped);
        // a folder onto itself and into its own subfolder
        QVERIFY(!dropAt(f.view, {f.root + "/docs"}, f.center("docs"), Qt::ShiftModifier));
        f.view.expand(f.index("docs"));
        QVERIFY(QTest::qWaitFor([&] { return f.model.rowCount(f.index("docs")) == 2; }, 5000));
        QVERIFY(!dropAt(f.view, {f.root + "/docs"}, f.center("docs/inner"), Qt::ShiftModifier));
        // moving into the folder it is already in
        QVERIFY(!dropAt(f.view, {f.root + "/docs/readme.md"}, f.center("docs"), Qt::ShiftModifier));
        // something that is gone
        QVERIFY(!dropAt(f.view, {f.root + "/gone.txt"}, f.center("empty"), Qt::ShiftModifier));
        QCOMPARE(spy.count(), 0);
        // but a copy into its own folder is a way to duplicate
        QVERIFY(dropAt(f.view, {f.root + "/docs/readme.md"}, f.center("docs"), Qt::ControlModifier));
        QCOMPARE(spy.count(), 1);
    }

    void nothingButFilesIsAccepted()
    {
        Fixture f;
        QVERIFY(f.ok);
        QMimeData text;
        text.setText("hello");
        const QPoint pos = f.center("docs");
        auto enter = makeDragEvent<QDragEnterEvent>(pos, Qt::CopyAction, &text, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(f.view.viewport(), &enter);
        QVERIFY(!enter.isAccepted());
    }

    void hoveringOpensAClosedFolderAfterAMoment()
    {
        Fixture f;
        QVERIFY(f.ok);
        QVERIFY(!f.view.isExpanded(f.index("docs")));
        std::unique_ptr<QMimeData> mime(FileTreeView::clipboardData({f.root + "/a.txt"}, false));
        const QPoint pos = f.center("docs");
        auto enter = makeDragEvent<QDragEnterEvent>(pos, Qt::CopyAction | Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::ShiftModifier);
        QCoreApplication::sendEvent(f.view.viewport(), &enter);
        auto move = makeDragEvent<QDragMoveEvent>(pos, Qt::CopyAction | Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::ShiftModifier);
        QCoreApplication::sendEvent(f.view.viewport(), &move);
        QVERIFY(move.isAccepted());
        QVERIFY(!f.view.isExpanded(f.index("docs"))); // not yet
        QTRY_VERIFY_WITH_TIMEOUT(f.view.isExpanded(f.index("docs")), 3000);
    }

    void leavingBeforeTheMomentKeepsTheFolderClosed()
    {
        Fixture f;
        QVERIFY(f.ok);
        std::unique_ptr<QMimeData> mime(FileTreeView::clipboardData({f.root + "/a.txt"}, false));
        const QPoint pos = f.center("docs");
        auto enter = makeDragEvent<QDragEnterEvent>(pos, Qt::CopyAction | Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::ShiftModifier);
        QCoreApplication::sendEvent(f.view.viewport(), &enter);
        auto move = makeDragEvent<QDragMoveEvent>(pos, Qt::CopyAction | Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::ShiftModifier);
        QCoreApplication::sendEvent(f.view.viewport(), &move);
        QDragLeaveEvent leave;
        QCoreApplication::sendEvent(f.view.viewport(), &leave);
        QTest::qWait(1000);
        QVERIFY(!f.view.isExpanded(f.index("docs")));
    }

private:
    QTemporaryDir m_home;
};

QTEST_MAIN(tst_FileTreeView)
#include "tst_FileTreeView.moc"
