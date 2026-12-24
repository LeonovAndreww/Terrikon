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

    // Resolved parameters of the selected style (SurfaceStyle::toVariant());
    // the styles themselves are JSON files, see style/surfaces/README.md.
    required property var style
    property real transparency: 1
    readonly property real strength: boundedOpacity(transparency)
    readonly property bool usesBackdrop: style.glass
    readonly property bool capturesBackdrop: usesBackdrop && strength > 0
    // Values are in logical pixels; the tint carries its own alpha,
    // independent of legacy opacity. Glass falls back to the surface color.
    readonly property color materialTint: usesBackdrop ? style.tint : "transparent"
    readonly property color materialFallback: usesBackdrop ? style.surfaceColor : "transparent"
    readonly property real opticalBand: style.band * scale
    readonly property real opticalDisplacement: style.displacement * scale
    readonly property real opticalHighlight: style.highlight

    // Styles that follow the opacity settings let the picture show through.
    readonly property color floatingFill: style.followsOpacity
        ? Qt.alpha(style.surfaceColor, sheetOpacity) : style.surfaceColor
    readonly property color floatingOutline: Qt.rgba(1, 1, 1, style.outline)
    readonly property real sheetOpacity: style.followsOpacity
        ? 1 - strength * (1 - 0.94 * boundedOpacity(panelOpacity)) : 1
    readonly property color noticeFill: style.followsOpacity
        ? Qt.alpha(style.noticeColor, 1 - strength * (1 - 0.73 * boundedOpacity(overlayOpacity)))
        : style.noticeColor
    readonly property color gestureFill: Qt.alpha(noticeFill, Math.max(0.58, noticeFill.a))
    readonly property color overlayText: style.primaryText
    readonly property color overlaySecondaryText: style.secondaryText
    // A dark backing for secondary labels, not the decorative artwork shade.
    // At the lightest permitted backing, #d5d5d5 exceeds 4.5:1 over white.
    readonly property color artworkTextScrim: Qt.rgba(0, 0, 0, 1 - 0.34 * strength)
    readonly property color secondaryNoticeFill: noticeFill.a >= artworkTextScrim.a
        ? noticeFill : artworkTextScrim

    // Options drawn inside a shared player surface.
    readonly property color optionFill: Qt.alpha(overlayText, style.optionFill)
    readonly property color optionHoverFill: Qt.alpha(overlayText, style.optionHover)
    readonly property color optionSelectedFill: overlayText
    // Prefer the legacy ink when it meets contrast. For custom styles,
    // the selected fill can itself be dark, or fall between black and
    // near-black contrast thresholds.
    readonly property color optionSelectedText: {
        const lightness = luminance(optionSelectedFill)
        if ((lightness + 0.05) / (luminance("#111111") + 0.05) >= 4.5)
            return "#111111"
        return lightness >= 0.175 ? "black" : "white"
    }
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

    readonly property real panelRadius: Math.round(style.radius * scale)
    readonly property real compactRadius: Math.round(style.compactRadius * scale)
    readonly property real outlineWidth: 1
    readonly property int popoverEnter: 150
    readonly property int popoverExit: 110
    readonly property real popoverStartScale: 0.96
    readonly property int panelFadeIn: 140
    readonly property int panelFadeOut: 120

    function sheetFill(base: color): color {
        if (!style.neutralSheets)
            return base
        // Retain the system palette's light/dark intent and contrast rather
        // than forcing a dark sheet underneath dark theme text.
        return base.hslLightness >= 0.5 ? "#f5f5f5" : "#212121"
    }

    function luminance(c: color): real {
        const linear = (v) => v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4)
        return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b)
    }

    function boundedOpacity(value: real): real {
        return isFinite(value) ? Math.max(0, Math.min(value, 1)) : 1
    }
}
