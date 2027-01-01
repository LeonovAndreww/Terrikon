/*****************************************************************************
 * Copyright (C) 2026 the Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

import QtQuick
import QtQuick.Window
import QtQuick.Templates as T

import VLC.MainInterface
import VLC.Widgets as Widgets
import VLC.Style
import VLC.Util
import VLC.Player
import VLC.Playlist
import VLC.Menus
import VLC.Terrikon

// Terrikon: a small window over all the others while something plays, in
// one of four shapes:
//  - a card: the cover, and on hover the title, the buttons and the time
//  - round: the cover in a circle with the ring beating around it
//  - a strip: the cover, the title and the buttons over the visualization
//  - the visualization alone, a line or bars hanging over the desktop
// It is moved by dragging, resized from its corner (each shape keeps its own
// size), and its menu changes the shape or closes it. The visualization is
// the one chosen for music in the player.
Window {
    id: root

    // The visualization alone has nothing to show without one: the card
    readonly property int shape: (Visualizer.miniShape === 3 && chosenStyle === 0) ? 0 : Visualizer.miniShape
    // The visualization chosen in the player, none included
    readonly property int chosenStyle: Visualizer.style
    readonly property bool hovered: hover.hovered
    readonly property bool controlsShown: hovered || _keyboardControls
    property bool _keyboardControls: false

    onActiveChanged: {
        if (!active)
            _keyboardControls = false
    }
    readonly property bool playing: Player.playingState === Player.PLAYING_STATE_PLAYING
    readonly property url coverSource: (Player.artwork && Player.artwork.toString())
                                       ? VLCAccessImage.uri(Player.artwork) : VLCStyle.noArtAlbumCover

    readonly property var surfaceTokens: VLCStyle.playerSurfaces
    readonly property color accent: Visualizer.color
    readonly property color accent2: Visualizer.color2

    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool
    // A window of its own: not hidden or minimized along with the player
    transientParent: null
    title: qsTr("Visualizer")

    minimumWidth: shape === 2 ? 200 : 80
    minimumHeight: shape === 2 ? 44 : (shape === 3 ? 24 : 80)

    // Music only: a video goes on in picture in picture with its picture
    visible: Player.playingState !== Player.PLAYING_STATE_STOPPED && Player.videoTracks.count === 0

    function _applySize() {
        const s = Visualizer.miniSize(shape)
        width = s.width
        height = s.height
    }

    onShapeChanged: _applySize()

    Component.onCompleted: {
        _applySize()
        const p = Visualizer.miniPlace(Qt.size(width, height))
        x = p.x
        y = p.y
    }

    // The size is kept a moment after resizing stops
    onWidthChanged: { sizeSaver.restart(); placeKeeper.restart() }
    onHeightChanged: { sizeSaver.restart(); placeKeeper.restart() }
    onXChanged: placeKeeper.restart()
    onYChanged: placeKeeper.restart()

    // Once moved or resized: whole on its screen, clear of the task bar
    // (which would cover it otherwise), and kept there
    Timer {
        id: placeKeeper
        interval: 600
        onTriggered: {
            const p = Visualizer.miniClamp(Qt.point(root.x, root.y), Qt.size(root.width, root.height))
            if (p.x !== root.x || p.y !== root.y) {
                root.x = p.x
                root.y = p.y
            }
            Visualizer.miniPosition = p
        }
    }
    Timer {
        id: sizeSaver
        interval: 500
        onTriggered: Visualizer.setMiniSize(root.shape, Qt.size(root.width, root.height))
    }

    // Off, and not shown again on minimizing until the player is back
    function _close() {
        Visualizer.miniWindow = false
        Visualizer.miniDismissed = true
    }

    function _openPlayer() {
        MainCtx.intfMainWindow.show()
        MainCtx.intfMainWindow.raise()
        MainCtx.intfMainWindow.requestActivate()
        MainCtx.playerView = true
    }

    function _showMenu(globalPos) {
        const mark = (on) => on ? "✓  " : "     "
        const items = [root.playing ? qsTr("Pause") : qsTr("Play"), qsTr("Open the player")]
        const shapes = Visualizer.miniShapeNames
        for (let i = 0; i < shapes.length; ++i)
            items.push(mark(i === root.shape) + qsTr("Shape: %1").arg(shapes[i]))
        items.push(qsTr("Close the mini window"))
        menu.popup(globalPos, items)
    }

    StringListMenu {
        id: menu
        ctx: MainCtx
        onSelected: (index, text) => {
            const shapes = Visualizer.miniShapeNames.length
            if (index === 0)
                MainPlaylistController.togglePlayPause()
            else if (index === 1)
                root._openPlayer()
            else if (index < 2 + shapes)
                Visualizer.miniShape = index - 2
            else
                root._close()
        }
    }

    // Everything sits in here, so the hover covers the whole window
    Item {
        id: content
        anchors.fill: parent
        focus: true

        Keys.priority: Keys.AfterItem
        Keys.onPressed: (event) => {
            if (root._keyboardControls || (event.key !== Qt.Key_Tab && event.key !== Qt.Key_Backtab)
                    || (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)))
                return
            root._keyboardControls = true
            const reverse = event.key === Qt.Key_Backtab || (event.modifiers & Qt.ShiftModifier)
            const first = reverse ? backButton.nextItemInFocusChain(false) : backButton
            first.forceActiveFocus(reverse ? Qt.BacktabFocusReason : Qt.TabFocusReason)
            event.accepted = true
        }

        HoverHandler { id: hover }

        PlayerVolumeWheel {
            onAdjusted: volumeHint.show()
        }

        Rectangle {
            id: volumeHint
            objectName: "miniVolumeHint"
            function show() { opacity = 1; volumeHintTimer.restart() }
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: parent.top
            anchors.topMargin: 6
            width: volumeHintText.implicitWidth + 16
            height: volumeHintText.implicitHeight + 6
            radius: height / 2
            color: root.surfaceTokens.noticeFill
            opacity: 0
            z: 2
            Behavior on opacity { NumberAnimation { duration: root.surfaceTokens.controlTransition } }
            Text {
                id: volumeHintText
                anchors.centerIn: parent
                text: Math.round(Player.volume * 100) + " %"
                color: root.surfaceTokens.overlayText
                font.pixelSize: 12
            }
            Timer { id: volumeHintTimer; interval: 900; onTriggered: volumeHint.opacity = 0 }
        }

        // Windows lets the mouse through fully transparent pixels: an all
        // but invisible ground keeps the whole window in reach
        Rectangle {
            anchors.fill: parent
            radius: root.surfaceTokens.panelRadius
            color: Qt.rgba(0, 0, 0, 1 / 255)
        }

        // Moving, the menu, a double click for the player; a click pauses
        // where there are no buttons
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            cursorShape: VLCStyle.pointerCursor

            property point _press
            property bool _moved: false

            onPressed: (mouse) => {
                _press = Qt.point(mouse.x, mouse.y)
                _moved = false
            }
            onPositionChanged: (mouse) => {
                if (!pressed || _moved || !(mouse.buttons & Qt.LeftButton))
                    return
                if (Math.abs(mouse.x - _press.x) + Math.abs(mouse.y - _press.y) > 4) {
                    _moved = true
                    root.startSystemMove()
                }
            }
            onReleased: {
                if (_moved)
                    Visualizer.miniPosition = Qt.point(root.x, root.y)
            }
            onClicked: (mouse) => {
                if (mouse.button === Qt.RightButton)
                    root._showMenu(Qt.point(root.x + mouse.x, root.y + mouse.y))
                else if (!_moved && (root.shape === 1 || root.shape === 3))
                    clickTimer.restart()
            }
            onDoubleClicked: {
                clickTimer.stop()
                root._openPlayer()
            }
        }

        Timer {
            id: clickTimer
            interval: Qt.styleHints.mouseDoubleClickInterval
            onTriggered: MainPlaylistController.togglePlayPause()
        }

        Loader {
            anchors.fill: parent
            sourceComponent: [cardShape, roundShape, stripShape, bareShape][root.shape] ?? cardShape
        }

        // Resizing from the bottom right corner
        MouseArea {
            width: 18
            height: 18
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            visible: root.hovered
            cursorShape: Qt.SizeFDiagCursor
            onPressed: root.startSystemResize(Qt.RightEdge | Qt.BottomEdge)

            Text {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 2
                text: "◢"
                font.pixelSize: 10
                color: root.surfaceTokens.overlaySecondaryText
            }
        }

        // Back to the player and close, as in the picture in picture of a
        // video
        Row {
            id: windowButtons
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 6
            spacing: 4
            visible: root.controlsShown
            z: 1

            RoundButton {
                id: backButton
                size: 22
                image: SVGColorImage.colorize("qrc:///icons/compact_player_exit.svg").color1("white").uri()
                tip: qsTr("Back to the player")
                onClicked: root._openPlayer()
            }
            RoundButton {
                size: 22
                iconGlyph: VLCIcons.close
                tip: qsTr("Close")
                onClicked: root._close()
            }
        }
    }

    // --- pieces shared by the shapes

    component RoundButton: PlayerActionButton {
        id: button

        property string iconGlyph: ""
        property url image: ""
        property string tip: ""
        property real size: 32

        text: tip
        width: size
        height: size
        hoverEnabled: true

        background: Rectangle {
            radius: width / 2
            color: button.hovered || button.visualFocus || button.down ? root.surfaceTokens.mediaControlHoverFill
                                                                       : root.surfaceTokens.mediaControlFill
            border.width: button.visualFocus ? Math.max(1, root.surfaceTokens.outlineWidth) : 0
            border.color: root.surfaceTokens.overlayText
            Behavior on color { ColorAnimation { duration: root.surfaceTokens.controlTransition } }
        }

        contentItem: Item {
            Widgets.IconLabel {
                anchors.centerIn: parent
                visible: button.iconGlyph !== ""
                text: button.iconGlyph
                font.pixelSize: button.size * 0.62
                color: root.surfaceTokens.overlayText
            }

            Image {
                anchors.centerIn: parent
                visible: button.image.toString() !== ""
                source: button.image
                sourceSize: Qt.size(button.size * 0.55, button.size * 0.55)
            }
        }

        Text {
            // The hint can overlap its button in the short strip. Keep it
            // out of the popup overlay so the button still gets the click.
            parent: content
            z: 3
            enabled: false
            Accessible.ignored: true
            visible: button.hovered && button.tip !== ""
            text: button.tip
            padding: VLCStyle.margin_xsmall
            font.pixelSize: VLCStyle.fontSize_normal
            width: Math.min(implicitWidth, content.width)
            wrapMode: Text.WordWrap
            x: Math.max(0, Math.min(button.mapToItem(content, 0, 0).x, content.width - width))
            y: {
                const top = button.mapToItem(content, 0, 0).y
                const gap = VLCStyle.margin_xxxsmall
                const above = top - height - gap
                const below = top + button.height + gap
                return Math.max(0, Math.min(above >= 0 ? above : below, content.height - height))
            }
            color: hintTheme.fg.primary

            ColorContext {
                id: hintTheme
                palette: VLCStyle.palette
                colorSet: ColorContext.Tooltip
            }

            Rectangle {
                anchors.fill: parent
                z: -1
                radius: VLCStyle.dp(4, VLCStyle.scale)
                color: hintTheme.bg.primary
                border.color: hintTheme.border
            }
        }

        HoverHandler { cursorShape: VLCStyle.pointerCursor }
    }

    component Controls: Row {
        property real size: 32
        spacing: size * 0.25

        RoundButton {
            size: parent.size * 0.85
            anchors.verticalCenter: parent.verticalCenter
            iconGlyph: VLCIcons.previous
            tip: qsTr("Previous")
            onClicked: MainPlaylistController.prev()
        }
        RoundButton {
            size: parent.size
            anchors.verticalCenter: parent.verticalCenter
            iconGlyph: root.playing ? VLCIcons.pause_filled : VLCIcons.play_filled
            tip: root.playing ? qsTr("Pause") : qsTr("Play")
            onClicked: MainPlaylistController.togglePlayPause()
        }
        RoundButton {
            size: parent.size * 0.85
            anchors.verticalCenter: parent.verticalCenter
            iconGlyph: VLCIcons.next
            tip: qsTr("Next")
            onClicked: MainPlaylistController.next()
        }
    }

    // Preserve the thin time track, with keyboard and accessibility input.
    component Progress: T.Slider {
        id: progress

        height: 10
        padding: 0
        focusPolicy: Qt.StrongFocus
        from: 0
        to: 1
        stepSize: 0.01
        value: Player.position
        enabled: Player.seekable
        onMoved: Player.position = value
        Accessible.name: qsTr("Playback position")

        background: Rectangle {
            x: 0
            y: progress.height - height
            width: progress.width
            height: progress.visualFocus ? 5 : 3
            color: root.surfaceTokens.mediaProgressTrack
            Rectangle {
                width: parent.width * progress.position
                height: parent.height
                color: root.accent
            }

            Rectangle {
                anchors.fill: parent
                visible: progress.visualFocus
                color: "transparent"
                border.color: root.surfaceTokens.overlayText
            }
        }

        HoverHandler { enabled: progress.enabled; cursorShape: VLCStyle.pointerCursor }
    }

    component Titles: Column {
        property real size: 13
        spacing: 1

        Text {
            width: parent.width
            text: Player.title
            elide: Text.ElideRight
            color: root.surfaceTokens.overlayText
            font.pixelSize: parent.size
            font.weight: Font.DemiBold
        }
        Text {
            width: parent.width
            text: Player.artist
            visible: text !== ""
            elide: Text.ElideRight
            color: root.surfaceTokens.overlaySecondaryText
            font.pixelSize: parent.size * 0.85
        }
    }

    // --- the shapes

    Component {
        id: cardShape

        Item {
            Widgets.ImageExt {
                id: cardCover
                anchors.fill: parent
                radius: root.surfaceTokens.panelRadius
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                cache: false
                sourceSize: Qt.size(640, 640)   // fixed: not decoded again at each step of a resize
                source: root.coverSource
            }

            // The ring: around the cover cut round, over the cover darkened
            Rectangle {
                anchors.fill: parent
                radius: root.surfaceTokens.panelRadius
                visible: root.chosenStyle === 1
                color: root.surfaceTokens.artworkScrim
            }
            AudioVisualizer {
                id: cardRing
                anchors.centerIn: parent
                width: Math.min(parent.width, parent.height)
                height: width
                visible: root.chosenStyle === 1
                style: 1
                cover: cardRoundCover
                color: root.accent
                color2: root.accent2
                gradient: Visualizer.gradient
                byHeight: Visualizer.colorByHeight
            }
            Widgets.ImageExt {
                id: cardRoundCover
                anchors.centerIn: parent
                visible: root.chosenStyle === 1
                width: Math.round(Math.min(parent.width, parent.height) * 0.48)
                height: width
                radius: width / 2
                scale: 1 + cardRing.level * 0.05
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                cache: false
                sourceSize: Qt.size(640, 640)
                source: visible ? root.coverSource : ""
            }

            // The visualization along the bottom, over a shade
            Rectangle {
                visible: root.chosenStyle > 1
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: parent.height * 0.4
                radius: root.surfaceTokens.panelRadius
                gradient: Gradient {
                    GradientStop { position: 0; color: "transparent" }
                    GradientStop { position: 1; color: root.surfaceTokens.artworkScrim }
                }
            }
            // to the edges of the card, kept inside its rounded corners
            AudioVisualizer {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: parent.height * 0.3
                visible: root.chosenStyle > 1
                fill: true
                bottomRadius: root.surfaceTokens.panelRadius
                style: root.chosenStyle
                color: root.accent
                color2: root.accent2
                gradient: Visualizer.gradient
                byHeight: Visualizer.colorByHeight
            }

            // On hover or keyboard navigation: title, buttons and time
            Rectangle {
                anchors.fill: parent
                radius: root.surfaceTokens.panelRadius
                color: root.surfaceTokens.artworkTextScrim
                opacity: root.controlsShown ? 1 : 0
                visible: root.controlsShown || opacity > 0
                enabled: root.controlsShown
                Behavior on opacity { NumberAnimation { duration: root.surfaceTokens.controlTransition } }

                Titles {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 10
                    // clear of the two buttons in the corner
                    anchors.rightMargin: 10 + 2 * 22 + 4 + 6
                    size: Math.max(10, Math.min(15, root.width / 18))
                }
                Controls {
                    anchors.centerIn: parent
                    size: Math.max(22, Math.min(48, root.width / 5))
                }
                Progress {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: 8
                }
            }
        }
    }

    Component {
        id: roundShape

        Item {
            readonly property real side: Math.min(width, height)

            AudioVisualizer {
                id: ring
                anchors.centerIn: parent
                width: parent.side
                height: parent.side
                style: root.chosenStyle !== 0 ? 1 : 0 // round: a ring, if any
                cover: roundCover
                color: root.accent
                color2: root.accent2
                gradient: Visualizer.gradient
                byHeight: Visualizer.colorByHeight
            }

            Rectangle {
                anchors.centerIn: roundCover
                width: roundCover.width + 6
                height: width
                radius: width / 2
                color: root.surfaceTokens.artworkScrim
                scale: roundCover.scale
            }

            Widgets.ImageExt {
                id: roundCover
                anchors.centerIn: parent
                width: Math.round(parent.side * 0.48)
                height: width
                radius: width / 2
                scale: 1 + ring.level * 0.05
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                cache: false
                sourceSize: Qt.size(640, 640)   // fixed: not decoded again at each step of a resize
                source: root.coverSource
            }

            // On hover or keyboard navigation: buttons and time on the cover
            Rectangle {
                anchors.centerIn: roundCover
                width: roundCover.width
                height: width
                radius: width / 2
                color: root.surfaceTokens.artworkScrim
                scale: roundCover.scale   // beating with the cover
                opacity: root.controlsShown ? 1 : 0
                visible: root.controlsShown || opacity > 0
                enabled: root.controlsShown
                Behavior on opacity { NumberAnimation { duration: root.surfaceTokens.controlTransition } }

                Controls {
                    anchors.centerIn: parent
                    size: Math.max(16, parent.width / 4.5)
                }
                Progress {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: parent.height * 0.18
                    width: parent.width * 0.6
                }
            }
        }
    }

    Component {
        id: stripShape

        Item {
            Rectangle {
                anchors.fill: parent
                radius: root.surfaceTokens.panelRadius
                color: root.surfaceTokens.floatingFill
                border.color: root.surfaceTokens.floatingOutline
            }
            AudioVisualizer {
                anchors.fill: parent
                anchors.margins: 4
                opacity: 0.45
                fill: true
                visible: root.chosenStyle > 1
                style: root.chosenStyle
                color: root.accent
                color2: root.accent2
                gradient: Visualizer.gradient
                byHeight: Visualizer.colorByHeight
            }
            // the ring around the cover, made round and smaller for it
            AudioVisualizer {
                id: stripRing
                visible: root.chosenStyle === 1
                anchors.centerIn: stripCover
                width: stripCover.extent
                height: width
                style: 1
                cover: stripCover
                color: root.accent
                color2: root.accent2
                gradient: Visualizer.gradient
                byHeight: Visualizer.colorByHeight
            }
            Widgets.ImageExt {
                id: stripCover
                readonly property bool round: root.chosenStyle === 1
                readonly property real minimumExtent: 32
                readonly property real titleSpacing: round ? 20 : 12
                readonly property real extent: Math.min(parent.height,
                    Math.max(minimumExtent, stripControls.x - titleSpacing - stripTitle.minimumWidth))
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: round ? extent * 0.25 + 4 : 8
                width: round ? Math.round(extent * 0.5) : extent - 16
                height: width
                radius: round ? width / 2 : 6
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                cache: false
                sourceSize: Qt.size(640, 640)   // fixed: not decoded again at each step of a resize
                source: root.coverSource
            }
            Controls {
                id: stripControls
                // Use separate columns when the two rows cannot fit above the seek bar.
                readonly property real windowButtonsBottom: windowButtons.y + windowButtons.height + 4
                readonly property real preferredSize: Math.max(20, Math.min(36, root.height * 0.45))
                readonly property bool sideBySide: stripProgress.y - windowButtonsBottom < preferredSize
                readonly property real leadingSpace: stripCover.minimumExtent
                    + stripCover.titleSpacing + stripTitle.minimumWidth
                anchors.right: parent.right
                anchors.rightMargin: sideBySide ? parent.width - windowButtons.x + 4 : 10
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: sideBySide ? 0
                    : Math.max(0, windowButtonsBottom + height / 2 - parent.height / 2)
                // Two 0.85-size buttons, one full-size button and two 0.25-size gaps.
                size: Math.max(20, Math.min(preferredSize,
                    (parent.width - anchors.rightMargin - leadingSpace) / 3.2))
            }
            Titles {
                id: stripTitle
                readonly property real minimumWidth: 24
                anchors.left: stripCover.right
                anchors.right: stripControls.left
                anchors.leftMargin: stripCover.round ? stripCover.extent * 0.25 + 6 : 10
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                size: Math.max(10, Math.min(15, root.height / 5.5))
            }
            Progress {
                id: stripProgress
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                anchors.bottomMargin: 2
            }
        }
    }

    Component {
        id: bareShape

        Item {
            // Only seen on hover, to show where to take it
            Rectangle {
                anchors.fill: parent
                radius: root.surfaceTokens.compactRadius
                color: root.surfaceTokens.gestureFill
                border.color: root.surfaceTokens.floatingOutline
                opacity: root.hovered ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: root.surfaceTokens.controlTransition } }
            }
            AudioVisualizer {
                anchors.fill: parent
                anchors.margins: 2
                fill: true
                style: root.chosenStyle
                color: root.accent
                color2: root.accent2
                gradient: Visualizer.gradient
                byHeight: Visualizer.colorByHeight
            }
        }
    }
}
