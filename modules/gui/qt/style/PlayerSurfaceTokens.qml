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

QtObject {
    id: root

    required property real scale
    required property real panelOpacity
    required property real overlayOpacity

    property string preset: "classic"
    readonly property bool monochrome: preset === "mono"
    readonly property bool frosted: preset === "frosted"
    readonly property color frostTint: Qt.rgba(0.08, 0.10, 0.14, 0.72)
    readonly property color frostFallback: "#202631"

    readonly property color floatingFill: {
        if (monochrome)
            return "#181818"
        if (frosted)
            return frostFallback
        return Qt.rgba(0.09, 0.09, 0.09, sheetOpacity)
    }
    readonly property color floatingOutline: Qt.rgba(1, 1, 1, frosted ? 0.24 : 0.10)
    readonly property real sheetOpacity: (monochrome || frosted) ? 1 : 0.94 * boundedOpacity(panelOpacity)
    readonly property color noticeFill: monochrome ? "#111111" : frosted ? frostFallback
                                            : Qt.rgba(0, 0, 0, 0.73 * boundedOpacity(overlayOpacity))
    readonly property color gestureFill: (monochrome || frosted) ? noticeFill
                                            : Qt.rgba(0, 0, 0, 0.50 * boundedOpacity(overlayOpacity))
    readonly property color overlayText: "white"

    readonly property real panelRadius: Math.round(10 * scale)
    readonly property real compactRadius: Math.round(8 * scale)
    readonly property real outlineWidth: 1
    readonly property int popoverEnter: 150
    readonly property int popoverExit: 110
    readonly property real popoverStartScale: 0.96
    readonly property int panelFadeIn: 140
    readonly property int panelFadeOut: 120

    function sheetFill(base: color): color {
        if (!monochrome)
            return base
        // Retain the system palette's light/dark intent and contrast rather
        // than forcing a dark sheet underneath dark theme text.
        return base.hslLightness >= 0.5 ? "#f5f5f5" : "#212121"
    }

    function boundedOpacity(value: real): real {
        return isFinite(value) ? Math.max(0, Math.min(value, 1)) : 1
    }
}
