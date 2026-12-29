#pragma once

#include <QList>
#include <QRect>
#include <QSize>

class QMainWindow;
class QSettings;

// Remembering where the main window was, how big, and which docks were shown,
// floating or hidden. The geometry rules are plain functions so they can be
// tested without a screen.
namespace windowlayout {

// First start: a share of the screen's usable area, so the window always fits.
QSize defaultSize(const QRect &available);

// Where a saved window should go. A window that shows enough of itself on some
// screen keeps its place (and is only shrunk if it is bigger than that screen);
// one that is off every screen, for instance because a monitor was unplugged,
// is centred on the first screen. `areas` are the screens' usable areas.
QRect fitToScreens(const QRect &saved, const QList<QRect> &areas);

// Writes geometry, maximised state, and dock layout.
void save(const QMainWindow *window, QSettings &settings);

// Reads what save() wrote. False when nothing usable was saved, and then the
// window is untouched (the caller uses applyDefault()).
bool restore(QMainWindow *window, QSettings &settings);

// Sizes and centres the window on the primary screen.
void applyDefault(QMainWindow *window);

// After restore(): pulls a window that ended up off every screen back.
void keepOnScreen(QMainWindow *window);

} // namespace windowlayout
