// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef VLC_QT_PREFERENCES_GEOMETRY_HPP
#define VLC_QT_PREFERENCES_GEOMETRY_HPP

#include "maininterface/window_geometry.hpp"

#include <QWidget>
#include <QWindow>

namespace prefs
{

inline void fitWindow(QWidget &dialog, const QRect &work, bool keepPosition)
{
    if (!work.isValid() || dialog.isMaximized() || dialog.isFullScreen())
        return;

    const QRect client = dialog.geometry();
    const auto *handle = dialog.windowHandle();
    const QMargins margins = handle ? handle->frameMargins() : QMargins{};
    const QRect geometry = WindowGeometry::fit(
        work, margins, client.size(), dialog.minimumSize(), dialog.maximumSize(),
        keepPosition ? std::optional<QPoint>(client.topLeft()) : std::nullopt);
    if (geometry != client)
        dialog.setGeometry(geometry); // QWidget::setGeometry uses the client rect.
}

}

#endif
