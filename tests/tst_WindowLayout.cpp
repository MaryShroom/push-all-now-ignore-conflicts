#include "WindowLayout.h"

#include <QDockWidget>
#include <QLabel>
#include <QMainWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

using namespace windowlayout;

class tst_WindowLayout : public QObject
{
    Q_OBJECT

private:
    static QMainWindow *makeWindow(QDockWidget **files, QDockWidget **history)
    {
        auto *w = new QMainWindow;
        w->setCentralWidget(new QLabel("editor"));
        *files = new QDockWidget("Files", w);
        (*files)->setObjectName("filesDock");
        (*files)->setWidget(new QLabel("files"));
        w->addDockWidget(Qt::LeftDockWidgetArea, *files);
        *history = new QDockWidget("History", w);
        (*history)->setObjectName("historyDock");
        (*history)->setWidget(new QLabel("history"));
        w->addDockWidget(Qt::BottomDockWidgetArea, *history);
        return w;
    }

private slots:
    void defaultSizeIsEightyPercent()
    {
        QCOMPARE(defaultSize(QRect(0, 0, 1920, 1080)), QSize(1536, 864));
        QCOMPARE(defaultSize(QRect(100, 50, 1000, 500)), QSize(800, 400));
    }

    void defaultSizeNeverBelowWorkableUnlessScreenIsSmaller()
    {
        QCOMPARE(defaultSize(QRect(0, 0, 700, 450)), QSize(640, 400));
        QCOMPARE(defaultSize(QRect(0, 0, 500, 300)), QSize(500, 300));
    }

    void defaultSizeFitsInsideTheScreen()
    {
        const QList<QRect> screens = {QRect(0, 0, 800, 600), QRect(0, 0, 1366, 768), QRect(0, 0, 3840, 2160)};
        for (const QRect &s : screens)
            QVERIFY(s.contains(QRect(QPoint(), defaultSize(s))));
    }

    void keepsAVisibleWindowWhereItIs()
    {
        const QList<QRect> areas = {QRect(0, 0, 1920, 1080)};
        const QRect saved(300, 200, 900, 600);
        QCOMPARE(fitToScreens(saved, areas), saved);
    }

    void keepsAWindowOnTheSecondScreen()
    {
        const QList<QRect> areas = {QRect(0, 0, 1920, 1080), QRect(1920, 0, 1920, 1080)};
        const QRect saved(2200, 100, 800, 600);
        QCOMPARE(fitToScreens(saved, areas), saved);
    }

    void centresAWindowWhoseScreenIsGone()
    {
        const QList<QRect> areas = {QRect(0, 0, 1920, 1080)};
        const QRect saved(2500, 100, 800, 600); // was on a second monitor
        const QRect fitted = fitToScreens(saved, areas);
        QCOMPARE(fitted.size(), saved.size());
        QCOMPARE(fitted.center(), areas.first().center());
        QVERIFY(areas.first().contains(fitted));
    }

    void ignoresAWindowShowingOnlyASliver()
    {
        const QList<QRect> areas = {QRect(0, 0, 1920, 1080)};
        const QRect saved(1900, 100, 800, 600); // 20 px visible
        QVERIFY(fitToScreens(saved, areas) != saved);
        QVERIFY(areas.first().contains(fitToScreens(saved, areas)));
    }

    void shrinksAWindowBiggerThanItsScreen()
    {
        const QList<QRect> areas = {QRect(0, 0, 1280, 720)};
        const QRect saved(-100, -50, 1920, 1080);
        const QRect fitted = fitToScreens(saved, areas);
        QCOMPARE(fitted, areas.first());
    }

    void shrinksToTheScreenItIsOnNotTheFirst()
    {
        const QList<QRect> areas = {QRect(0, 0, 3840, 2160), QRect(3840, 0, 1280, 720)};
        const QRect saved(3900, 10, 2000, 1000); // mostly on the small second screen
        const QRect fitted = fitToScreens(saved, areas);
        QVERIFY(areas.at(1).contains(fitted));
    }

