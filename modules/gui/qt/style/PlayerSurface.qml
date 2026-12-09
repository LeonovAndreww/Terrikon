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
import QtQuick

// The role, not the component that owns the surface, determines its material.
Rectangle {
    id: root

    enum Role { Panel, CompactPanel, EditingSheet }
    required property PlayerSurfaceTokens tokens
    property int role: PlayerSurface.Panel
    property color sheetBase: tokens.floatingFill

    radius: role === PlayerSurface.CompactPanel ? tokens.compactRadius : tokens.panelRadius
    color: role === PlayerSurface.EditingSheet ? tokens.sheetFill(sheetBase) : tokens.floatingFill
    opacity: role === PlayerSurface.EditingSheet ? tokens.sheetOpacity : 1
    border.width: role === PlayerSurface.EditingSheet ? 0 : tokens.outlineWidth
    border.color: tokens.floatingOutline
}
