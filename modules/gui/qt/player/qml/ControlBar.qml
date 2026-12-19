/*****************************************************************************
 * Copyright (C) 2019 VLC authors and VideoLAN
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
import QtQuick.Templates as T
import QtQuick.Layouts
import QtQml.Models


import VLC.MainInterface
import VLC.Style
import VLC.Widgets as Widgets
import VLC.Player
import VLC.Playlist
import VLC.Util
import VLC.Terrikon

T.Pane {
    id: root

    enum TimeTextPosition {
        Hide,
        AboveSlider,
        LeftRightSlider
    }

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                            implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding)

    topInset: sliderY

    bottomPadding: VLCStyle.margin_xsmall

    readonly property real sliderY: mapFromItem(contentItem, 0, contentItem.sliderY).y
    property int textPosition: ControlBar.TimeTextPosition.AboveSlider
    property int identifier: -1
    property real sliderHeight: VLCStyle.heightBar_xxsmall
    property real bookmarksHeight: VLCStyle.controlBarBookmarksHeight
    property bool showRemainingTime: true
    property bool pixelAlignedPlaybackProgress: false

    // Terrikon: a live stream (a radio): nothing to seek, no end
    // On air instead of the bar: a live stream one cannot seek in, or a radio
    // (a sound only stream: a server of radio says it can seek, it cannot); a
    // live video of Twitch or YouTube, which can go back, keeps its bar
    readonly property bool _liveFixed: _live && (!Player.seekable || Player.videoTracks.count === 0)
    readonly property bool _live: (Player.playingState === Player.PLAYING_STATE_PLAYING
                                   || Player.playingState === Player.PLAYING_STATE_PAUSED)
                                  && (!Player.seekable || !Player.length.valid() || Player.length.toSeconds() <= 0)
                                  // a file's length comes at once: not taken for a stream while opening
                                  && Player.time.valid() && Player.time.toSeconds() >= 1

    property var menu: undefined

    signal requestLockUnlockAutoHide(bool lock)

    ///incomming signal to request all menu and popup to close
    signal forceUnlock()

    enabled: visible

    Keys.priority: Keys.AfterItem
    Keys.onPressed: (event) => root.Navigation.defaultKeyAction(event)
    Navigation.cancelAction: function() { History.previous(Qt.BacktabFocusReason) }

    Accessible.name: qsTr("Player controls")
    AccessibleCompat.id: "playerControlBar"

    function showChapterMarks() {
        if (contentItem.trackPositionSlider)
            contentItem.trackPositionSlider.showChapterMarks()
    }

    function applyMenu(menu) {
        if (root.menu === menu)
            return

        // NOTE: When applying a new menu we hide the previous one.
        if (menu)
            dismiss()

        root.menu = menu
    }

    function dismiss() {
        if ((typeof menu === undefined) || !menu)
            return
        if (menu.hasOwnProperty("dismiss"))
            menu.dismiss()
        else if (menu.hasOwnProperty("close"))
            menu.close()
    }

    readonly property ColorContext colorContext: ColorContext {
        id: theme
        colorSet: ColorContext.Window
    }

    TextMetrics {
        id: timeTextMetrics
        font.pixelSize: (textPosition === ControlBar.TimeTextPosition.LeftRightSlider) ? VLCStyle.fontSize_small
                                                                                       : VLCStyle.fontSize_normal
        text: {
            // This text metrics is used for both the time and length, as we want them to have the same width.
            // Length might not be reported in some cases, for that reason we should check both and use the bigger one.

            // Some extra space to compensate non-monospaced fonts ("-" takes more space than ":", double "-" for guarantee)
            return (Player.time.isSubHour() && Player.length.isSubHour()) ? "00--00" : "00--00--00"
        }
    }

    background: Rectangle {
        color: theme.bg.primary
    }

    contentItem: ColumnLayout {
        spacing: VLCStyle.margin_xsmall

        readonly property real sliderY: row2.y

        property alias trackPositionSlider: trackPositionSlider

        property alias mediaRemainingTime: mediaRemainingTime

        property alias playerControlLayout: playerControlLayout

        readonly property list<Item> strayItems: [
            T.Label {
                id: mediaTime

                Layout.preferredWidth: (textPosition === ControlBar.TimeTextPosition.LeftRightSlider) ? timeTextMetrics.width : -1

                text: {
                    const length = Player.length
                    return Player.time.formatHMS(length.isSubSecond() ? VLCTick.SubSecondFormattedAsMS : 0)
                }
                color: theme.fg.primary
                font: timeTextMetrics.font

                // Out of the way of the waveforms shown over the bar, and not
                // shown twice when the time is in the row of buttons
                opacity: ((trackPositionSlider._pointerOver
                           && textPosition === ControlBar.TimeTextPosition.AboveSlider)
                          || playerControlLayout.hasTimeWidget) ? 0 : 1
                Behavior on opacity { NumberAnimation { duration: VLCStyle.duration_short } }
                horizontalAlignment: Text.AlignHCenter

                // TODO: Do not use `Binding` when minimum Qt is 6.12:
                Binding {
                    target: mediaTime
                    property: "mutabilityGroup"
                    when: (mediaTime.mutabilityGroup !== undefined)
                    value: (Player.playingState === Player.PLAYING_STATE_PLAYING) ? Item.ModerateMutabilityGroup
                                                                                  : Item.StaticMutabilityGroup
                }

                anchors.left: (parent === pseudoRow) ? parent.left : undefined
                anchors.verticalCenter: (parent === pseudoRow) ? parent.verticalCenter : undefined
            },
            T.Label {
                id: mediaRemainingTime

                Layout.preferredWidth: (textPosition === ControlBar.TimeTextPosition.LeftRightSlider) ? timeTextMetrics.width : -1

                readonly property bool showRemainingTime: (MainCtx.showRemainingTime && Player.remainingTime.valid())

                text: showRemainingTime
                      ? "-" + Player.remainingTime.formatHMS()
                      : Player.length.formatHMS()
                color: mediaTime.color
                font: timeTextMetrics.font
                opacity: mediaTime.opacity
                horizontalAlignment: Text.AlignHCenter

                visible: root.showRemainingTime && !root._live

                // TODO: Do not use `Binding` when minimum Qt is 6.12:
                Binding {
                    target: mediaRemainingTime
                    property: "mutabilityGroup"
                    when: (mediaRemainingTime.mutabilityGroup !== undefined)
                    value: ((Player.playingState === Player.PLAYING_STATE_PLAYING) &&
                            mediaRemainingTime.showRemainingTime) ? Item.ModerateMutabilityGroup
                                                                  : Item.StaticMutabilityGroup
                }

                anchors.right: (parent === pseudoRow) ? parent.right : undefined
                anchors.verticalCenter: (parent === pseudoRow) ? parent.verticalCenter : undefined

                TapHandler {
                    onTapped: (eventPoint, button) => {
                        MainCtx.showRemainingTime = !MainCtx.showRemainingTime
                    }
                }

                HoverHandler {
                    id: mediaRemainingTimeHover
                    cursorShape: VLCStyle.pointerCursor
                }

                Widgets.ToolTipExt {
                    objectName: "playbackTimingToolTip"

                    readonly property real playbackSpeed: Player.rate
                    readonly property bool timingKnown: Player.remainingTime.valid()
                        && Player.remainingTime.toSeconds() > 0
                        && Number.isFinite(playbackSpeed) && playbackSpeed > 0
                    readonly property bool showRateAdjustedTime: mediaRemainingTime.showRemainingTime
                        && timingKnown && playbackSpeed !== 1
                    readonly property bool showFinishTime: timingKnown
                        && Player.playingState === Player.PLAYING_STATE_PLAYING
                        && Player.buffering >= 1 && Player.seekable && !root._live
                        && Player.url.toString().startsWith("file:")
                        && Player.ABloopState !== Player.ABLOOP_STATE_B
                        && MainPlaylistController.repeatMode !== PlaylistController.PLAYBACK_REPEAT_CURRENT

                    visible: mediaRemainingTimeHover.hovered && (showRateAdjustedTime || showFinishTime)
                    delay: VLCStyle.delayToolTipAppear
                    text: {
                        if (!visible)
                            return ""

                        const remaining = Player.remainingTime
                        const lines = []
                        if (showRateAdjustedTime) {
                            const adjusted = remaining.scale(1 / playbackSpeed)
                            lines.push(qsTr("%1 (%2x)")
                                .arg(adjusted.formatHMS()).arg(+playbackSpeed.toFixed(2)))
                        }
                        if (showFinishTime) {
                            const now = new Date()
                            const finish = new Date(now.getTime() + 1000 * remaining.toSeconds() / playbackSpeed)
                            const locale = Qt.locale()
                            const time = finish.toDateString() === now.toDateString()
                                ? finish.toLocaleTimeString(locale, Locale.ShortFormat)
                                : finish.toLocaleString(locale, Locale.ShortFormat)
                            lines.push(qsTr("Estimated finish: %1").arg(time))
                        }
                        return lines.join("\n")
                    }

                    x: (parent.width - width) / 2
                }
            },
            // Terrikon: on air, instead of a bar to seek in
            Row {
                id: onAirRow

                visible: root._liveFixed
                Layout.fillWidth: true
                spacing: VLCStyle.margin_xsmall

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: VLCStyle.dp(8, VLCStyle.scale)
                    height: width
                    radius: width / 2
                    color: "#E53935"

                    SequentialAnimation on opacity {
                        running: root._live && Player.playingState === Player.PLAYING_STATE_PLAYING
                        loops: Animation.Infinite
                        NumberAnimation { to: 0.35; duration: 900; easing.type: Easing.InOutSine }
                        NumberAnimation { to: 1; duration: 900; easing.type: Easing.InOutSine }
                    }
                }

                T.Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("On air")
                    color: mediaTime.color
                    font.pixelSize: VLCStyle.fontSize_normal
                    font.weight: Font.DemiBold
                }
            },
            SliderBar {
                id: trackPositionSlider

                visible: !root._liveFixed
                barHeight: root.sliderHeight
                pixelAlignedPlaybackProgress: root.pixelAlignedPlaybackProgress

                Accessible.role: Accessible.Slider
                Accessible.name: qsTr("Progress")
                AccessibleCompat.id: "progressSlider"

                Layout.fillWidth: true
                enabled: Player.playingState === Player.PLAYING_STATE_PLAYING || Player.playingState === Player.PLAYING_STATE_PAUSED

                Navigation.parentItem: root
                Navigation.downItem: playerControlLayout

                activeFocusOnTab: true

                focus: true

                Keys.onPressed: (event) => {
                    Navigation.defaultKeyAction(event)
                }
            },
            Loader {
                id: bookmarksLoader

                parent: root
                active: MainCtx.mediaLibraryAvailable
                source: "qrc:///qt/qml/VLC/MediaLibrary/Bookmarks.qml"

                x: root.leftPadding + trackPositionSlider.x + row2.Layout.leftMargin
                y: row2.y + row2.height + VLCStyle.margin_xxsmall
                width: trackPositionSlider.width

                onLoaded: {
                   item.barHeight = Qt.binding(function() { return bookmarksHeight })
                   item.controlBarHovered = Qt.binding(function() { return root.hovered })
                   item.yShift = Qt.binding(function() { return row2.height + VLCStyle.margin_xxsmall })
                }
            }
        ]

        ClipPanel {
            id: clipPanel

            nativeCropControls: MainCtx.nativeVideoChild && MainCtx.hasEmbededVideo
            Layout.preferredWidth: implicitWidth
            Layout.alignment: Qt.AlignLeft
            Layout.leftMargin: VLCStyle.margin_normal
            Layout.rightMargin: VLCStyle.margin_normal
            // Room for the sound waves above the seek bar, shown all the
            // time while making a clip
            Layout.bottomMargin: MainCtx.waveformStyle === "off" ? VLCStyle.margin_small
                                                                 : VLCStyle.dp(34, VLCStyle.scale)

            // Exporting must not be hidden away by the auto-hide timer
            property bool _holdsLock: false
            onVisibleChanged: {
                if (visible !== _holdsLock) {
                    _holdsLock = visible
                    root.requestLockUnlockAutoHide(visible)
                }
            }
        }

        Item {
            // BUG: RowLayout can not be used here
            // because of a Qt bug. (Height is
            // incorrectly determined. Could be
            // about nested layouting).

            id: pseudoRow
            Layout.fillWidth: true
            Layout.fillHeight: false
            Layout.leftMargin: VLCStyle.margin_normal
            Layout.rightMargin: VLCStyle.margin_normal

            implicitHeight: visible ? Math.max(mediaTime.implicitHeight, mediaRemainingTime.implicitHeight) : 0

            visible: children.length > 0

            children: {
                switch (textPosition) {
                case ControlBar.TimeTextPosition.AboveSlider:
                    return [mediaTime, mediaRemainingTime]
                case ControlBar.TimeTextPosition.Hide:
                case ControlBar.TimeTextPosition.LeftRightSlider:
                default:
                    return []
                }
            }
        }

        RowLayout {
            id: row2

            children: {
                switch (textPosition) {
                case ControlBar.TimeTextPosition.Hide:
                case ControlBar.TimeTextPosition.AboveSlider:
                    return [trackPositionSlider, onAirRow]
                case ControlBar.TimeTextPosition.LeftRightSlider:
                    return [mediaTime, trackPositionSlider, onAirRow, mediaRemainingTime]
                default:
                    return []
                }
            }

            visible: children.length > 0

            spacing: VLCStyle.margin_xsmall

            Layout.fillWidth: true
            Layout.fillHeight: false
            Layout.leftMargin: (textPosition === ControlBar.TimeTextPosition.LeftRightSlider) ? VLCStyle.margin_xsmall
                                                                                              : 0

            Layout.rightMargin: Layout.leftMargin
        }

        PlayerControlLayout {
            id: playerControlLayout

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: VLCStyle.margin_large
            Layout.rightMargin: VLCStyle.margin_large

            identifier: root.identifier

            implicitHeight: MainCtx.pinVideoControls ? VLCStyle.controlLayoutHeightPinned
                                                     : VLCStyle.controlLayoutHeight

            visible: !model?.empty ?? false

            Navigation.upItem: trackPositionSlider.enabled ? trackPositionSlider : root.Navigation.upItem

            onRequestLockUnlockAutoHide: (lock) => root.requestLockUnlockAutoHide(lock)

            onMenuOpened: (menu) => root.applyMenu(menu)

            Component.onCompleted: {
                root.forceUnlock.connect(playerControlLayout.forceUnlock)
            }
        }
    }
}
