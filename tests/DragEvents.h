#pragma once

#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QPoint>
#include <QPointF>

#include <type_traits>
#include <utility>

// Drag events for tests. Newer Qt deprecates the constructors that take a QPoint
// in favour of ones that take a QPointF; Qt 6.4 has only the QPoint ones. This
// picks whichever the Qt being built against accepts, so there is no warning
// either way.
template <class Event, class... Args>
Event makeDragEvent(const QPoint &pos, Args &&...args)
{
    if constexpr (std::is_constructible_v<Event, QPointF, Args...>)
        return Event(QPointF(pos), std::forward<Args>(args)...);
    else
        return Event(pos, std::forward<Args>(args)...);
}
