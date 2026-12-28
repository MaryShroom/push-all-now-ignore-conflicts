#include <QApplication>
#include <QIcon>
#include <QtGlobal>

#include "MainWindow.h"

int main(int argc, char *argv[])
{
    // Everything is painted on the CPU. Qt's X11 plugin would still load GLX
    // and probe the GPU at start-up; this stops that. A value the user has set
    // is left alone. (The Wayland plugin has no equivalent switch that does not
    // print a warning; its EGL probe happens once at start and costs nothing
    // while idle.)
    if (!qEnvironmentVariableIsSet("QT_XCB_GL_INTEGRATION"))
        qputenv("QT_XCB_GL_INTEGRATION", "none");

    QApplication app(argc, argv);

    // Wayland has no window class: the compositor matches the window to
    // panic.desktop (icon, name, taskbar grouping) by this id. X11 uses it too.
    QGuiApplication::setDesktopFileName(QStringLiteral("panic"));
    QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("panic")));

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
