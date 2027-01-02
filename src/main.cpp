#include <QApplication>
#include <QFileInfo>
#include <QIcon>
#include <QtGlobal>

#include <cstdio>
#include <cstring>

#include "MainWindow.h"
#include "SingleInstance.h"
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

    // `panic file.txt` hands its files to a PANIC that is already running and
    // leaves; --new-instance starts a window of its own anyway. Folders (and
    // no arguments at all) always start a window: they name what to open, not
    // what to add to one.
    QStringList args = app.arguments().mid(1);
    const bool wantNewInstance = args.removeAll(QStringLiteral("--new-instance")) > 0 || args.removeAll(QStringLiteral("-n")) > 0;
    QStringList files;
    bool onlyFiles = !args.isEmpty();
    for (const QString &arg : std::as_const(args)) {
        const QFileInfo info(arg);
        if (info.isFile())
            files << info.absoluteFilePath();
        else
            onlyFiles = false;
    }
    const QString socketName = SingleInstance::defaultName();
    if (onlyFiles && !wantNewInstance && SingleInstance::forward(socketName, files))
        return 0;

    MainWindow window;
    window.show();
    SingleInstance single; // the next `panic file.txt` finds this window
    QObject::connect(&single, &SingleInstance::filesRequested, &window, [&window](const QStringList &paths) { window.openExternalFiles(paths); });
    single.listen(socketName);

    if (!args.isEmpty()) {
        // A file opens in a tab, inside its repository when it has one.
        bool first = true;
        for (const QString &arg : std::as_const(args)) {
            if (QFileInfo(arg).isFile()) {
                if (first)
                    window.openFileInRepo(arg);
                else
                    window.openFile(QFileInfo(arg).absoluteFilePath());
                first = false;
            } else {
                window.openFolder(arg);
            }
        }
    } else {
        window.restoreSession();
    }
    window.restoreUnsaved(); // text that was not saved comes back, whatever was opened above

    return app.exec();
}
