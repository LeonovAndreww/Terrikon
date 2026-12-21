/*****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#include "window_theme.hpp"

#include <QApplication>
#include <QStyleHints>

namespace terrikon {

void WindowTheme::install(QApplication &app, bool automaticStyle)
{
    if (!automaticStyle)
        return;

    // MainCtx already requests the preferred scheme via QStyleHints.
    // Qt and the system own the palette and native window/menu rendering,
    // including High Contrast. Fusion follows the Qt palette in dark mode.
    if (app.styleHints()->colorScheme() == Qt::ColorScheme::Dark)
        QApplication::setStyle(QStringLiteral("Fusion"));

    // Keep the player menu spacing without overriding native colours.
    app.setStyleSheet(QStringLiteral(
        "QMenu { padding: 6px 0px; }"
        "QMenu::item { padding: 7px 32px 7px 30px; }"
        "QMenu::separator { height: 1px; margin: 5px 12px; }"
        "QMenu::icon { padding-left: 10px; }"
        "QMenu::indicator { width: 14px; height: 14px; left: 9px; }"));
}

}