    void noScreensOrEmptyRectIsLeftAlone()
    {
        const QRect saved(10, 10, 400, 300);
        QCOMPARE(fitToScreens(saved, {}), saved);
        QCOMPARE(fitToScreens(QRect(), {QRect(0, 0, 100, 100)}), QRect());
    }

    void nothingSavedMeansNoRestore()
    {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("s.ini"), QSettings::IniFormat);
        QDockWidget *f, *h;
        std::unique_ptr<QMainWindow> w(makeWindow(&f, &h));
        QVERIFY(!restore(w.get(), settings));
    }

    void garbageSavedMeansNoRestore()
    {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("s.ini"), QSettings::IniFormat);
        settings.setValue("window/geometry", QByteArray("not a geometry"));
        QDockWidget *f, *h;
        std::unique_ptr<QMainWindow> w(makeWindow(&f, &h));
        QVERIFY(!restore(w.get(), settings));
    }

    void restoresSizeAndDocks()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("s.ini");
        {
            QDockWidget *f, *h;
            std::unique_ptr<QMainWindow> w(makeWindow(&f, &h));
            w->resize(777, 555);
            w->show();
            f->hide();
            h->setFloating(true);
            h->show();
            QSettings settings(file, QSettings::IniFormat);
            save(w.get(), settings);
        }
        QDockWidget *f, *h;
        std::unique_ptr<QMainWindow> w(makeWindow(&f, &h));
        h->hide(); // different defaults than what was saved
        f->show();
        QSettings settings(file, QSettings::IniFormat);
        QVERIFY(restore(w.get(), settings));
        w->show();
        QVERIFY(f->isHidden());
        QVERIFY(!h->isHidden());
        QVERIFY(h->isFloating());
        QCOMPARE(w->size(), QSize(777, 555));
    }

    void hiddenDockStaysHiddenAfterRestart()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("s.ini");
        {
            QDockWidget *f, *h;
            std::unique_ptr<QMainWindow> w(makeWindow(&f, &h));
            w->show();
            h->hide();
            QSettings settings(file, QSettings::IniFormat);
            save(w.get(), settings);
        }
        QDockWidget *f, *h;
        std::unique_ptr<QMainWindow> w(makeWindow(&f, &h));
        QSettings settings(file, QSettings::IniFormat);
        QVERIFY(restore(w.get(), settings));
        w->show();
        QVERIFY(h->isHidden());
        QVERIFY(!f->isHidden());
    }

    void staleDockVersionKeepsTheDefaults()
    {
        QTemporaryDir dir;
        QSettings settings(dir.filePath("s.ini"), QSettings::IniFormat);
        QDockWidget *f, *h;
        std::unique_ptr<QMainWindow> w(makeWindow(&f, &h));
        w->resize(640, 480);
        w->show();
        settings.setValue("window/geometry", w->saveGeometry());
        settings.setValue("window/state", w->saveState(99)); // another layout version
        h->hide();
        QVERIFY(restore(w.get(), settings));
        QVERIFY(h->isHidden()); // restoreState refused the stale state
    }

    void applyDefaultFitsThePrimaryScreen()
    {
        QDockWidget *f, *h;
        std::unique_ptr<QMainWindow> w(makeWindow(&f, &h));
        applyDefault(w.get());
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        QVERIFY(area.contains(w->geometry()));
        QCOMPARE(w->size(), defaultSize(area));
    }

    void keepOnScreenPullsAnOffscreenWindowBack()
    {
        QDockWidget *f, *h;
        std::unique_ptr<QMainWindow> w(makeWindow(&f, &h));
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        w->setGeometry(area.right() + 5000, area.top() + 20, 600, 400);
        keepOnScreen(w.get());
        QVERIFY(area.contains(w->geometry()));
    }
};

QTEST_MAIN(tst_WindowLayout)
#include "tst_WindowLayout.moc"
