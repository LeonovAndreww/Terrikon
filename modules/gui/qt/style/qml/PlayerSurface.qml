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
import QtQuick.Window

// The role, not the component that owns the surface, determines its material.
Rectangle {
    id: root

    enum Role { Panel, CompactPanel, EditingSheet }
    required property PlayerSurfaceTokens tokens
    property int role: PlayerSurface.Panel
    property color sheetBase: tokens.floatingFill
    property ShaderEffectSource backdrop
    // Accessibility override for popovers using the system contrast palette.
    property bool forceSolid: false
    property color solidFill: tokens.floatingFill
    property color solidOutline: tokens.floatingOutline
    // Load only in eligible surfaces, and never bind a texture from another window.
    readonly property bool drawMaterial: !forceSolid && tokens.capturesBackdrop && role !== PlayerSurface.EditingSheet
        && visible && width > 0 && height > 0 && !!backdrop?.sourceItem
        && Window.window !== null && backdrop.Window.window === Window.window
        && GraphicsInfo.shaderType === GraphicsInfo.RhiShader

    radius: role === PlayerSurface.CompactPanel ? tokens.compactRadius : tokens.panelRadius
    color: forceSolid ? solidFill
           : role === PlayerSurface.EditingSheet ? tokens.sheetFill(sheetBase)
           : drawMaterial ? "transparent" : tokens.floatingFill
    opacity: forceSolid ? 1 : role === PlayerSurface.EditingSheet ? tokens.sheetOpacity : 1
    border.width: role === PlayerSurface.EditingSheet || drawMaterial ? 0 : tokens.outlineWidth
    border.color: forceSolid ? solidOutline : tokens.floatingOutline

    // Reading the visual parent chain makes the map reactive to the ordinary
    // geometry and scale changes of the scene, including Popup's Overlay.
    // This renderer assumes affine Qt Quick item geometry (no custom 3D transforms).
    function trackGeometry(item: Item) {
        for (let ancestor = item; ancestor !== null; ancestor = ancestor.parent) {
            ancestor.x; ancestor.y; ancestor.width; ancestor.height
            ancestor.rotation; ancestor.scale; ancestor.transformOrigin
        }
    }

    Loader {
        anchors.fill: parent
        // Borders and fill replace the rectangle, earlier than its normal content.
        z: -1
        active: root.drawMaterial
        sourceComponent: ShaderEffect {
            id: surfaceMaterial
            readonly property ShaderEffectSource source: root.backdrop
            readonly property real strength: root.tokens.strength
            readonly property color tint: root.tokens.materialTint
            readonly property color fallback: root.tokens.materialFallback
            readonly property color outline: root.tokens.floatingOutline
            readonly property vector2d bounds: Qt.vector2d(width, height)
            readonly property real corner: root.radius
            readonly property real opticalBand: root.tokens.opticalBand
            readonly property real opticalDisplacement: root.tokens.opticalDisplacement * strength
            readonly property real opticalHighlight: root.tokens.opticalHighlight * strength
            readonly property real outlineWidth: root.tokens.outlineWidth
            readonly property var sampleMap: {
                const item = source?.sourceItem
                if (!item || item.width <= 0 || item.height <= 0)
                    return [Qt.vector2d(-2, -2), Qt.vector2d(0, 0), Qt.vector2d(0, 0)]
                root.trackGeometry(root)
                root.trackGeometry(item)
                const a = root.mapToItem(item, 0, 0)
                const b = root.mapToItem(item, width, 0)
                const c = root.mapToItem(item, 0, height)
                return [Qt.vector2d(a.x / item.width, a.y / item.height),
                        Qt.vector2d((b.x - a.x) / item.width, (b.y - a.y) / item.height),
                        Qt.vector2d((c.x - a.x) / item.width, (c.y - a.y) / item.height)]
            }
            readonly property vector2d sourceOrigin: sampleMap[0]
            readonly property vector2d sourceRight: sampleMap[1]
            readonly property vector2d sourceDown: sampleMap[2]
            fragmentShader: "qrc:///shaders/PlayerFrost.frag.qsb"
        }
    }
}
