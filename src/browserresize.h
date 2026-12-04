#pragma once

#include <QPoint>
#include <QSize>
#include <QRect>
#include <QList>
#include <limits>
#include <Qt>

namespace BrowserResize {
inline constexpr int Edge = 10;
inline constexpr int Corner = 28;
inline QRect maximizedBounds(QRect available) {
    return available;
}

inline QRect defaultRestoredBounds(const QRect &available) {
    if (!available.isValid()) return {};
    const QSize size(qMin(available.width(), qMax(560, qRound(available.width() * 2.0 / 3))),
                     qMin(available.height(), qMax(360, qRound(available.height() * 2.0 / 3))));
    return QRect(available.topLeft() + QPoint((available.width() - size.width()) / 2,
                                            (available.height() - size.height()) / 2), size);
}

inline QRect constrainedBounds(QRect bounds, const QList<QRect> &workAreas) {
    if (workAreas.isEmpty() || !bounds.isValid()) return bounds;
    QRect selected = workAreas.first();
    qint64 largestOverlap = -1;
    qreal nearestDistance = (std::numeric_limits<qreal>::max)();
    for (const auto &area : workAreas) {
        if (!area.isValid()) continue;
        // Recovery is only for a completely lost window. Even a partially
        // visible window keeps the user's position and size unchanged.
        if (area.intersects(bounds)) return bounds;
        const auto overlap = area.intersected(bounds);
        const qint64 overlapSize = qint64(qMax(0, overlap.width())) * qMax(0, overlap.height());
        const QPointF offset = QPointF(bounds.center()) - QPointF(area.center());
        const qreal distance = offset.x() * offset.x() + offset.y() * offset.y();
        if (overlapSize > largestOverlap || (overlapSize == largestOverlap && distance < nearestDistance)) {
            selected = area;
            largestOverlap = overlapSize;
            nearestDistance = distance;
        }
    }
    if (!selected.isValid()) return bounds;
    bounds.setSize(bounds.size().boundedTo(selected.size()));
    bounds.moveLeft(qBound(selected.left(), bounds.left(), selected.right() - bounds.width() + 1));
    bounds.moveTop(qBound(selected.top(), bounds.top(), selected.bottom() - bounds.height() + 1));
    return bounds;
}

// Shared by Qt overlays and native hit testing. Top corners are L-shaped so
// their larger reach never steals the close/minimize button's center.
inline Qt::Edges edgesAt(QPointF point, QSizeF size) {
    const qreal x = point.x(), y = point.y();
    if (x < 0 || y < 0 || x >= size.width() || y >= size.height()) return {};
    const bool left = x < Edge, right = x >= size.width() - Edge;
    const bool top = y < Edge, bottom = y >= size.height() - Edge;
    if (y >= size.height() - Corner) {
        if (x < Corner) return Qt::LeftEdge | Qt::BottomEdge;
        if (x >= size.width() - Corner) return Qt::RightEdge | Qt::BottomEdge;
    }
    if ((left || top) && x < Corner && y < Corner) return Qt::LeftEdge | Qt::TopEdge;
    if ((right || top) && x >= size.width() - Corner && y < Corner) return Qt::RightEdge | Qt::TopEdge;
    if (left) return Qt::LeftEdge;
    if (right) return Qt::RightEdge;
    if (top) return Qt::TopEdge;
    if (bottom) return Qt::BottomEdge;
    return {};
}
}
