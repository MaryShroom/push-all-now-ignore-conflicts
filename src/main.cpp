#include <QApplication>
#include <QFileInfo>
#include <QIcon>
#include <QtGlobal>

#include <cstdio>
#include <cstring>

#include "MainWindow.h"
#include "Version.h"

int main(int argc, char *argv[])
{
    // Answer --version before Qt starts, so it works with no display.
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--version") == 0 || std::strcmp(argv[i], "-v") == 0) {
            std::printf("PANIC %s\n", PANIC_VERSION_FULL);
            return 0;
        }
    }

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
    QApplication::setApplicationVersion(QStringLiteral(PANIC_VERSION_FULL));

    MainWindow window;
    window.show();

    const QStringList args = app.arguments();
    if (args.size() > 1) {
        // A file opens in a tab, inside its repository when it has one.
        if (QFileInfo(args.at(1)).isFile())
            window.openFileInRepo(args.at(1));
        else
            window.openFolder(args.at(1));
    } else {
        window.restoreSession();
    }

    return app.exec();
}
