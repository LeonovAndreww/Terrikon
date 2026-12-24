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

import VLC.Player
import VLC.Widgets as Widgets
import VLC.Style
import VLC.Util
import VLC.MainInterface
import VLC.Terrikon

T.ProgressBar {
    id: control

    readonly property real _hoveredScalingFactor: 1.8
    property int barHeight: VLCStyle.dp(5, VLCStyle.scale)
    property bool pixelAlignedPlaybackProgress: false
    readonly property bool _passivePlaybackProgress: pixelAlignedPlaybackProgress
                                                      && !_pointerOver && !visualFocus

    // Even a subpixel value change dirties the Qt progress control. Use
    // pixel steps at the same cadence as the clocks for the passive mini
    // player, without changing the seek state machine during interaction.
    function playbackPosition(position) {
        if (!_passivePlaybackProgress
                || !Number.isFinite(position) || position <= 0.0 || position >= 1.0)
            return position

        const pixels = Math.floor(availableWidth * Screen.devicePixelRatio)
        return (pixels > 0) ? Math.floor(position * pixels) / pixels : position
    }

    onAvailableWidthChanged: {
        if (pixelAlignedPlaybackProgress)
            fsm.playerUpdatePosition(playbackPosition(Player.position))
    }

    on_PassivePlaybackProgressChanged: {
        if (pixelAlignedPlaybackProgress)
            fsm.playerUpdatePosition(playbackPosition(Player.position))
    }
    readonly property real _scaledBarHeight: control.barHeight * _hoveredScalingFactor
    readonly property real _scaledY: (-control.barHeight / 2) * (control._hoveredScalingFactor - 1)

    property bool _isSeekPointsShown: true
    readonly property int _seekPointsDistance: VLCStyle.dp(2, VLCStyle.scale)
    readonly property int _seekPointsRadius: VLCStyle.dp(0.5, VLCStyle.scale)
    readonly property real _scaledSeekPointsRadius: _seekPointsRadius * _hoveredScalingFactor

    property bool _currentChapterHovered: false
    property real _tooltipPosition: (Widgets.PointingToolTipAttached.instance?.pos.x ?? 0.0) / width

    property color backgroundColor: theme.bg.primary
    property real touchHandlerMargin: VLCStyle.touchHandlerMargin

    // Pointer position along the bar while hovering, 0..1
    readonly property real _hoverPosition: hoverHandler.hovered
                                           ? Helpers.clamp(hoverHandler.point.position.x / control.width, 0, 1)
                                           : control.visualPosition
    readonly property bool _pointerOver: hoverHandler.hovered || dragHandler.active

    // The waveforms sit right above the bar, the tool tip and the frame
    // preview above them
    readonly property real _overlayGap: VLCStyle.margin_xxsmall
    // Follows the waves while they fade out too, so the preview above
    // does not drop when the pointer leaves
    readonly property real _tooltipLift: (trackWaveforms.visible && trackWaveforms.hasData)
                                         ? trackWaveforms.height + _overlayGap : 0

    Keys.onRightPressed: Player.jumpFwd()
    Keys.onLeftPressed: Player.jumpBwd()

    Accessible.onIncreaseAction: Player.jumpFwd()
    Accessible.onDecreaseAction: Player.jumpBwd()

    function showChapterMarks() {
        _isSeekPointsShown = true
        seekpointTimer.restart()
    }

    readonly property ColorContext colorContext: ColorContext {
        id: theme
        colorSet: ColorContext.Slider

        enabled: control.enabled
        focused: control.visualFocus
        hovered: hoverHandler.hovered
    }

    Timer {
        id: seekpointTimer
        running: Player.hasChapters && !hoverHandler.hovered && _isSeekPointsShown
        interval: 3000
        onTriggered: control._isSeekPointsShown = false
    }

    Widgets.PointingToolTipAttached.visible: (hoverHandler.hovered || dragHandler.active)

    Widgets.PointingToolTipAttached.text: {
        if (!Widgets.PointingToolTipAttached.instance?.visible)
            return ""

        let _text

        const length = Player.length
        if (hoverHandler.hovered)
            _text = length.scale(Widgets.PointingToolTipAttached.instance.pos.x / control.width)
        else
            _text = Player.time

        _text = _text.formatHMS(length.isSubSecond() ? VLCTick.SubSecondFormattedAsMS : 0)

        if (Player.hasChapters)
            _text += " - " + Player.chapters.getNameAtPosition(control._tooltipPosition)

        return _text
    }

    Widgets.PointingToolTipAttached.pos: Qt.point(hoverHandler.hovered ? Helpers.clamp(hoverHandler.point.position.x, 0, control.availableWidth)
                                                                       : (control.visualPosition * control.width),
                                                  -control._tooltipLift)

    // Thumbnails and waveforms of the playing file, built in the background
    // by ffmpeg and cached on disk; only local files have them
    ThumbnailStrip {
        id: thumbnailStrip

        // Decoding every frame of the file alongside the playing video
        // costs it GPU time and up to a GB of memory on 4K: the key frame
        // thumbnails do meanwhile, the dense ones are made while paused
        // (not while a file starts or stops, its path about to change)
        denseAllowed: Player.playingState === Player.PLAYING_STATE_PAUSED
    }

    WaveformLoader {
        id: waveformLoader
    }

    // Let playback start before ffmpeg competes for the disk
    Timer {
        id: mediaToolsDelay

        interval: 1500
        property int _tries: 0
        onTriggered: {
            // The quick thumbnails (frames sought one by one) need the
            // length: a file on a slow share may take a while to give it
            const length = Player.length.valid() ? Player.length.toSeconds() : 0
            if (length <= 0 && ++_tries < 40) {
                restart()
                return
            }
            control._loadThumbnails(length)
        }
    }

    Timer {
        id: wavesDelay

        interval: 1500
        onTriggered: control._loadWaves()
    }

    // Each runs ffmpeg: neither is started when it is turned off
    function _loadThumbnails(length) {
        // Player.url stays set after Stop: no reading a stopped file
        if (MainCtx.seekThumbnails && Player.isStarted) {
            thumbnailStrip.duration = Math.max(0, length)
            thumbnailStrip.loadUrl(Player.url)
        }
    }

    function _loadWaves() {
        if (MainCtx.waveformStyle !== "off" && Player.isStarted)
            waveformLoader.loadUrl(Player.url, control._slowWavesAllowed)
    }

    // Followed through properties: a settings reload notifies both, and
    // only a real change of either acts
    readonly property bool _thumbnailsOn: MainCtx.seekThumbnails
    on_ThumbnailsOnChanged: {
        thumbnailStrip.clear()
        if (mediaToolsDelay.running)
            return
        if (Player.length.valid())
            control._loadThumbnails(Player.length.toSeconds())
        else {
            // The length is not known yet: wait for it as on a new file
            mediaToolsDelay._tries = 0
            mediaToolsDelay.restart()
        }
    }

    readonly property bool _slowWavesAllowed: MainCtx.playerAids.slowWaveforms === true
    on_SlowWavesAllowedChanged: {
        waveformLoader.clear()
        if (!wavesDelay.running)
            control._loadWaves()
    }

    // A change between two styles keeps the waves loaded
    readonly property bool _wavesOff: MainCtx.waveformStyle === "off"
    on_WavesOffChanged: {
        waveformLoader.clear()
        if (!wavesDelay.running)
            control._loadWaves()
    }

    // Stopping cancels the loads, waiting or running; playing again,
    // even the same file (no input change then), loads them once more
    readonly property bool _playerStarted: Player.isStarted
    on_PlayerStartedChanged: control._reloadMediaTools(_playerStarted)

    function _reloadMediaTools(hasInput) {
        ClipSelection.close()
        MomentMarks.loadUrl(Player.url)
        thumbnailStrip.clear()
        waveformLoader.clear()
        // Stopped: nothing to read, and the old file may be gone
        if (!hasInput) {
            mediaToolsDelay.stop()
            wavesDelay.stop()
            return
        }
        mediaToolsDelay._tries = 0
        mediaToolsDelay.restart()
        wavesDelay.restart()
    }

    // "curve", "bars", "mirror" or "split": the first playing track above
    // the bar, the second below it, upside down
    readonly property string _waveStyle: MainCtx.waveformStyle
    readonly property bool _splitWaves: _waveStyle === "split"

    TrackWaveforms {
        id: trackWaveforms

        loader: waveformLoader
        position: control.visualPosition
        // Always there while making a clip: the sound helps to find the cut
        shown: !control._wavesOff && (control._pointerOver || ClipSelection.active)
        style: control._waveStyle === "bars" ? WaveformView.Bars
             : control._waveStyle === "mirror" ? WaveformView.Mirror
                                                : WaveformView.Curve
        pick: control._splitWaves ? 0 : -1

        x: 0
        width: control.width
        height: VLCStyle.dp(28, VLCStyle.scale)
        y: -height   // rising right from the line
        z: 1
    }

    TrackWaveforms {
        loader: waveformLoader
        position: control.visualPosition
        shown: control._splitWaves && trackWaveforms.shown
        pick: 1

        x: 0
        width: control.width
        height: VLCStyle.dp(16, VLCStyle.scale)
        y: control.height
        z: 1

        transform: Scale { origin.y: VLCStyle.dp(8, VLCStyle.scale); yScale: -1 }
    }

    // Terrikon: where the last playback stopped: a small round marker on the
    // bar, saying so (and when) under the pointer; a click goes back there
    Item {
        id: lastMark
        readonly property bool _showMarker: MainCtx.playerAids.lastPlaybackMarker !== false
        readonly property real _last: {
            if (!_showMarker)
                return -1
            void Player.playingState
            void Player.url
            void Player.canRestorePlayback
            return Player.lastPosition()
        }
        visible: _showMarker && _last > 0.005 && _last < 0.98
        enabled: visible
        x: _last * control.width - width / 2
        y: control.barHeight / 2 - height / 2
        z: 1
        width: VLCStyle.dp(18, VLCStyle.scale)
        height: width

        Rectangle {
            anchors.centerIn: parent
            width: lastHover.hovered ? VLCStyle.dp(12, VLCStyle.scale) : VLCStyle.dp(8, VLCStyle.scale)
            height: width
            radius: width / 2
            color: "transparent"
            border.color: "white"
            border.width: VLCStyle.dp(2, VLCStyle.scale)
            Behavior on width { NumberAnimation { duration: 100 } }

            Rectangle {
                anchors.centerIn: parent
                width: parent.width - parent.border.width * 2 - 2
                height: width
                radius: width / 2
                color: Qt.rgba(0, 0, 0, 0.55)
            }
        }

        HoverHandler { id: lastHover; cursorShape: VLCStyle.pointerCursor }
        TapHandler { onTapped: Player.position = lastMark._last }

        Widgets.ToolTipExt {
            colorContext.palette: theme.palette
            visible: lastHover.hovered
            text: qsTr("You stopped here last time (%1); click to go back there")
                  .arg(Player.length.valid() ? Player.length.scale(lastMark._last).formatHMS() : "")
        }
    }

    // Marked moments: a tick above the bar each; click to go there,
    // right click to remove
    Repeater {
        model: (Player.length.valid() && Player.length.toSeconds() > 0) ? MomentMarks.times : []

        MouseArea {
            required property real modelData
            required property int index

            readonly property real _fraction: modelData / Player.length.toSeconds()

            x: _fraction * control.width - width / 2
            y: control.barHeight / 2 - height / 2
            z: 1
            width: VLCStyle.dp(10, VLCStyle.scale)
            height: control.barHeight * 4

            acceptedButtons: Qt.LeftButton | Qt.RightButton
            cursorShape: VLCStyle.pointerCursor

            onClicked: (mouse) => {
                if (mouse.button === Qt.RightButton)
                    MomentMarks.removeAt(index)
                else
                    Player.position = _fraction
            }

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.verticalCenter
                anchors.bottomMargin: -control.barHeight / 2
                // Yellow: the played part is white and the clip range violet
                width: VLCStyle.dp(3, VLCStyle.scale)
                height: control.barHeight * 3
                radius: width / 2
                color: "#FFD84D"
                border.color: Qt.rgba(0, 0, 0, 0.6)
                border.width: 1
            }
        }
    }

    ClipRange {
        id: clipRange

        x: 0
        y: 0
        width: control.width
        height: control.barHeight
        barHeight: control.barHeight
        z: 2
    }

    // Keeps the clip range inside the media
    Binding {
        target: ClipSelection
        property: "mediaLength"
        value: Player.length.valid() ? Player.length.toSeconds() : 0
    }

    SeekPreview {
        id: seekPreview

        strip: thumbnailStrip
        seconds: control._hoverPosition * Player.length.toSeconds()
        shown: control._pointerOver && Player.hasVideoOutput

        z: 1
    }

    // The preview follows the pointer while shown and stays put while it
    // fades out, instead of dropping onto the time labels
    Binding {
        target: seekPreview
        property: "x"
        when: seekPreview.shown
        restoreMode: Binding.RestoreNone
        value: Helpers.clamp(control._hoverPosition * control.width - seekPreview.width / 2,
                             0, Math.max(0, control.width - seekPreview.width))
    }

    Binding {
        target: seekPreview
        property: "y"
        when: seekPreview.shown
        restoreMode: Binding.RestoreNone
        value: {
            const tip = Widgets.PointingToolTipAttached.instance
            const tipTop = (tip && tip.visible) ? tip.y : -control._tooltipLift
            return tipTop - control._overlayGap - seekPreview.height
        }
    }

    FSM {
        id: fsm
        signal playerUpdatePosition(real position)
        signal pressControl(real position, bool forcePrecise)
        signal releaseControl(real position, bool forcePrecise)
        signal moveControl(real position, bool forcePrecise)
        signal inputChanged()

        //each signal is associated to a key, when a signal is received,
        //transitions of active state for the given key are evaluated
        signalMap: ({
            "playerUpdatePosition": fsm.playerUpdatePosition,
            "pressControl": fsm.pressControl,
            "releaseControl": fsm.releaseControl,
            "moveControl": fsm.moveControl,
            "inputChanged": fsm.inputChanged
        })

        initialState: fsmReleased

        function _setPositionFromValue(position) {
            control.value = position
        }

        function _seekToPosition(position, threshold, forcePrecise) {
            position = Helpers.clamp(position, 0., 1.)
            control.value = position
            if (!forcePrecise) {
                const chapter = Player.chapters.getClosestChapterFromPos(position, threshold)
                if (chapter !== -1) {
                    Player.chapters.selectChapter(chapter)
                    return
                }
            }
            Player.position = position
        }

        FSMState {
            id: fsmReleased

            transitions: ({
                "playerUpdatePosition": {
                    action: (position) => {
                        control.value = position
                    }
                },
                "pressControl": {
                    action: (position, forcePrecise) => {
                        control.forceActiveFocus()
                        fsm._seekToPosition(position, VLCStyle.dp(4, VLCStyle.scale) / control.width, forcePrecise)
                    },
                    target: fsmHeld
                }
            })
        }

        FSMState  {
            id: fsmHeld

            transitions: ({
                "moveControl": {
                    action: (position, forcePrecise) => {
                        fsm._seekToPosition(position, VLCStyle.dp(2, VLCStyle.scale) / control.width, forcePrecise)
                    }
                },
                "releaseControl": {
                    target: fsmReleased
                },
                "inputChanged": {
                    target: fsmHeldWrongInput
                }
            })
        }

        FSMState  {
            id: fsmHeldWrongInput

            function enter() {
                fsm._setPositionFromValue(Player.position)
            }

            transitions: ({
                "playerUpdatePosition": {
                    action: fsm._setPositionFromValue
                },
                "releaseControl": {
                    target: fsmReleased
                }
            })
        }
    }

    Connections {
        target: Player
        function onPositionChanged(position) {
            if (!control._passivePlaybackProgress || position <= 0.0 || position >= 1.0)
                fsm.playerUpdatePosition(position)
        }
        function onTimeChanged() {
            // Also emitted immediately on a seek or a pause; no extra timer
            // is needed and the bar and time labels advance together.
            if (control._passivePlaybackProgress)
                fsm.playerUpdatePosition(control.playbackPosition(Player.position))
        }
        function onInputChanged(hasInput) {
            fsm.inputChanged()
            fsm.playerUpdatePosition(control.playbackPosition(Player.position))
            control._reloadMediaTools(hasInput)
        }
    }

    Component.onCompleted: {
        value = playbackPosition(Player.position)
        _reloadMediaTools(Player.isStarted)
    }

    implicitHeight: control.barHeight
    height: implicitHeight

    padding: 0

    //we use our own HoverHandler
    hoverEnabled: false

    contentItem: Item {
        implicitHeight: control.implicitHeight
        implicitWidth: control.implicitWidth
    }

    // Where the pointer acts on the bar: much taller than the thin bar,
    // mostly upwards since the buttons are right below it
    Item {
        id: hitArea

        readonly property real above: VLCStyle.dp(12, VLCStyle.scale)
        readonly property real below: VLCStyle.dp(4, VLCStyle.scale)

        x: 0
        y: -above
        width: control.width
        height: control.height + above + below

        HoverHandler {
            id: hoverHandler

            onHoveredChanged: () => {
                if (hovered) {
                    if(Player.hasChapters)
                        control._isSeekPointsShown = true
                } else {
                    if(Player.hasChapters)
                        seekpointTimer.restart()
                }
            }
        }

        TapHandler {
            acceptedButtons: Qt.LeftButton
            enabled: MainCtx.openPlayerMenus === 0

            gesturePolicy: TapHandler.WithinBounds

            // Make it easier to tap with touch screen:
            margin: MainCtx.usingTouch ? control.touchHandlerMargin : 0.0

            onPressedChanged: {
                if (pressed) {
                    fsm.pressControl(point.position.x / control.width, point.modifiers === Qt.ShiftModifier)
                } else {
                    // NOTE: Point is still valid at this point.
                    fsm.releaseControl(point.position.x / control.width, point.modifiers === Qt.ShiftModifier)
                }
            }
        }

        DragHandler {
            id: dragHandler
            acceptedButtons: Qt.LeftButton
            enabled: MainCtx.openPlayerMenus === 0

            // Make it easier to drag with touch screen:
            margin: MainCtx.usingTouch ? control.touchHandlerMargin : 0

            target: null
            dragThreshold: 0
            grabPermissions: PointerHandler.CanTakeOverFromAnything

            property bool filterEvents: false

            function moveControl() {
                fsm.moveControl(dragHandler.centroid.position.x / control.width,
                                dragHandler.centroid.modifiers === Qt.ShiftModifier)
            }

            onActiveChanged: {
                if (active) {
                    filterEvents = false
                    fsm.pressControl(centroid.position.x / control.width, centroid.modifiers === Qt.ShiftModifier)
                } else {
                    fsm.releaseControl( centroid.position.x / control.width, centroid.modifiers === Qt.ShiftModifier)
                }
            }

            xAxis.onActiveValueChanged: {
                if (filterEvents) {
                    Qt.callLater(dragHandler.moveControl)
                } else {
                    dragHandler.moveControl()
                    filterEvents = true
                }
            }
        }

        WheelHandler {
            orientation: Qt.Vertical | Qt.Horizontal

            acceptedDevices: PointerDevice.AllDevices

            onWheel: (wheel) => {
                wheelToVLC.qmlWheelEvent(wheel)
                wheel.accepted = true
            }
        }

        WheelToVLCConverter {
            id: wheelToVLC

            function handleVertical(steps: int) {
                if (steps > 0)
                    Player.jumpFwd()
                else
                    Player.jumpBwd()
            }

            function handleHorizontal(steps: int) {
                if (steps > 0)
                    Player.jumpBwd()
                else
                    Player.jumpFwd()
            }

            Component.onCompleted: {
                wheelUpDown.connect(wheelToVLC, wheelToVLC.handleVertical)
                wheelLeftRight.connect(wheelToVLC, wheelToVLC.handleHorizontal)
            }
        }
    }

    background: Item {
        width: control.availableWidth
        implicitHeight: control.implicitHeight
        height: implicitHeight

        Rectangle {
            id: sliderRect
            visible: !Player.hasChapters
            color: control.backgroundColor
            anchors.fill: parent
            radius: implicitHeight
        }

        Repeater {
            id: seekpointsRptr

            anchors.left: parent.left
            anchors.right: parent.right
            height: control.barHeight
            visible: Player.hasChapters

            model: Player.chapters
            Item {
                Rectangle {
                    id: seekpointsRect
                    readonly property real startPosition: model.startPosition ??  0.0
                    readonly property real endPosition: model.endPosition ?? 1.0

                    readonly property int _currentChapter: {
                        if (control.visualPosition < seekpointsRect.startPosition)
                            return 1
                        else if (control.visualPosition > seekpointsRect.endPosition)
                            return -1
                        return 0
                    }
                    on_CurrentChapterChanged: {
                        if(_hovered)
                            control._currentChapterHovered = _currentChapter === 0
                    }

                    readonly property bool _hovered: hoverHandler.hovered &&
                                            (hoverHandler.point.position.x > x && hoverHandler.point.position.x < x+width)

                    color: _currentChapter < 0 ? theme.fg.primary : control.backgroundColor
                    width: sliderRect.width * seekpointsRect.endPosition - x - control._seekPointsDistance
                    x: sliderRect.width * seekpointsRect.startPosition

                    Rectangle {
                        id: progressRepRect
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        radius: parent.radius

                        width: sliderRect.width * control.visualPosition - parent.x - control._seekPointsDistance
                        visible: parent._currentChapter === 0
                        color: theme.fg.primary

                        // We use dynamic mutability group because time interpolation
                        // may induce rapid change:
                        // TODO: Do not use `Binding` when minimum Qt is 6.12:
                        Binding {
                            target: progressRepRect
                            property: "mutabilityGroup"
                            when: (progressRepRect.mutabilityGroup !== undefined)
                            value: (Player.playingState === Player.PLAYING_STATE_PLAYING) ? Item.DynamicMutabilityGroup
                                                                                          : Item.StaticMutabilityGroup
                        }
                    }
                }

                transitions: [
                    Transition {
                        to: "*"
                        SequentialAnimation{
                            PropertyAction { targets: control; property: "_currentChapterHovered" }
                            NumberAnimation {
                                targets: [seekpointsRect, progressRepRect]; properties: "height, y, radius"
                                duration: VLCStyle.duration_short; easing.type: Easing.InSine
                            }
                        }
                    }
                ]

                states:[
                    State {
                        name: "visible"
                        PropertyChanges {
                            control._currentChapterHovered: seekpointsRect._currentChapter === 0 ? false : control._currentChapterHovered

                            seekpointsRect.height: control.barHeight
                            seekpointsRect.y: 0
                            seekpointsRect.radius: control._seekPointsRadius
                        }
                    },
                    State {
                        name: "visibleLarge"
                        PropertyChanges {
                            control._currentChapterHovered: seekpointsRect._currentChapter === 0 ? true : control._currentChapterHovered

                            seekpointsRect.height: control._scaledBarHeight
                            seekpointsRect.y: control._scaledY
                            seekpointsRect.radius: control._scaledSeekPointsRadius
                        }
                    }
                ]

                state: (seekpointsRect._hovered || (seekpointsRect._currentChapter === 0 && fsm._state === fsm.fsmHeld))
                       ? "visibleLarge"
                       : "visible"
            }
        }

        Rectangle {
            id: progressRect
            width: control.visualPosition * parent.width
            visible: !Player.hasChapters
            color: theme.fg.primary
            height: control.barHeight
            radius: control._seekPointsRadius

            // We use dynamic mutability group because time interpolation
            // may induce rapid change:
            // TODO: Do not use `Binding` when minimum Qt is 6.12:
            Binding {
                target: progressRect
                property: "mutabilityGroup"
                when: (progressRect.mutabilityGroup !== undefined)
                value: (Player.playingState === Player.PLAYING_STATE_PLAYING) ? Item.DynamicMutabilityGroup
                                                                              : Item.StaticMutabilityGroup
            }
        }

        Rectangle {
            id: bufferRect
            property int bufferAnimWidth: VLCStyle.dp(100, VLCStyle.scale)
            property int bufferAnimPosition: 0
            property int bufferFrames: 1000
            property alias animateLoading: loadingAnim.running
            property bool display: false
            property bool buffering: Player.buffering > 0 && Player.buffering < 1

            height: control.barHeight
            opacity: 0.5
            // Terrikon: fg.neutral is a pale tone on the light scheme, the
            // stall/buffering mark was nearly invisible there
            color: theme.fg.primary
            radius: control.barHeight

            // TODO: Do not use `Binding` when minimum Qt is 6.12:
            Binding {
                target: bufferRect
                property: "mutabilityGroup"
                when: bufferRect.mutabilityGroup !== undefined
                value: bufferRect.buffering ? Item.DynamicMutabilityGroup
                                            : Item.StaticMutabilityGroup
            }

            Timer {
                id: bufferingTimer
                interval: VLCStyle.duration_humanMoment
                repeat: false
                running: false
                onTriggered: {
                    bufferRect.display = true
                }
            }

            onBufferingChanged: {
                if(buffering)
                {
                    bufferingTimer.start()
                }
                else
                {
                    bufferingTimer.stop()
                    bufferRect.display = false
                }
            }

            states: [
                State {
                    name: "hidden"
                    when: !control.visible
                    PropertyChanges {
                        bufferRect.width: bufferRect.bufferAnimWidth
                        bufferRect.visible: false
                        bufferRect.x: 0
                        bufferRect.animateLoading: false
                    }
                },
                State {
                    name: "buffering not started"
                    when: control.visible && Player.buffering === 0 && Player.isStarted
                    PropertyChanges {
                        bufferRect.width: bufferRect.bufferAnimWidth
                        bufferRect.visible: true
                        bufferRect.x: (bufferRect.bufferAnimPosition / bufferRect.bufferFrames) * (bufferRect.parent.width - bufferRect.bufferAnimWidth)
                        bufferRect.animateLoading: true
                    }
                },
                State {
                    name: "time to start playing known"
                    when: control.visible && bufferRect.display
                    PropertyChanges {
                        bufferRect.width: Player.buffering * bufferRect.parent.width
                        bufferRect.visible: true
                        bufferRect.x: 0
                        bufferRect.animateLoading: false
                    }
                },
                State {
                    name: "playing from buffer"
                    when: control.visible && bufferRect.buffering && !bufferRect.display
                    PropertyChanges {
                        bufferRect.width: Player.buffering * bufferRect.parent.width
                        bufferRect.visible: false
                        bufferRect.x: 0
                        bufferRect.animateLoading: false
                    }
                }
            ]

            SequentialAnimation on bufferAnimPosition {
                id: loadingAnim
                running: bufferRect.animateLoading
                loops: Animation.Infinite
                PropertyAnimation {
                    from: 0.0
                    to: bufferRect.bufferFrames
                    duration: VLCStyle.durationSliderBouncing
                    easing.type: "OutBounce"
                }
                PauseAnimation {
                    duration: VLCStyle.duration_veryLong
                }
                PropertyAnimation {
                    from: bufferRect.bufferFrames
                    to: 0.0
                    duration: VLCStyle.durationSliderBouncing
                    easing.type: "OutBounce"
                }
                PauseAnimation {
                    duration: VLCStyle.duration_veryLong
                }
            }
        }
    }

    Rectangle {
        id: sliderHandle

        property int _size: control.barHeight * 3

        x: (control.visualPosition * control.availableWidth) - width / 2
        y: (control.barHeight - height) / 2

        implicitWidth: sliderHandle._size
        implicitHeight: sliderHandle._size
        radius: VLCStyle.margin_small
        color: theme.fg.primary

        // We use dynamic mutability group because time interpolation
        // may induce rapid change:
        // TODO: Do not use `Binding` when minimum Qt is 6.12:
        Binding {
            target: sliderHandle
            property: "mutabilityGroup"
            when: (sliderHandle.mutabilityGroup !== undefined)
            value: (Player.playingState === Player.PLAYING_STATE_PLAYING) ? Item.DynamicMutabilityGroup
                                                                          : Item.StaticMutabilityGroup
        }

        transitions: [
            Transition {
                to: "hidden"
                SequentialAnimation {
                    NumberAnimation {
                        target: sliderHandle; properties: "implicitWidth,implicitHeight"
                        to: 0
                        duration: VLCStyle.duration_short; easing.type: Easing.OutSine
                    }
                    PropertyAction { target: sliderHandle; property: "visible"; value: false; }
                }
            },
            Transition {
                to: "visible"
                SequentialAnimation {
                    PropertyAction { target: sliderHandle; property: "visible"; value: true; }
                    NumberAnimation {
                        target: sliderHandle; properties: "implicitWidth,implicitHeight"
                        to: sliderHandle._size
                        duration: VLCStyle.duration_short; easing.type: Easing.InSine
                    }
                }
            },
            Transition {
                to: "visibleLarge"
                SequentialAnimation {
                    PropertyAction { target: sliderHandle; property: "visible"; value: true; }
                    NumberAnimation {
                        target: sliderHandle; properties: "implicitWidth,implicitHeight"
                        to: sliderHandle._size * (0.8 * control._hoveredScalingFactor)
                        duration: VLCStyle.duration_short; easing.type: Easing.InSine
                    }
                }
            }
        ]

        state: (hoverHandler.hovered || control.visualFocus)
               ? ((control._currentChapterHovered || (Player.hasChapters && fsm._state === fsm.fsmHeld)) ? "visibleLarge" : "visible")
               : "hidden"
    }
}
