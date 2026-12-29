#include "WindowLayout.h"

#include <QGuiApplication>
#include <QMainWindow>
#include <QScreen>
#include <QSettings>

namespace windowlayout {

namespace {
const QString kGeometryKey = QStringLiteral("window/geometry");
const QString kStateKey = QStringLiteral("window/state");
const int kLayoutVersion = 1; // bump when docks are added or renamed

constexpr int kMinVisibleWidth = 120;
constexpr int kMinVisibleHeight = 60;

QList<QRect> screenAreas()
{
    QList<QRect> areas;
    const auto screens = QGuiApplication::screens();
    for (const QScreen *screen : screens)
        areas.append(screen->availableGeometry());
    return areas;
}

QRect centred(const QSize &size, const QRect &area)
{
    QRect r(QPoint(), size);
    r.moveCenter(area.center());
    return r;
}
} // namespace

QSize defaultSize(const QRect &available)
{
    // 80% of the usable area, but never below a workable size unless the
    // screen itself is smaller than that.
    const int minW = qMin(640, available.width());
    const int minH = qMin(400, available.height());
    return QSize(qMax(minW, available.width() * 4 / 5), qMax(minH, available.height() * 4 / 5));
}

QRect fitToScreens(const QRect &saved, const QList<QRect> &areas)
{
    if (areas.isEmpty() || saved.isEmpty())
        return saved;

    const QRect *best = nullptr;
    qint64 bestArea = 0;
    for (const QRect &area : areas) {
        const QRect overlap = saved.intersected(area);
        if (overlap.width() < kMinVisibleWidth || overlap.height() < kMinVisibleHeight)
            continue;
        const qint64 size = qint64(overlap.width()) * overlap.height();
        if (size > bestArea) {
            bestArea = size;
            best = &area;
        }
    }

    if (!best)
        return centred(saved.size().boundedTo(areas.first().size()), areas.first());

    if (saved.width() <= best->width() && saved.height() <= best->height())
        return saved;

    QRect r(saved.topLeft(), saved.size().boundedTo(best->size()));
    r.moveLeft(qBound(best->left(), r.left(), best->right() + 1 - r.width()));
    r.moveTop(qBound(best->top(), r.top(), best->bottom() + 1 - r.height()));
    return r;
}

void save(const QMainWindow *window, QSettings &settings)
{
    settings.setValue(kGeometryKey, window->saveGeometry());
    settings.setValue(kStateKey, window->saveState(kLayoutVersion));
    settings.sync();
}

bool restore(QMainWindow *window, QSettings &settings)
{
    const QByteArray geometry = settings.value(kGeometryKey).toByteArray();
    if (geometry.isEmpty() || !window->restoreGeometry(geometry))
        return false;
    // The dock state is optional: a missing or stale one leaves the default docks.
    const QByteArray state = settings.value(kStateKey).toByteArray();
    if (!state.isEmpty())
        window->restoreState(state, kLayoutVersion);
    return true;
}

void applyDefault(QMainWindow *window)
{
    const QScreen *screen = QGuiApplication::primaryScreen();
    if (!screen) {
        window->resize(1100, 700);
        return;
    }
    const QRect area = screen->availableGeometry();
    window->setGeometry(centred(defaultSize(area), area));
}

void keepOnScreen(QMainWindow *window)
{
    if (window->isMaximized() || window->isFullScreen())
        return; // the window manager sizes those
    const QRect saved = window->geometry();
    const QRect fitted = fitToScreens(saved, screenAreas());
    if (fitted != saved)
        window->setGeometry(fitted);
}

} // namespace windowlayout
