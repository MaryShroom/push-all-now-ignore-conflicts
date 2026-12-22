#include <QApplication>

#include "MainWindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    // A blinking caret wakes the process twice a second, forever, and repaints
    // each time. A steady caret keeps an idle editor at 0% CPU.
    QApplication::setCursorFlashTime(0);

    MainWindow window;
    window.show();

    const QStringList args = app.arguments();
    if (args.size() > 1)
        window.openFolder(args.at(1));

    return app.exec();
}
