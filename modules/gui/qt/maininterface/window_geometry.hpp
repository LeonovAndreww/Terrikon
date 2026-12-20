/*****************************************************************************
 * Copyright (C) 2026 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *****************************************************************************/
#ifndef VLC_QT_WINDOW_GEOMETRY_HPP
#define VLC_QT_WINDOW_GEOMETRY_HPP

#include <QMargins>
#include <QRect>

#include <algorithm>
#include <optional>

namespace WindowGeometry
{
inline QSize clientLimit(const QRect &work, const QMargins &frame)
{
    return QSize(std::max(1, work.width() - frame.left() - frame.right()),
                 std::max(1, work.height() - frame.top() - frame.bottom()));
}

// All QWindow and QScreen geometry (including the frame) is in logical
// pixels. Only the dimensions requested by the vout need a DPR conversion.
inline QSize videoClientSize(unsigned width, unsigned height, qreal dpr,
                             QSize extra, QSize limit)
{
    const qreal w = width / dpr, h = height / dpr;
    const auto scale = std::min({qreal(1), std::max(0, limit.width() - extra.width()) / w,
                                 std::max(0, limit.height() - extra.height()) / h});
    return QSize(qRound(w * scale), qRound(h * scale)) + extra;
}

inline QRect fit(const QRect &work, const QMargins &frame, const QSize &desired,
                 const QSize &minimum, const QSize &maximum,
                 std::optional<QPoint> clientOrigin)
{
    const QSize limit = clientLimit(work, frame).boundedTo(maximum).expandedTo({1, 1});
    const auto size = desired.expandedTo(minimum).boundedTo(limit);
    const QSize outer = size.grownBy(frame);
    const QPoint inset(frame.left(), frame.top());
    const QPoint centered = work.topLeft() + QPoint((work.width() - outer.width()) / 2,
                                                   (work.height() - outer.height()) / 2);
    QPoint topLeft = clientOrigin ? *clientOrigin - inset : centered;
    if (!work.intersects(QRect(topLeft, outer)))
        topLeft = centered;
    topLeft.setX(std::clamp(topLeft.x(), work.x(), work.x() + std::max(0, work.width() - outer.width())));
    topLeft.setY(std::clamp(topLeft.y(), work.y(), work.y() + std::max(0, work.height() - outer.height())));
    return QRect(topLeft + inset, size);
}
}

#endif
