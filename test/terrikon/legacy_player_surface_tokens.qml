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

// The switch-based tokens as they were before the styles became JSON files.
// surface_styles.cpp checks that the built-in files reproduce them.
QtObject {
    id: root

    required property real scale
    required property real panelOpacity
    required property real overlayOpacity

    property string preset: "classic"
    property real transparency: 1
    readonly property real strength: boundedOpacity(transparency)
    readonly property bool monochrome: preset === "mono"
    // Each profile feeds the same material. Values are in logical pixels;
    // tint and rim carry their own alpha, independent of legacy opacity.
    readonly property var material: {
        switch (preset) {
        case "frosted":
            return { tint: Qt.rgba(0.08, 0.10, 0.14, 0.72), fallback: "#202631",
                     rim: 0.24, band: 0, displacement: 0, specular: 0, radius: 10 }
        case "fluid":
            return { tint: Qt.rgba(0.05, 0.08, 0.13, 0.74), fallback: "#1a2534",
                     rim: 0.20, band: 15, displacement: 7, specular: 0.14, radius: 17 }
        case "layered":
            return { tint: Qt.rgba(0.12, 0.14, 0.19, 0.92), fallback: "#262a38",
                     rim: 0.16, band: 0, displacement: 0, specular: 0, radius: 8 }
        default:
            return null
        }
    }
    readonly property bool usesBackdrop: material !== null
    readonly property bool capturesBackdrop: usesBackdrop && strength > 0
    readonly property color materialTint: usesBackdrop ? material.tint : "transparent"
    readonly property color materialFallback: usesBackdrop ? material.fallback : "transparent"
    readonly property real opticalBand: usesBackdrop ? material.band * scale : 0
    readonly property real opticalDisplacement: usesBackdrop ? material.displacement * scale : 0
    readonly property real opticalHighlight: usesBackdrop ? material.specular : 0

    readonly property color floatingFill: {
        if (monochrome)
            return "#181818"
        if (usesBackdrop)
            return materialFallback
        return Qt.rgba(0.09, 0.09, 0.09, sheetOpacity)
    }
    readonly property color floatingOutline: Qt.rgba(1, 1, 1, usesBackdrop ? material.rim : 0.10)
    readonly property real sheetOpacity: (monochrome || usesBackdrop) ? 1
        : 1 - strength * (1 - 0.94 * boundedOpacity(panelOpacity))
    readonly property color noticeFill: monochrome ? "#111111" : usesBackdrop ? materialFallback
                                            : Qt.rgba(0, 0, 0, 1 - strength * (1 - 0.73 * boundedOpacity(overlayOpacity)))
    readonly property color gestureFill: Qt.alpha(noticeFill, Math.max(0.58, noticeFill.a))
    readonly property color overlayText: "white"
    readonly property color overlaySecondaryText: "#d5d5d5"
    // A dark backing for secondary labels, not the decorative artwork shade.
    // At the lightest permitted backing, #d5d5d5 exceeds 4.5:1 over white.
    readonly property color artworkTextScrim: Qt.rgba(0, 0, 0, 1 - 0.34 * strength)
    readonly property color secondaryNoticeFill: noticeFill.a >= artworkTextScrim.a
        ? noticeFill : artworkTextScrim

    // Options drawn inside a dark, shared player surface.
    readonly property color optionFill: Qt.alpha(overlayText, monochrome ? 0.14 : 0.09)
    readonly property color optionHoverFill: Qt.alpha(overlayText, monochrome ? 0.23 : 0.18)
    readonly property color optionSelectedFill: overlayText
    readonly property color optionSelectedText: "#111111"
    readonly property color swatchOutline: Qt.rgba(0, 0, 0, 0.45)

    // Compact controls can sit directly on arbitrary artwork or a desktop.
    // Keep their white icons legible even over a white image at full strength.
    readonly property color mediaControlFill: Qt.alpha(noticeFill, Math.max(0.76, noticeFill.a))
    readonly property color mediaControlHoverFill: Qt.rgba(
        mediaControlFill.r + (1 - mediaControlFill.r) * 0.12,
        mediaControlFill.g + (1 - mediaControlFill.g) * 0.12,
        mediaControlFill.b + (1 - mediaControlFill.b) * 0.12,
        mediaControlFill.a)
    readonly property color mediaProgressTrack: Qt.alpha(overlayText, 0.27)
    readonly property color artworkScrim: Qt.rgba(0, 0, 0, 0.58)
    readonly property color videoOverlayVeil: Qt.rgba(0, 0, 0, 0.22)
    readonly property color videoOverlayEdge: Qt.rgba(0, 0, 0, 0.70)
    readonly property int controlTransition: 120
    readonly property int noticeHold: 1200
    readonly property int gestureHold: 900
    readonly property int gestureSweep: 520

    readonly property real panelRadius: Math.round((usesBackdrop ? material.radius : 10) * scale)
    readonly property real compactRadius: Math.round((usesBackdrop ? material.radius - 2 : 8) * scale)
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
