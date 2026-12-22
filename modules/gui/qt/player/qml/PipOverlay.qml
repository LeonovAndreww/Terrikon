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
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Templates as T

import VLC.MainInterface
import VLC.Player
import VLC.PlayerControls
import VLC.Playlist
import VLC.Style
import VLC.Util
import VLC.Widgets as Widgets
import VLC.Terrikon

// Controls of the picture in picture window, shown while the pointer is
// over it, as browsers do: title, back to the player and close at the top,
// back/play/forward in the middle, seek bar, time and sound at the bottom.
// The window is dragged by its video.
Item {
    id: root

    readonly property var surfaceTokens: VLCStyle.playerSurfaces
    readonly property bool shown: hover.hovered || seek.pressed || _keyboardControls
    readonly property bool _windowActive: Window.active
    property bool _keyboardControls: false

    on_WindowActiveChanged: {
        if (!_windowActive)
            _keyboardControls = false
    }

    onVisibleChanged: {
        if (!visible)
            _keyboardControls = false
    }

    function beginKeyboardNavigation(reverse) {
        if (_keyboardControls)
            return false
        _keyboardControls = true
        const first = reverse ? backButton.nextItemInFocusChain(false) : backButton
        first.forceActiveFocus(reverse ? Qt.BacktabFocusReason : Qt.TabFocusReason)
        return true
    }

    function _time(seconds) {
        seconds = Math.max(0, Math.floor(seconds))
        const h = Math.floor(seconds / 3600)
        const m = Math.floor(seconds / 60) % 60
        const s = seconds % 60
        const pad = (n) => (n < 10 ? "0" : "") + n
        return h > 0 ? h + ":" + pad(m) + ":" + pad(s) : m + ":" + pad(s)
    }

    HoverHandler {
        id: hover
        // the pointer shows over the video too (it hid until over a button)
        cursorShape: Qt.ArrowCursor
    }

    // the wheel sets the volume, as on video sites
    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: (event) => {
            const step = event.angleDelta.y > 0 ? 0.05 : -0.05
            Player.volume = Math.max(0, Math.min(1.25, Player.volume + step))
            if (Player.muted && step > 0)
                Player.muted = false
        }
    }

    // Dragging the video moves the window; a click plays or pauses
    DragHandler {
        target: null
        onActiveChanged: {
            if (active)
                MainCtx.intfMainWindow.startSystemMove()
        }
    }

    // Behind the controls: their clicks must not also toggle the video.
    MouseArea {
        anchors.fill: parent
        onClicked: MainPlaylistController.togglePlayPause()
    }

    // A white icon button on the dark overlay, with a round hover
    component OverlayButton: PlayerActionButton {
        id: button

        property string glyph: ""
        property url image: ""
        property real size: VLCStyle.icon_normal
        property string tip: ""
        Accessible.name: tip

        implicitWidth: size + VLCStyle.margin_small * 2
        implicitHeight: implicitWidth
        hoverEnabled: true

        T.ToolTip.visible: hovered && tip !== ""
        T.ToolTip.delay: 600
        T.ToolTip.text: tip

        background: Rectangle {
            radius: width / 2
            color: button.hovered || button.visualFocus ? root.surfaceTokens.mediaControlHoverFill
                                                         : root.surfaceTokens.mediaControlFill
            border.width: button.visualFocus ? root.surfaceTokens.outlineWidth : 0
            border.color: root.surfaceTokens.overlayText
            Behavior on color { ColorAnimation { duration: root.surfaceTokens.controlTransition } }
        }

        contentItem: Item {
            Text {
                visible: button.glyph !== ""
                anchors.centerIn: parent
                text: button.glyph
                color: root.surfaceTokens.overlayText
                font.family: VLCIcons.fontFamily
                font.pixelSize: button.size
            }
            Image {
                visible: button.image != ""
                anchors.centerIn: parent
                source: button.image
                sourceSize: Qt.size(button.size, button.size)
            }
        }

        HoverHandler { cursorShape: VLCStyle.pointerCursor }
    }

    Item {
        anchors.fill: parent

        opacity: root.shown ? 1 : 0
        visible: root.shown || opacity > 0
        enabled: root.shown
        Behavior on opacity { NumberAnimation { duration: root.surfaceTokens.controlTransition } }

        // Shading so white controls read on any picture
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: parent.height * 0.35
            gradient: Gradient {
                GradientStop { position: 0; color: root.surfaceTokens.videoOverlayEdge }
                GradientStop { position: 1; color: "transparent" }
            }
        }
        Rectangle {
            anchors.fill: parent
            color: root.surfaceTokens.videoOverlayVeil
        }
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: parent.height * 0.4
            gradient: Gradient {
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 1; color: root.surfaceTokens.videoOverlayEdge }
            }
        }

        // Top: title, back to the player, close
        RowLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: VLCStyle.margin_xxxsmall
            spacing: 0

            Text {
                Layout.fillWidth: true
                Layout.leftMargin: VLCStyle.margin_xsmall
                text: Player.name
                color: root.surfaceTokens.overlayText
                elide: Text.ElideRight
                font.pixelSize: VLCStyle.fontSize_normal
                font.weight: Font.DemiBold
            }

            OverlayButton {
                id: backButton
                image: SVGColorImage.colorize("qrc:///icons/compact_player_exit.svg").color1(root.surfaceTokens.overlayText).uri()
                size: VLCStyle.icon_small
                tip: qsTr("Back to the player") + TerrikonActions.hint("pip-toggle")
                onClicked: CompactPlayer.leave()
            }

            OverlayButton {
                glyph: VLCIcons.close
                size: VLCStyle.icon_small
                tip: qsTr("Close")
                // As in browsers: the video stops playing and goes back
                onClicked: {
                    MainPlaylistController.pause()
                    CompactPlayer.leave()
                }
            }
        }

        // Middle: the configured short jumps and play/pause
        RowLayout {
            anchors.centerIn: parent
            spacing: VLCStyle.margin_normal

            OverlayButton {
                glyph: VLCIcons.skip_back
                tip: qsTr("Back %1 s").arg(Player.shortJumpSeconds) + TerrikonActions.hint("jump-short")
                onClicked: Player.jumpBwd()
            }

            OverlayButton {
                glyph: (Player.playingState === Player.PLAYING_STATE_PLAYING) ? VLCIcons.pause_filled
                                                                               : VLCIcons.play_filled
                size: VLCStyle.icon_large
                tip: Player.playingState === Player.PLAYING_STATE_PLAYING ? qsTr("Pause") : qsTr("Play")
                onClicked: MainPlaylistController.togglePlayPause()
            }

            OverlayButton {
                glyph: VLCIcons.skip_for
                tip: qsTr("Forward %1 s").arg(Player.shortJumpSeconds) + TerrikonActions.hint("jump+short")
                onClicked: Player.jumpFwd()
            }
        }

        // Bottom: seek bar, time, sound
        ColumnLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.leftMargin: VLCStyle.margin_xsmall
            anchors.rightMargin: VLCStyle.margin_xsmall
            anchors.bottomMargin: VLCStyle.margin_xxxsmall
            spacing: -VLCStyle.dp(4, VLCStyle.scale)

            Widgets.SliderExt {
                id: seek

                Accessible.name: qsTr("Playback position")
                Layout.fillWidth: true
                enabled: Player.seekable
                from: 0
                to: 1
                value: Player.position
                color: root.surfaceTokens.overlayText
                onMoved: Player.position = value
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 0

                Text {
                    Layout.fillWidth: true
                    Layout.leftMargin: VLCStyle.margin_xxsmall
                    text: root._time(Player.time.toSeconds()) + " / " + root._time(Player.length.toSeconds())
                    color: root.surfaceTokens.overlayText
                    font.pixelSize: VLCStyle.fontSize_normal
                }

                // the player's own volume control: the same icon, the
                // percent, the tracks and the boost on hovering the speaker
                VolumeWidget {
                    sliderWidth: VLCStyle.dp(72, VLCStyle.scale)
                }
            }
        }
    }
}
