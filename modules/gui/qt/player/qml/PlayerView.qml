/*****************************************************************************
 * Copyright (C) 2024 VLC authors and VideoLAN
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
import QtQml.Models
import QtQuick.Window
import QtQuick.Templates as T

import VLC.MainInterface
import VLC.Style
import VLC.Widgets as Widgets
import VLC.Playlist
import VLC.Player
import VLC.PlayerControls
import VLC.Dialogs
import VLC.Util
import VLC.Terrikon
import VLC.Menus

FocusScope {
    id: rootPlayer
    readonly property real dialogBottomInset: !controlBar.visible ? 0
        : rootPlayer.height - controlBar.y - (rootPlayer._controlsUnderVideo ? 0 : VLCStyle.margin_large)

    // Properties

    //behave like a Page
    property var pagePrefix: []

    readonly property int positionSliderY: controlBar.y + controlBar.sliderY

    readonly property string coverSource: {
        if (Player.artwork &&
            Player.artwork.toString())
            return Player.artwork
        else if (Player.hasVideoOutput)
            return VLCStyle.noArtVideoCover
        else
            return VLCStyle.noArtAlbumCover
    }

    // Only applicable in video mode:
    property bool displayFadeRectangles: !_controlsUnderVideo && (height > (implicitFadeRectangleHeight * 3))
    property real implicitFadeRectangleHeight: VLCStyle.dp(206, VLCStyle.scale)

    // Private

    readonly property bool _nativeVideo: MainCtx.nativeVideoChild && MainCtx.hasEmbededVideo
    property bool _controlsUnderVideo: _nativeVideo ||
                                       (MainCtx.pinVideoControls &&
                                        MainCtx.intfMainWindow.visibility !== Window.FullScreen)

    property bool _keyPressed: false

    // Terrikon: the counters of the input over the player, key Alt+I
    property bool statsVisible: false
    readonly property T.Popup _musicDetailsPopup: compactDetails
    readonly property var _trackDetails: {
        const details = []
        if (Player.artist) details.push([qsTr("Artist"), Player.artist])
        if (Player.album) details.push([qsTr("Album"), Player.album])
        const date = Player.date.trim()
        if (date) details.push([/^\d{4}$/.test(date) ? qsTr("Year") : qsTr("Date"), date])
        if (Player.genre) details.push([qsTr("Genre"), Player.genre])
        return details
    }

    // Settings

    Accessible.role: Accessible.Client
    Accessible.name: qsTr("Player")
    AccessibleCompat.id: "playerView"

    // Events

    Component.onCompleted: {
        MainCtx.preferHotkeys = Qt.binding(() => !controlBar.menu)
        _vlcVisualization = _vlcVisualizationIndex()
    }
    Component.onDestruction: {
        MainCtx.preferHotkeys = false
        // MinimalView owns a VideoSurface too. The CompactPlayer may not
        // have marked itself active yet while the Loader replaces this view.
        // Only leaving the video without a surface can require pausing.
        if (MainCtx.effectiveMainInterfaceMode !== MainCtx.MAININTERFACE_MODE_MINIMAL)
            _pauseVideoLeft()
    }

    // Terrikon keys (clip, marks, picture in picture) are VLC hotkeys,
    // carried out by TerrikonActions. Escape closes an open clip panel,
    // except in full screen, where it keeps leaving full screen.
    Shortcut {
        sequences: [StandardKey.Cancel]
        enabled: ClipSelection.active && rootPlayer.visible && !CompactPlayer.active
                 && MainCtx.intfMainWindow.visibility !== Window.FullScreen
        onActivated: ClipSelection.close()
    }

    // Terrikon: Escape leaves the player, as its back button does, once
    // out of full screen (the clip panel and the queue keep their own).
    // The key comes as VLC's leave-fullscreen hotkey (TerrikonActions),
    // or as a cancel while the keyboard navigates in the player
    Navigation.cancelAction: function() {
        if (_musicDetailsPopup?.visible ||
            (MainCtx.intfMainWindow.visibility !== Window.FullScreen && !CompactPlayer.active
             && !ClipSelection.active))
            rootPlayer._onNavigationCancel()
    }

    Connections {
        target: TerrikonActions
        function onLeavePlayerRequested() { rootPlayer._onNavigationCancel() }
    }

    Keys.priority: Keys.AfterItem
    Keys.onPressed: (event) => {
        if (event.accepted)
            return

        _keyPressed = true

        rootPlayer.Navigation.defaultKeyAction(event)

        //unhandled keys are forwarded as hotkeys
        // Terrikon: and Escape in full screen, which leaves it
        if (!event.accepted || controlBar.state !== "visible"
            || (event.key === Qt.Key_Escape
                && MainCtx.intfMainWindow.visibility === Window.FullScreen))
            MainCtx.sendHotkey(event.key, event.modifiers, event.nativeScanCode);
    }

    Keys.onReleased: (event) => {
        if (event.accepted || _keyPressed === false)
            return

        _keyPressed = false

        rootPlayer.Navigation.defaultKeyReleaseAction(event)
    }

    on_ControlsUnderVideoChanged: {
        lockUnlockAutoHide(_controlsUnderVideo)
    }

    // Functions

    function lockUnlockAutoHide(lock) {
        if (lock) {
            playerToolbarVisibilityFSM.lock()
        } else {
            playerToolbarVisibilityFSM.unlock()
        }
    }

    // Private

    // Leaving the player stops the video, unless it goes on in the small
    // view: when asked for in the settings, or when it came from there
    function _leavePlayer() {
        const audioOnly = Player.videoTracks.count === 0
        const keepPlaying = audioOnly
                            || (MainCtx.canShowVideoPIP
                                && (MainCtx.backToPip || MainCtx.playerFromPip))
        MainCtx.playerFromPip = false
        // Terrikon: the video goes on in the small view over the library
        // (on by default); otherwise it waits, paused, under the bar of the
        // player, where it was left
        if (keepPlaying && !audioOnly && MainCtx.hasEmbededVideo && !CompactPlayer.active)
            return
        if (!_pauseVideoLeft() && MainCtx.hasEmbededVideo && !keepPlaying)
            MainPlaylistController.stop()
    }

    function _pauseVideoLeft() {
        if (!MainCtx.hasEmbededVideo || Player.videoTracks.count === 0 || CompactPlayer.active)
            return false
        // goes on in the small view over the library
        if (MainCtx.canShowVideoPIP && MainCtx.backToPip)
            return true
        if (Player.playingState === Player.PLAYING_STATE_PLAYING)
            MainPlaylistController.pause()
        return true
    }

    // Terrikon: the visualizations by name, the one shown marked
    Instantiator {
        id: visualizations
        model: Player.audioVisualization
        delegate: QtObject {
            required property string display
            required property var checked
        }
    }

    // Terrikon's own first (drawn in the player, around and under the
    // cover), then the backgrounds for them, then VLC's, which take the
    // whole view. Choosing one side turns the other off.
    StringListMenu {
        id: visualizationMenu
        ctx: MainCtx
        // What each line does, filled in with the names
        property var actions: []
        onSelected: (index, text) => {
            const action = actions[index]
            if (action)
                action()
        }
    }

    // Carries out the second half of a switch once the audio output has
    // settled after the first
    Timer {
        id: visualizationSwitch

        property var _next: null

        interval: 700
        function schedule(next) {
            _next = next
            restart()
        }
        onTriggered: {
            const next = _next
            _next = null
            if (next)
                next()
        }
    }

    // Read from the model itself: the delegates above do not follow changes
    function _vlcVisualizationIndex() {
        const model = Player.audioVisualization
        for (let i = 0; i < model.rowCount(); ++i) {
            const checked = model.data(model.index(i, 0), Qt.CheckStateRole)
            if (checked === true || checked === Qt.Checked)
                return i
        }
        return -1
    }

    // Which VLC visualization is shown, kept up to date
    property int _vlcVisualization: -1

    Connections {
        target: Player.audioVisualization
        function onDataChanged() { rootPlayer._vlcVisualization = rootPlayer._vlcVisualizationIndex() }
        function onModelReset() { rootPlayer._vlcVisualization = rootPlayer._vlcVisualizationIndex() }
    }

    function _chooseOwn(style) {
        if (Visualizer.style === style) {
            Visualizer.style = 0
        } else if (rootPlayer._vlcVisualizationIndex() > 0) {
            // Switching both at once stalls the audio output: first
            // VLC's goes, then ours comes
            visualizationSwitch.schedule(() => { Visualizer.style = style })
            Player.audioVisualization.toggleIndex(0)
        } else {
            Visualizer.style = style
        }
    }

    function _chooseVlc(vlcIndex) {
        if (Visualizer.style !== 0 && vlcIndex > 0) {
            visualizationSwitch.schedule(() => { Player.audioVisualization.toggleIndex(vlcIndex) })
            Visualizer.style = 0
        } else {
            Visualizer.style = 0
            Player.audioVisualization.toggleIndex(vlcIndex)
        }
    }

    // Terrikon's own first (drawn in the player, around and under the
    // cover), then their colour and background, then VLC's, which take the
    // whole view. Choosing one side turns the other off.
    // Terrikon: the visualization shown in the player (its component sets
    // it), moved by visMover
    property Item _visItem: null

    function chooseVisualization(globalPos) {
        // the button again closes it: the press on it (outside the panel)
        // closed it a moment ago, the click must not open it again
        if (visPanel.visible || Date.now() - visPanel.closedAt < 400) {
            visPanel.close()
            return
        }
        const p = rootPlayer.mapFromGlobal(globalPos.x, globalPos.y)
        visPanel.x = Math.max(VLCStyle.margin_small,
                              Math.min(rootPlayer.width - visPanel.width - VLCStyle.margin_small, p.x - visPanel.width + VLCStyle.dp(40, VLCStyle.scale)))
        visPanel.y = Math.min(rootPlayer.height - VLCStyle.dp(120, VLCStyle.scale), p.y + VLCStyle.margin_xxsmall)
        rootPlayer._vlcVisualization = rootPlayer._vlcVisualizationIndex()
        visPanel.open()
    }

    // Terrikon: the visualization's settings in one panel of chips rather
    // than a long menu: style, colour, background, layers, mini window, and
    // VLC's own visualizations
    T.Popup {
        id: visPanel
        popupType: MainCtx.nativeVideoChild && MainCtx.hasEmbededVideo ? T.Popup.Window : T.Popup.Item

        width: VLCStyle.dp(360, VLCStyle.scale)
        height: implicitContentHeight + topPadding + bottomPadding
        padding: VLCStyle.margin_normal
        modal: false
        focus: true
        closePolicy: T.Popup.CloseOnEscape   // outside: see visMover

        property double closedAt: 0
        onClosed: closedAt = Date.now()

        readonly property ColorContext colorContext: ColorContext {
            id: visTheme
            colorSet: ColorContext.Window
            palette: VLCStyle.darkPalette
        }

        // as the other panels of the player (sound, settings)
        background: PlayerSurface {
            tokens: VLCStyle.playerSurfaces
            backdrop: VLCStyle.playerBackdrop
        }

        function _cap(text) { return text.length ? text[0].toUpperCase() + text.slice(1) : text }

        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: VLCStyle.playerSurfaces.panelFadeIn } }
        exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: VLCStyle.playerSurfaces.panelFadeOut } }

        // about what plays: another media, another panel (or none)
        Connections {
            target: Player
            function onInputChanged() { visPanel.close() }
        }

        component Chip: PlayerActionButton {
            id: chip
            property string label
            property bool on: false
            property bool exclusiveChoice: true
            property color swatch: "transparent"
            signal picked()

            text: label
            Accessible.role: exclusiveChoice ? Accessible.RadioButton : Accessible.CheckBox
            Accessible.checkable: true
            Accessible.checked: on
            onClicked: picked()

            implicitWidth: chipRow.implicitWidth + VLCStyle.margin_small * 2
            implicitHeight: VLCStyle.dp(30, VLCStyle.scale)
            hoverEnabled: true
            readonly property var tokens: VLCStyle.playerSurfaces

            background: Rectangle {
                radius: height / 2
                color: chip.on ? chip.tokens.optionSelectedFill
                               : chip.hovered || chip.down ? chip.tokens.optionHoverFill : chip.tokens.optionFill
                border.width: chip.visualFocus ? Math.max(1, chip.tokens.outlineWidth) : 0
                border.color: chip.on ? chip.tokens.optionSelectedText : chip.tokens.overlayText
                Behavior on color { ColorAnimation { duration: chip.tokens.controlTransition } }
            }

            contentItem: Item {
                Accessible.ignored: true

                Row {
                    id: chipRow
                    anchors.centerIn: parent
                    spacing: VLCStyle.margin_xxsmall
                    Rectangle {
                        visible: chip.swatch.a > 0
                        anchors.verticalCenter: parent.verticalCenter
                        width: VLCStyle.dp(12, VLCStyle.scale)
                        height: width
                        radius: width / 2
                        color: chip.swatch
                        border.color: chip.tokens.swatchOutline
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: chip.label
                        color: chip.on ? chip.tokens.optionSelectedText : chip.tokens.overlayText
                        font.pixelSize: VLCStyle.fontSize_normal
                    }
                }
            }

            HoverHandler { cursorShape: VLCStyle.pointerCursor }
        }

        component Section: Text {
            color: VLCStyle.playerSurfaces.overlaySecondaryText
            font.pixelSize: VLCStyle.fontSize_small
            font.weight: Font.DemiBold
            topPadding: VLCStyle.margin_xsmall
        }

        contentItem: Column {
            width: visPanel.availableWidth
            spacing: VLCStyle.margin_xsmall

            Section { text: qsTr("Style") }
            Flow {
                width: parent.width
                spacing: VLCStyle.margin_xxsmall
                Chip {
                    label: qsTr("No visualization")
                    on: Visualizer.style === 0 && rootPlayer._vlcVisualization <= 0
                    onPicked: { rootPlayer._chooseOwn(0); if (rootPlayer._vlcVisualization > 0) rootPlayer._chooseVlc(0) }
                }
                Repeater {
                    model: Visualizer.styleNames.length - 1
                    delegate: Chip {
                        required property int index
                        label: Visualizer.styleNames[index + 1]
                        on: Visualizer.style === index + 1
                        onPicked: rootPlayer._chooseOwn(index + 1)
                    }
                }
            }

            Section { text: qsTr("Colour"); visible: Visualizer.style !== 0 }
            Flow {
                visible: Visualizer.style !== 0
                width: parent.width
                spacing: VLCStyle.margin_xxsmall
                Repeater {
                    model: Visualizer.colorModeNames.length
                    delegate: Chip {
                        required property int index
                        label: visPanel._cap(Visualizer.colorModeNames[index].replace(/…$/, "")) + (index === 2 || index === 4 ? "…" : "")
                        on: Visualizer.colorMode === index
                        swatch: index === Visualizer.colorMode ? Visualizer.color : "transparent"
                        onPicked: {
                            if (index === 2)
                                Visualizer.pickCustomColor()
                            else if (index === 4)
                                Visualizer.pickCustomGradient()
                            else
                                Visualizer.colorMode = index
                        }
                    }
                }
            }

            Section { text: qsTr("Background") }
            Flow {
                width: parent.width
                spacing: VLCStyle.margin_xxsmall
                Repeater {
                    model: Visualizer.backgroundNames.length
                    delegate: Chip {
                        required property int index
                        // the section says "Background" already
                        label: visPanel._cap(Visualizer.backgroundNames[index].replace(/^[^:]+:\s*/, ""))
                        on: Visualizer.background === index
                        onPicked: Visualizer.background = index
                    }
                }
            }

            Chip {
                exclusiveChoice: false
                label: qsTr("Always reduce music effects")
                on: Visualizer.economyMode
                onPicked: Visualizer.economyMode = !Visualizer.economyMode
            }

            // Only where the graphics card is not used: the full blur is off there
            Chip {
                visible: rootPlayer._softwareRenderer
                exclusiveChoice: false
                label: qsTr("Simplified cover blur")
                on: Visualizer.softBlur === Visualizer.SoftBlurCheap
                onPicked: Visualizer.softBlur = (Visualizer.softBlur === Visualizer.SoftBlurCheap
                                                 ? Visualizer.SoftBlurOff : Visualizer.SoftBlurCheap)
            }

            Section { text: qsTr("More"); visible: Visualizer.style !== 0 }
            Flow {
                visible: Visualizer.style !== 0
                width: parent.width
                spacing: VLCStyle.margin_xxsmall
                // peaks, glow, thin circle, the hills of a moment ago: what
                // each style draws besides its main shape (the mirror: none)
                Chip {
                    visible: Visualizer.style !== 5
                    exclusiveChoice: false
                    label: qsTr("Extra elements")
                    on: Visualizer.echoes
                    onPicked: Visualizer.echoes = !Visualizer.echoes
                }
                Chip {
                    visible: Visualizer.style === 1
                    exclusiveChoice: false
                    label: qsTr("Round cover")
                    on: Visualizer.roundCover
                    onPicked: Visualizer.roundCover = !Visualizer.roundCover
                }
                Chip {
                    exclusiveChoice: false
                    label: qsTr("Mini window over the others")
                    on: Visualizer.miniWindow
                    onPicked: Visualizer.miniWindow = !Visualizer.miniWindow
                }
            }

            Section { text: qsTr("VLC visualizations (the whole view)") }
            Flow {
                width: parent.width
                spacing: VLCStyle.margin_xxsmall
                Repeater {
                    model: visualizations.count
                    delegate: Chip {
                        required property int index
                        visible: index > 0
                        label: visualizations.objectAt(index) ? visualizations.objectAt(index).display : ""
                        on: Visualizer.style === 0 && rootPlayer._vlcVisualization === index
                        onPicked: rootPlayer._chooseVlc(index)
                    }
                }
            }
        }
    }

    function _onNavigationCancel() {
        if (_musicDetailsPopup?.visible) {
            _musicDetailsPopup.close()
            return
        }
        if (MainCtx.playerAids.escapeBack) {
            _leavePlayer()
            MainCtx.playerView = false
        }
    }

    //we draw both the view and the window here
    ColorContext {
        id: windowTheme

        // NOTE: We force the night theme when playing a video.
        palette: (MainCtx.hasEmbededVideo && MainCtx.pinVideoControls === false)
                 ? VLCStyle.darkPalette
                 : VLCStyle.palette

        colorSet: ColorContext.Window
    }

    PlayerToolbarVisibilityFSM {
        id: playerToolbarVisibilityFSM

        // Terrikon: music too, when asked to
        hidesItself: MainCtx.hasEmbededVideo || Visualizer.musicAutoHide

        onForceUnlock:{
            controlBar.forceUnlock()

            topBar.forceUnlock()
        }
    }

    PlayerPlaylistVisibilityFSM {
        id: playlistVisibility

        onIsPlaylistVisibleChanged: lockUnlockAutoHide(isPlaylistVisible)
    }

    Connections {
        target: MainCtx

        //playlist
        function onHasEmbededVideoChanged() {
            playlistVisibility.updateVideoEmbed()
            playerToolbarVisibilityFSM.updateVideoEmbed()
        }
        function onAskShow() {
            playerToolbarVisibilityFSM.askShow()
        }
    }

    // Terrikon: the music player's interface hides by itself, or now
    Connections {
        target: Visualizer
        function onMusicLookChanged() { playerToolbarVisibilityFSM.updateVideoEmbed() }
        function onHideMusicInterfaceRequested() {
            if (!MainCtx.hasEmbededVideo)
                playerToolbarVisibilityFSM.hideNow()
        }
    }

    // and comes back when the mouse moves (a video has its own)
    HoverHandler {
        enabled: !MainCtx.hasEmbededVideo
        // a real move: the scene sends hovers of its own when items change
        property point _last
        onPointChanged: {
            const p = point.scenePosition
            if (Math.abs(p.x - _last.x) + Math.abs(p.y - _last.y) < 2)
                return
            _last = p
            playerToolbarVisibilityFSM.mouseMove()
        }
    }


    Connections {
        target: MainCtx.playqueuePanel

        //playlist
        function onDockedChanged() {
            playlistVisibility.updatePlaylistDocked()
        }
        function onVisibleChanged() {
            playlistVisibility.updatePlaylistVisible()
        }
    }


    Loader {
        id: playerSpecializationLoader

        objectName: "playerSpecializationLoader"

        anchors {
            left: parent.left
            right: rootPlayer._nativeVideo && playlistpopup.active && playlistpopup.visible
                   ? playlistpopup.left : parent.right
            top: (MainCtx.hasEmbededVideo && rootPlayer._controlsUnderVideo) ? topBar.bottom : parent.top
            bottom: (MainCtx.hasEmbededVideo && rootPlayer._controlsUnderVideo) ? controlBar.top : parent.bottom
        }

        sourceComponent: MainCtx.hasEmbededVideo ? videoComponent : audioComponent

        property int cursorShape

        // Have padding here, so that the content (unlike background) does not go behind the top bar or the control bar:
        property real topPadding: (anchors.top === parent.top) ? topBar.height : 0
        property real bottomPadding: (anchors.bottom === parent.bottom) ? controlBar.height : 0

        component TouchDragHandler : DragHandler {
            id: touchDragHandler

            acceptedDevices: PointerDevice.TouchScreen

            minimumPointCount: 1
            maximumPointCount: 1

            target: null

            dragThreshold: VLCStyle.margin_normal

            property vector2d lastActiveTranslation

            // TODO: Use `createComponent()` and load directly from module instead, since
            //       it is pointless to keep the `QQmlComponent` around for this object.
            readonly property Component wheelToVLCConverterComponent: Component { WheelToVLCConverter { } }

            property WheelToVLCConverter wheelToVLCConverter

            // We synthesize wheel event with pixel delta. It is a to-do to handle
            // touch properly with precision adjustment, like on Android:
            onActiveTranslationChanged: {
                if (active) {
                    console.assert(wheelToVLCConverter)

                    const delta = Qt.point(activeTranslation.x - lastActiveTranslation.x,
                                           activeTranslation.y - lastActiveTranslation.y)

                    // WheelToVLCConverter can not handle sole pixel delta now, so we also
                    // use angle delta. This is similar to wheel events on some platforms:
                    wheelToVLCConverter.customWheelEvent(delta,
                                                         delta,
                                                         Qt.NoButton,
                                                         Qt.NoModifier,
                                                         true)

                    lastActiveTranslation = activeTranslation
                }
            }

            onActiveChanged: {
                if (active) {
                    if (!wheelToVLCConverter) {
                        wheelToVLCConverter = wheelToVLCConverterComponent.createObject(touchDragHandler)
                        wheelToVLCConverter.vlcWheelKey.connect(MainCtx, MainCtx.sendVLCHotkey)
                    }
                } else {
                    lastActiveTranslation = Qt.vector2d(0, 0)
                }
            }
        }

        Component {
            id: videoComponent

            FocusScope {
                id: videoScope
                // Video

                focus: true

                // Terrikon: the visualization over the video, as for music;
                // the ring takes the video cut to a circle, made smaller to
                // fit in it, on the background chosen
                readonly property bool _visOn: !rootPlayer._nativeVideo && Visualizer.style !== 0
                readonly property bool _ring: !rootPlayer._nativeVideo && _visOn && Visualizer.style === 1
                property size _videoSize: TerrikonActions.videoSize()
                readonly property real _aspect: _videoSize.width > 0 && _videoSize.height > 0
                                                ? _videoSize.width / _videoSize.height : 16 / 9
                Connections {
                    target: Player
                    function onHasVideoOutputChanged() { videoScope._videoSize = TerrikonActions.videoSize() }
                    function onInputChanged() { videoScope._videoSize = TerrikonActions.videoSize() }
                }
                Timer {
                    // the track format may come after the output
                    interval: 1000
                    repeat: true
                    running: videoScope._ring
                    onTriggered: videoScope._videoSize = TerrikonActions.videoSize()
                }

                // Where the round video goes: the ring is drawn around it
                Item {
                    id: videoCircle
                    readonly property real paintedWidth: width
                    readonly property real paintedHeight: height
                    x: (videoVis.width - width) / 2
                    y: videoVis.y + (videoVis.height - height) / 2
                    width: Math.min(videoVis.width, videoVis.height) * 0.52
                    height: width
                }

                // The edge overlay shares the video surface's double-click
                // action, rather than combining a queue jump with a seek.
                function edgeDoubleClick(forward) {
                    if (videoSurface.edgeDoubleClickSeek)
                        videoSurface.edgeDoubleClicked(forward)
                    else
                        videoSurface.mouseDblClicked(0)
                }

                VideoSurface {
                    id: videoSurface

                    // the whole view, or around the circle, covering it
                    x: videoScope._ring ? videoCircle.x + (videoCircle.width - width) / 2 : 0
                    y: videoScope._ring ? videoCircle.y + (videoCircle.height - height) / 2 : 0
                    width: videoScope._ring ? videoCircle.width * Math.max(1, videoScope._aspect) : parent.width
                    height: videoScope._ring ? videoCircle.height / Math.min(1, videoScope._aspect) : parent.height

                    // With regard to `ViewBlockingRectangle`, we
                    // do not need to prevent painting anything
                    // behind because there is already nothing
                    // behind (unlike pip player):
                    renderingEnabled: false

                    videoSurfaceProvider: MainCtx.videoSurfaceProvider
                    edgeDoubleClickSeek: MainCtx.playerAids.edgeSeek

                    visible: MainCtx.hasEmbededVideo

                    focus: true

                    cursorShape: playerSpecializationLoader.cursorShape

                    function onMouseEvent() {
                        //short interval for mouse events
                        if (Player.isInteractive)
                            interactiveAutoHideTimer.restart()
                        else
                            playerToolbarVisibilityFSM.mouseMove();
                    }

                    // In device pixels of the surface
                    onMouseMoved: (x, y) => {
                        const dpr = MainCtx.effectiveDevicePixelRatio(Window.window)
                        rootPlayer._pointer = videoSurface.mapToItem(null, x / dpr, y / dpr)
                        pointerRestTimer.restart()
                    }

                    Component.onCompleted: {
                        mouseMoved.connect(videoSurface.onMouseEvent)
                        mousePressed.connect(videoSurface.onMouseEvent)
                        mouseReleased.connect(videoSurface.onMouseEvent)
                        mouseDblClicked.connect(videoSurface.onMouseEvent)
                    }

                    // Holding the left button plays at 2x until it is let go
                    onMousePressed: (button) => {
                        if (button === 0)
                            holdTimer.press()
                    }
                    onMouseReleased: (button) => {
                        if (button !== 0)
                            return
                        holdTimer.release()
                    }
                    // A double click is a full screen toggle, not a hold
                    onMouseDblClicked: holdTimer.release()
                    // Double click on the left/right edge skips back/forward (seekHint shows it)
                    onEdgeDoubleClicked: (forward) => {
                        holdTimer.release()
                        TerrikonActions.skip(forward)
                    }

                    HoldSpeedTimer {
                        id: holdTimer
                        allowed: videoSurface.visible && MainCtx.playerAids.holdSpeed
                        playing: Player.playingState === Player.PLAYING_STATE_PLAYING
                        currentRate: Player.rate

                        onHoldRequested: heldRate = Player ? Player.beginHoldSpeed() : 0
                        onRestoreRequested: (inputChanged) => {
                            if (Player)
                                Player.endHoldSpeed(inputChanged)
                        }
                        onHeldRateChanged: if (rootPlayer) rootPlayer._heldRate = heldRate
                        onEndedAtChanged: if (rootPlayer) rootPlayer._holdEndedAt = endedAt
                    }

                    Connections {
                        target: Player
                        function onInputChanged() { holdTimer.release(true) }
                    }

                    // The release does not always arrive when the
                    // window deactivates with the button down.
                    Connections {
                        target: Qt.application
                        function onStateChanged() {
                            if (Qt.application.state !== Qt.ApplicationActive)
                                holdTimer.release()
                        }
                    }

                    Binding on cursorShape {
                        when: playerToolbarVisibilityFSM.started
                            && !playerToolbarVisibilityFSM.isVisible
                            && !interactiveAutoHideTimer.running
                        value: Qt.BlankCursor
                    }

                    TouchDragHandler {

                    }
                }

                component FadeRectangle : Rectangle {
                    implicitHeight: rootPlayer.implicitFadeRectangleHeight

                    SGManipulator {
                        // The rectangle is the bottom-most item in the interface,
                        // it does not need blending even though it is not opaque.
                        // Since `Rectangle` does not provide explicit control over
                        // blending, we are using `SGManipulator`:
                        blending: false
                    }
                }

                FadeRectangle {
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right

                    opacity: topBar.opacity
                    visible: rootPlayer.displayFadeRectangles && !topBarAcrylicBg.visible

                    gradient: Gradient {
                        GradientStop { position: 0; color: Qt.rgba(0, 0, 0, .8) }
                        GradientStop { position: 1; color: "transparent" }
                    }
                }

                FadeRectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right

                    opacity: controlBar.opacity

                    gradient: Gradient {
                        GradientStop { position: 0; color: "transparent" }
                        GradientStop { position: .64; color: Qt.rgba(0, 0, 0, .8) }
                        GradientStop { position: 1; color: "black" }
                    }

                    visible: rootPlayer.displayFadeRectangles && !(controlBar.background && controlBar.background.visible)
                }

                // Outside the circle: a black ring wide enough to hide the rest
                // of the picture; the background chosen goes over it
                Rectangle {
                    readonly property real band: Math.max(videoSurface.width, videoSurface.height)
                    visible: videoScope._ring
                    anchors.centerIn: videoCircle
                    width: videoCircle.width + 2 * band
                    height: width
                    radius: width / 2
                    color: "transparent"
                    border.color: "black"
                    border.width: band
                    scale: videoCircle.scale
                }

                // The video itself behind (a second player of the file,
                // silent, kept in step), blurred or not, but for Black
                readonly property bool _backdrop: _ring && Visualizer.background !== 1
                VideoPreview {
                    id: backdropVideo
                    backdrop: true
                    soft: Visualizer.background === 0
                    anchors.fill: parent
                    source: videoScope._backdrop ? Player.url : ""
                    paused: Player.playingState !== Player.PLAYING_STATE_PLAYING
                }
                Timer {
                    interval: 500
                    repeat: true
                    running: videoScope._backdrop
                    onTriggered: {
                        const t = Player.position * Player.length.toSeconds()
                        if (Math.abs(backdropVideo.time - t) > 0.6)
                            backdropVideo.seekTime(t + 0.15)
                    }
                }
                ShaderEffectSource {
                    id: backdropSource
                    anchors.fill: backdropVideo
                    sourceItem: backdropVideo
                    hideSource: true
                    live: true
                    visible: false
                }
                ShaderEffect {
                    anchors.fill: parent
                    visible: videoScope._backdrop && backdropVideo.hasFrame
                    property var source: backdropSource
                    property point center: Qt.point((videoCircle.x + videoCircle.width / 2) / Math.max(1, width),
                                                    (videoCircle.y + videoCircle.height / 2) / Math.max(1, height))
                    property size size: Qt.size(width, height)
                    property real radius: videoCircle.width / 2
                    property real dim: Visualizer.background === 0 ? 0.45 : 0.6
                    fragmentShader: "qrc:///shaders/CircleHole.frag.qsb"
                }

                AudioVisualizer {
                    id: videoVis

                    anchors.fill: parent
                    anchors.topMargin: playerSpecializationLoader.topPadding
                    anchors.bottomMargin: playerSpecializationLoader.bottomPadding > 0
                                          ? Math.max(0, controlBar.height - controlBar.sliderY)
                                          : 0
                    style: videoScope._visOn ? Visualizer.style : 0
                    visible: videoScope._visOn
                    color: Visualizer.color
                    color2: Visualizer.color2
                    gradient: Visualizer.gradient
                    byHeight: Visualizer.colorByHeight
                    cover: videoScope._ring ? videoCircle : null
                    // Terrikon: moved up or down (not the ring), see visMover
                    transform: Translate {
                        y: (Visualizer.onTimeLine || Visualizer.style === 1) ? 0
                           : Math.max(-videoVis.height * .6,
                                      Math.min(videoVis.anchors.bottomMargin,
                                               videoVis.anchors.bottomMargin - Visualizer.bottomGap))
                    }
                    Component.onCompleted: rootPlayer._visItem = videoVis
                }
            }
        }

    component TrackDetailsContent: ColumnLayout {
        id: detailsContent

        required property var details
        readonly property color foreground: VLCStyle.playerSurfaces.overlayText

        spacing: VLCStyle.margin_xxsmall

        Widgets.MenuLabel {
            Layout.fillWidth: true
            text: qsTr("Details")
            font.weight: Font.Bold
            color: detailsContent.foreground
        }
        Repeater {
            model: detailsContent.details
            delegate: RowLayout {
                required property var modelData

                Layout.fillWidth: true
                spacing: VLCStyle.margin_small

                Text {
                    text: modelData[0]
                    color: detailsContent.foreground
                    opacity: 0.7
                    font.pixelSize: VLCStyle.fontSize_normal
                    Layout.preferredWidth: VLCStyle.dp(96, VLCStyle.scale)
                    elide: Text.ElideRight
                }
                Text {
                    text: modelData[1]
                    color: detailsContent.foreground
                    font.pixelSize: VLCStyle.fontSize_normal
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
            }
        }
        Text {
            visible: detailsContent.details.length === 0
            text: qsTr("No details in the file")
            color: detailsContent.foreground
            opacity: 0.7
            font.pixelSize: VLCStyle.fontSize_normal
        }
    }

        Component {
            id: audioComponent

            FocusScope {
                id: audioFocusScope
                // Audio

                focus: true

                property real topPadding: playerSpecializationLoader.topPadding
                property real bottomPadding: playerSpecializationLoader.bottomPadding

                // Terrikon: the titles, the buttons and the cards go with
                // the toolbars when they hide; the cover and the
                // visualization stay
                property real chromeOpacity: playerToolbarVisibilityFSM.isVisible ? 1 : 0
                Behavior on chromeOpacity { NumberAnimation { duration: VLCStyle.duration_long } }

                // Keep fallback actions outside the height-gated artwork controls.
                readonly property bool showTrackDetails: Visualizer.musicCards && !infoCards.visible

                // Whether the full lyrics view is active
                readonly property bool lyricsMode: MainCtx.lyricsMode
                readonly property bool lyricsLayoutActive: lyricsMode
                                                        && Player.hasLyrics
                                                        && centerContent.width > VLCStyle.colWidth(6)

                // Reset sync when entering lyrics mode
                onLyricsModeChanged: {
                    if (lyricsMode && lyricsLoader.item)
                        lyricsLoader.item.lyricsSyncToPlayback = true
                }

                Rectangle {
                    anchors.fill: parent
                    visible: visualizer.economyRendering
                    color: bgtheme.bg.primary
                }

                // Without a graphics card the real blur costs too much. A cover
                // decoded at 24 px and stretched smoothly looks blurred for the
                // price of one small image, and only redraws when the cover changes.
                Image {
                    id: cheapBlur
                    readonly property bool wanted: visualizer.economyRendering && visualizer.softwareRenderer
                                                   && !Visualizer.economyMode
                                                   && Visualizer.softBlur === Visualizer.SoftBlurCheap
                                                   && Visualizer.background === 0
                    anchors.fill: parent
                    visible: wanted && status === Image.Ready
                    // not even decoded when it is not shown
                    source: wanted ? cover.targetSource : ""
                    sourceSize: Qt.size(24, 24)
                    fillMode: Image.PreserveAspectCrop
                    smooth: true
                    mipmap: false
                    asynchronous: true
                    cache: false

                    // the same tint as the full blur
                    Rectangle {
                        anchors.fill: parent
                        color: bgtheme.palette.isDark ? "black" : "white"
                        opacity: 0.5
                    }
                }

                // background image
                Widgets.DualKawaseBlur {
                    id: blurredBackground
                    visible: !visualizer.economyRendering

                    // Six pass is free here since we release the intermediate layers
                    // through unsetting `live` (see `liveTimer`):
                    mode: Widgets.DualKawaseBlur.Mode.SixPass
                    radius: 2

                    // We disable live when everything settles through `liveTimer`,
                    // which is important to release intermediate layers with static
                    // source:
                    live: true

                    // Keep the full-resolution result during visualization.
                    // Bound the extra RGBA texture to 8 MiB even on HiDPI.
                    cacheOutput: visualizer.visible && Visualizer.background === 0
                                 && Math.ceil(parent.width * eDPR) * Math.ceil(parent.height * eDPR)
                                    <= 2 * 1024 * 1024

                    //destination aspect ratio
                    readonly property real dar: parent.width / parent.height

                    anchors.centerIn: parent
                    width: (cover.sar < dar) ? parent.width :  parent.height * cover.sar
                    height: (cover.sar < dar) ? parent.width / cover.sar :  parent.height

                    source: visible ? textureProviderIndirection : null

                    postprocess: true
                    tint: bgtheme.palette.isDark ? "black" : "white"
                    tintStrength: 0.5
                    backgroundColor: bgtheme.bg.primary

                    readonly property ColorContext colorContext: ColorContext {
                        id: bgtheme
                        colorSet: ColorContext.View
                    }

                    // The window naturally clips the content, but having this saves some
                    // video memory, depending on the excess content in the last layer:
                    viewportRect: Qt.rect((width - parent.width) / 2, (height - parent.height) / 2, parent.width, parent.height)

                    sourceTextureProviderObserver.onTextureChanged: {
                        liveTimer.transientTurnOnLive()
                    }

                    TextureProviderIndirection {
                        id: textureProviderIndirection

                        // This should not be necessary anymore since `DualKawaseBlur`
                        // does not create layer for the source implicitly as `MultiEffect`
                        // or `FastBlur` does as they deem necessary (in this case, it
                        // is not necessary). But due to a Qt bug when `mipmap: true` is
                        // used where texture sampling becomes broken, we need this as
                        // `QSGTextureView` has a workaround for that bug. This is totally
                        // acceptable as there is virtually no overhead.
                        source: blurredBackground.visible ? cover : null
                    }

                    Component.onCompleted: {
                        // Blur layers are effect-size dependent, so once the user starts resizing the window (hence the effect),
                        // we should either momentarily turn on live, or repeatedly call `scheduleUpdate()`. Due to the optimization,
                        // calling `scheduleUpdate()` would continuously create and release intermediate layers, which would be a
                        // really bad idea. So instead, we turn on live and after some time passes turn it off again.
                        widthChanged.connect(liveTimer, liveTimer.transientTurnOnLive)
                        heightChanged.connect(liveTimer, liveTimer.transientTurnOnLive)

                        // In case texture provider observer never signals texture change:
                        liveTimer.transientTurnOnLive()
                    }

                    Timer {
                        id: liveTimer

                        repeat: false
                        interval: VLCStyle.duration_humanMoment

                        function transientTurnOnLive() {
                            if (!blurredBackground.visible || !blurredBackground.sourceTextureIsValid)
                                return
                            blurredBackground.live = true
                            liveTimer.restart()
                        }

                        onTriggered: {
                            blurredBackground.live = false
                        }
                    }
                }

                // Reuse the existing artwork blur. This bounded capture is
                // shared by all player popovers and never includes UI overlays.
                ShaderEffectSource {
                    id: materialBackdrop
                    sourceItem: sourceReady ? blurredBackground : null
                    readonly property bool sourceReady: audioFocusScope.visible
                        && !visualizer.economyRendering
                        && VLCStyle.playerSurfaces.capturesBackdrop
                        && MainCtx.glassEffects
                        && GraphicsInfo.shaderType === GraphicsInfo.RhiShader
                        && Visualizer.background !== 1 && Visualizer.background !== 2
                        && blurredBackground.ready && blurredBackground.sourceTextureIsValid
                        && blurredBackground.width > 0 && blurredBackground.height > 0
                    textureSize: Qt.size(Math.max(1, Math.min(768, Math.ceil(blurredBackground.width / 3))),
                                         Math.max(1, Math.min(768, Math.ceil(blurredBackground.height / 3))))
                    visible: false
                    smooth: true
                }

                Binding {
                    target: VLCStyle
                    property: "playerBackdrop"
                    when: materialBackdrop.sourceReady
                    value: materialBackdrop
                }

                // Terrikon: the chosen background behind the visualizer
                Rectangle {
                    anchors.fill: parent
                    color: "black"
                    visible: Visualizer.background === 1
                }

                Image {
                    anchors.fill: parent
                    visible: Visualizer.background === 2
                    source: visible ? cover.source : ""
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    cache: false

                    Rectangle {
                        anchors.fill: parent
                        color: Qt.rgba(0, 0, 0, 0.5)
                    }
                }

                // The music view comes and goes with its loader: while it is
                // there, the player knows what the visualizer learnt of the
                // renderer (back to false when it goes, as the card needs)
                Binding {
                    target: rootPlayer
                    property: "_softwareRenderer"
                    value: visualizer.softwareRenderer
                }

                AudioVisualizer {
                    id: visualizer

                    anchors.fill: parent
                    anchors.topMargin: audioFocusScope.topPadding
                    // Terrikon: down to the time bar, not to the top of the
                    // control bar
                    anchors.bottomMargin: audioFocusScope.bottomPadding > 0
                                          ? Math.max(0, controlBar.height - controlBar.sliderY)
                                          : 0

                    style: Visualizer.style
                    visible: style !== 0 && !audioFocusScope.lyricsLayoutActive
                    // The default white bars need the themed foreground
                    // when economy replaces the dark artwork tint.
                    readonly property bool useThemeColor: economyRendering
                        && Visualizer.background === Visualizer.BlurredCover
                        && Visualizer.colorMode === Visualizer.White
                    color: useThemeColor ? bgtheme.fg.primary : Visualizer.color
                    color2: useThemeColor ? bgtheme.fg.primary : Visualizer.color2
                    gradient: Visualizer.gradient
                    byHeight: Visualizer.colorByHeight

                    cover: roundCoverImage.visible ? roundCoverImage : cover
                    // Terrikon: moved up or down (not the ring), see visMover
                    transform: Translate {
                        y: (Visualizer.onTimeLine || Visualizer.style === 1) ? 0
                           : Math.max(-visualizer.height * .6,
                                      Math.min(visualizer.anchors.bottomMargin,
                                               visualizer.anchors.bottomMargin - Visualizer.bottomGap))
                    }
                    Component.onCompleted: rootPlayer._visItem = visualizer
                }

                MouseArea {
                    id: centerContent

                    readonly property ColorContext colorContext: ColorContext {
                        id: centerTheme
                        colorSet: ColorContext.View
                    }

                    anchors.fill: parent
                    anchors.topMargin: VLCStyle.margin_xsmall + audioFocusScope.topPadding
                    anchors.bottomMargin: VLCStyle.margin_xsmall + audioFocusScope.bottomPadding

                    // Terrikon: clicks on the empty space do nothing of their
                    // own (the visualization has its button in the top bar);
                    // a right click gives the player's menu, as elsewhere
                    acceptedButtons: Qt.NoButton

                    onWheel: (wheel) => {
                        wheel.accepted = true
                        wheelToVlc.qmlWheelEvent(wheel)
                    }

                    TouchDragHandler {
                        wheelToVLCConverter: wheelToVlc
                    }

                    WheelToVLCConverter {
                        id: wheelToVlc

                        onVlcWheelKey: (key) => MainCtx.sendVLCHotkey(key)
                    }

                    // ── Two-panel lyrics layout ────────────────────────
                    Item {
                        id: leftSideParent

                        visible: (opacity > 0.0) || (width > 0.0)

                        opacity: (lyricsLoader.item ? 1.0 : 0.0)

                        Behavior on opacity {
                            id: opacityBehavior

                            enabled: false

                            NumberAnimation {
                                duration: VLCStyle.duration_long

                                easing.type: Easing.InOutSine
                            }

                            Component.onCompleted: {
                                // The animation should not be used at initialization:
                                Qt.callLater(() => { opacityBehavior.enabled = true })
                            }
                        }

                        anchors.top: parent.top
                        anchors.topMargin: VLCStyle.margin_large
                        anchors.bottom: parent.bottom
                        anchors.left: parent.left

                        width: lyricsLoader.item ? (parent.width * 0.6) : 0.0

                        Behavior on width {
                            id: widthBehavior

                            enabled: false

                            NumberAnimation {
                                duration: VLCStyle.duration_long

                                easing.type: Easing.InOutSine
                            }

                            Component.onCompleted: {
                                // The animation should not be used at initialization:
                                Qt.callLater(() => { widthBehavior.enabled = true })
                            }
                        }

                        Loader {
                            id: lyricsLoader

                            active: audioFocusScope.lyricsLayoutActive
                            sourceComponent: T.Pane {
                                // Swallow wheel events so scrolling the lyrics
                                // does not bubble up to the player and change
                                // the volume.
                                wheelEnabled: true

                                // Expose the inner Flickable's sync flag so the
                                // Loader's `item.lyricsSyncToPlayback` reaches
                                // through to LyricsFlickable in both directions.
                                property alias lyricsSyncToPlayback: lyricsFlickable.lyricsSyncToPlayback

                                implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset,
                                                        implicitContentWidth + leftPadding + rightPadding)
                                implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset,
                                                         implicitContentHeight + topPadding + bottomPadding)

                                contentItem: LyricsFlickable {
                                    id: lyricsFlickable

                                    onPlayerPositionChangeRequested: (time) => {
                                        if (Player.seekable && time.valid()) {
                                            Player.setTime(time)
                                            lyricsFlickable.lyricsSyncToPlayback = true
                                        }
                                    }
                                }
                            }
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter

                            height: Math.min(implicitHeight, parent.height)
                        }
                    }

                    Item {
                        id: rightSideParent

                        visible: leftSideParent.visible

                        anchors.top: parent.top
                        anchors.topMargin: VLCStyle.margin_large
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.left: leftSideParent.right
                    }

                    ColumnLayout {
                        parent: leftSideParent.visible ? rightSideParent : centerContent

                        anchors.centerIn: parent
                        spacing: 0

                        Item {
                            id: coverItem
                            // Terrikon: the cover grows (up to half of the player)
                            // while the labels and the cards under it still fit
                            readonly property real belowCover: albumLabel.implicitHeight + artistLabel.implicitHeight
                                + infoCards.implicitHeight + lyricsLabel.height
                                + VLCStyle.margin_xxlarge + VLCStyle.margin_small + VLCStyle.margin_large * 2
                            Layout.preferredHeight: Math.max(rootPlayer.height / sizeConstant,
                                                             Math.min(rootPlayer.height / 2,
                                                                      centerContent.height - belowCover))
                            Layout.preferredWidth: cover.paintedWidth
                            Layout.maximumHeight: centerContent.height
                            Layout.alignment: Qt.AlignHCenter

                            readonly property real sizeConstant: 2.7182

                            Image {
                                id: cover

                                //source aspect ratio
                                readonly property real sar: paintedWidth / paintedHeight
                                readonly property int maximumWidth: Helpers.alignUp((Screen.desktopAvailableWidth * eDPR / coverItem.sizeConstant), 32)
                                readonly property int maximumHeight: Helpers.alignUp((Screen.desktopAvailableHeight * eDPR / coverItem.sizeConstant), 32)

                                readonly property int maximumSize: Math.min(maximumWidth, maximumHeight)

                                readonly property real eDPR: MainCtx.effectiveDevicePixelRatio(Window.window)

                                readonly property url targetSource: VLCAccessImage.uri(rootPlayer.coverSource)

                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                anchors.horizontalCenter: parent.horizontalCenter
                                source: targetSource
                                fillMode: Image.PreserveAspectFit
                                mipmap: true
                                cache: false
                                asynchronous: true

                                onTargetSourceChanged: {
                                    cover.source = targetSource
                                }

                                onSourceChanged: {
                                    liveTimer.transientTurnOnLive()
                                }

                                onStatusChanged: {
                                    if (status === Image.Error) {
                                        cover.source = VLCStyle.noArtAlbumCover
                                    }
                                }

                                sourceSize: Qt.size(maximumSize, maximumSize)

                                // Terrikon: beats with the ring around it
                                scale: visualizer.visible && Visualizer.style === 1
                                       ? 1 + visualizer.level * 0.05 : 1
                                // the round one is shown instead
                                opacity: roundCoverImage.visible ? 0 : 1

                                Accessible.role: Accessible.Graphic
                                Accessible.name: qsTr("Cover")

                                Component.onCompleted: {
                                    // After the update on source change, there can be another update when the mipmaps are generated.
                                    // We intentionally do not wait for this, initially using non-mipmapped source should be okay. As
                                    // the user should not be greeted with a black background until the mipmaps are ready, let alone
                                    // the possibility of knowing if the mipmaps are actually going to be ready as expected.
                                    // If the texture is not valid yet (which is signalled the latest), blur effect is going to queue
                                    // an update itself similar to the case when the source itself changes, so we do not check validity
                                    // of the texture here.
                                    blurredBackground.sourceTextureProviderObserver.hasMipmapsChanged.connect(blurredBackground,
                                                                                                              (hasMipmaps /*: bool */) => {
                                                                                                                  if (hasMipmaps && blurredBackground.visible) {
                                                                                                                      blurredBackground.scheduleUpdate()
                                                                                                                  }
                                                                                                              })
                                }

                                Widgets.RoundedRectangleShadow {
                                    color: Qt.rgba(0, 0, 0, .18)
                                    yOffset: VLCStyle.dp(24, VLCStyle.scale)
                                    blurRadius: VLCStyle.dp(54, VLCStyle.scale)
                                }

                                Widgets.RoundedRectangleShadow {
                                    color: Qt.rgba(0, 0, 0, .22)
                                    yOffset: VLCStyle.dp(5, VLCStyle.scale)
                                    blurRadius: VLCStyle.dp(14, VLCStyle.scale)
                                }
                            }

                            // Terrikon: the cover cut to a circle, in the ring
                            Widgets.ImageExt {
                                id: roundCoverImage

                                visible: Visualizer.roundCover && Visualizer.style === 1 && visualizer.visible
                                anchors.centerIn: cover
                                width: Math.min(cover.paintedWidth, cover.paintedHeight)
                                height: width
                                radius: width / 2
                                source: cover.source
                                sourceSize: cover.sourceSize
                                fillMode: Image.PreserveAspectCrop
                                asynchronous: true
                                scale: cover.scale

                                Widgets.RoundedRectangleShadow {
                                    color: Qt.rgba(0, 0, 0, .22)
                                    yOffset: VLCStyle.dp(5, VLCStyle.scale)
                                    blurRadius: VLCStyle.dp(14, VLCStyle.scale)
                                }
                            }
                        }

                        Widgets.SubtitleLabel {
                            id: albumLabel
                            opacity: audioFocusScope.chromeOpacity

                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: VLCStyle.margin_xxlarge

                            Binding on visible {
                                delayed: true
                                when: albumLabel.componentCompleted
                                value: centerContent.height > (albumLabel.y + albumLabel.height)
                            }

                            // Terrikon: the song's name under the cover, as in
                            // Spotify; the album is in the "Details" card. Files
                            // without an album tag left this line empty.
                            text: Player.title || Player.album
                            font.pixelSize: VLCStyle.fontSize_xxlarge
                            horizontalAlignment: Text.AlignHCenter
                            color: centerTheme.fg.primary
                            Accessible.description: qsTr("Title")

                            property bool componentCompleted: false

                            Component.onCompleted: {
                                componentCompleted = true
                            }
                        }

                        Widgets.MenuLabel {
                            id: artistLabel
                            opacity: audioFocusScope.chromeOpacity

                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: VLCStyle.margin_small

                            Binding on visible {
                                delayed: true
                                when: artistLabel.componentCompleted
                                value: centerContent.height > (artistLabel.y + artistLabel.height)
                            }

                            text: Player.artist
                            font.weight: Font.Light
                            horizontalAlignment: Text.AlignHCenter
                            color: centerTheme.fg.primary
                            Accessible.description: qsTr("artist")

                            property bool componentCompleted: false

                            Component.onCompleted: {
                                componentCompleted = true
                            }
                        }

                        // Terrikon: the line sung with the one before and the
                        // one after, smaller and fainter, scrolling softly
                        Item {
                            id: lyricsLabel

                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: VLCStyle.margin_large
                            Layout.preferredWidth: parent.parent.width - VLCStyle.margin_xlarge * 2
                            Layout.preferredHeight: lyricsLine.lineHeight * 3

                            visible: false

                            Binding on visible {
                                delayed: true
                                when: lyricsLabel.componentCompleted
                                value: Player.hasLyrics && !audioFocusScope.lyricsLayoutActive &&
                                       (centerContent.height > (lyricsLabel.y + lyricsLabel.height))
                            }

                            property bool componentCompleted: false
                            Component.onCompleted: componentCompleted = true

                            clip: true

                            TextMetrics {
                                id: lyricsLine
                                font.pixelSize: VLCStyle.fontSize_xlarge
                                font.weight: Font.DemiBold
                                text: "TEXT"
                                readonly property real lineHeight: Math.ceil(lyricsLine.boundingRect.height * 1.5)
                            }

                            ListView {
                                id: lyricsLines

                                anchors.fill: parent
                                interactive: false
                                model: Player.syltLyrics
                                currentIndex: Math.max(0, Player.currentLyricIndex)
                                highlightRangeMode: ListView.StrictlyEnforceRange
                                preferredHighlightBegin: lyricsLine.lineHeight
                                preferredHighlightEnd: lyricsLine.lineHeight * 2
                                highlightMoveDuration: VLCStyle.duration_long * 2
                                highlightMoveVelocity: -1

                                delegate: Text {
                                    required property int index
                                    required property var modelData
                                    readonly property bool isCurrent: index === Player.currentLyricIndex

                                    width: lyricsLines.width
                                    height: lyricsLine.lineHeight
                                    text: modelData.text
                                    elide: Text.ElideRight
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    font.pixelSize: VLCStyle.fontSize_xlarge
                                    font.weight: Font.DemiBold
                                    color: centerTheme.fg.primary
                                    opacity: isCurrent ? 1 : 0.4
                                    scale: isCurrent ? 1 : 0.8

                                    // the line coming up springs to its size
                                    Behavior on scale {
                                        NumberAnimation { duration: VLCStyle.duration_long; easing.type: Easing.OutBack }
                                    }
                                    Behavior on opacity {
                                        NumberAnimation { duration: VLCStyle.duration_long }
                                    }

                                    // a click on a line seeks to its time
                                    MouseArea {
                                        anchors.fill: parent
                                        enabled: Player.seekable && modelData.time.valid()
                                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                        onClicked: Player.setTime(modelData.time)
                                    }
                                }
                            }

                            Accessible.role: Accessible.StaticText
                            Accessible.name: qsTr("Lyrics")
                            Accessible.description: Player.currentLyric.text
                        }

                        Widgets.NavigableRow {
                            id: audioControls
                            opacity: audioFocusScope.chromeOpacity

                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: VLCStyle.margin_large

                            Binding on visible {
                                delayed: true
                                when: audioControls.componentCompleted
                                value: Player.videoTracks.count === 0 && centerContent.height > (audioControls.y + audioControls.height)
                            }

                            focus: true
                            spacing: VLCStyle.margin_xxsmall
                            Navigation.parentItem: rootPlayer
                            Navigation.upItem: topBar
                            Navigation.downItem: syncToPlaybackCheckBox

                            property bool componentCompleted: false

                            Component.onCompleted: {
                                componentCompleted = true
                            }

                            Widgets.IconToolButton {
                                text: VLCIcons.skip_back
                                // Terrikon: not on a live stream (a radio): no time to step in
                                visible: Player.seekable && Player.length.valid() && Player.length.toSeconds() > 0
                                font.pixelSize: VLCStyle.icon_audioPlayerButton
                                onClicked: Player.jumpBwd()
                                description: qsTr("Step back")

                                AccessibleCompat.id: "audioStepBackButton"
                            }

                            Widgets.ImageToolButton {
                                id: lyricsButton
                                // always there, dim when the song has no lyrics
                                opacity: Player.hasLyrics ? 1.0 : 0.4
                                sourceSize: Qt.size(VLCStyle.icon_audioPlayerButton, VLCStyle.icon_audioPlayerButton)
                                imageSource: SVGColorImage.colorize("qrc:///icons/lyrics.svg")
                                                 .color1(MainCtx.lyricsMode ? lyricsButton.colorContext.accent
                                                                            : lyricsButton.colorContext.fg.primary).uri()
                                checked: MainCtx.lyricsMode && Player.hasLyrics
                                // none in the file: a note with a link to look
                                // for them (LRCLIB), they then show here
                                onClicked: {
                                    if (Player.hasLyrics) {
                                        MainCtx.lyricsMode = !MainCtx.lyricsMode
                                        return
                                    }
                                    if (lyricsNote.opened)
                                        lyricsNote.close()
                                    else
                                        lyricsNote.open()
                                }
                                description: Player.hasLyrics ? qsTr("Lyrics") : ""

                                Connections {
                                    target: LyricsFinder
                                    function onStateChanged() {
                                        if (LyricsFinder.state === LyricsFinder.Found && Player.hasLyrics) {
                                            lyricsNote.close()
                                            MainCtx.lyricsMode = true
                                        }
                                    }
                                }

                                T.Popup {
                                    id: lyricsNote

                                    implicitWidth: implicitContentWidth + leftPadding + rightPadding
                                    implicitHeight: implicitContentHeight + topPadding + bottomPadding
                                    y: - height - VLCStyle.margin_xsmall
                                    x: (lyricsButton.width - width) / 2
                                    padding: VLCStyle.margin_small
                                    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent

                                    background: PlayerSurface {
                                        tokens: VLCStyle.playerSurfaces
                                        backdrop: VLCStyle.playerBackdrop
                                        role: PlayerSurface.CompactPanel
                                    }

                                    contentItem: Text {
                                        readonly property int state: LyricsFinder.state
                                        readonly property string link: "<a href=\"find\">%1</a>"
                                        readonly property string fileLink: " · <a href=\"file\">" + qsTr("From a file…") + "</a>"
                                        color: "white"
                                        linkColor: "white"
                                        font.underline: false
                                        font.pixelSize: VLCStyle.fontSize_normal
                                        textFormat: Text.StyledText
                                        horizontalAlignment: Text.AlignHCenter
                                        text: {
                                            switch (state) {
                                            case LyricsFinder.Searching:
                                                return qsTr("Looking for the lyrics…")
                                            case LyricsFinder.NotFound:
                                                return qsTr("No lyrics found for this song") + fileLink
                                            case LyricsFinder.Failed:
                                                return qsTr("LRCLIB does not answer.") + " " + link.arg(qsTr("Try again"))
                                            default:
                                                return qsTr("No lyrics in the file.") + " " + link.arg(qsTr("Find")) + fileLink
                                            }
                                        }
                                        onLinkActivated: (link) => {
                                            if (link === "file") {
                                                lyricsNote.close()
                                                LyricsFinder.loadFile()
                                            } else {
                                                LyricsFinder.find()
                                            }
                                        }

                                        HoverHandler {
                                            cursorShape: parent.hoveredLink !== "" ? VLCStyle.pointerCursor : Qt.ArrowCursor
                                        }
                                    }
                                }

                                Accessible.role: Accessible.Button
                                Accessible.name: qsTr("Toggle lyrics view")
                                AccessibleCompat.id: "audioLyricsButton"
                            }

                            Widgets.IconToolButton{
                                text: VLCIcons.skip_for
                                // Terrikon: not on a live stream (a radio): no time to step in
                                visible: Player.seekable && Player.length.valid() && Player.length.toSeconds() > 0
                                font.pixelSize: VLCStyle.icon_audioPlayerButton
                                onClicked: Player.jumpFwd()
                                description: qsTr("Step forward")

                                AccessibleCompat.id: "audioStepForwardButton"
                            }

                            Widgets.IconToolButton {
                                visible: !infoCards.visible
                                text: VLCIcons.playlist
                                font.pixelSize: VLCStyle.icon_audioPlayerButton
                                description: qsTr("Play Queue")
                                onClicked: playlistVisibility.togglePlaylistVisibility()

                                AccessibleCompat.id: "compactAudioPlayQueueButton"
                            }

                        }

                        // "Sync to Playback" checkbox pinned to bottom of right panel
                        Widgets.CheckBoxExt {
                            id: syncToPlaybackCheckBox

                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: VLCStyle.margin_small

                            visible: false

                            Binding on visible {
                                delayed: true
                                when: syncToPlaybackCheckBox.componentCompleted
                                value: audioFocusScope.lyricsLayoutActive &&
                                       centerContent.height > (syncToPlaybackCheckBox.y + syncToPlaybackCheckBox.height)
                            }

                            property bool componentCompleted: false

                            Component.onCompleted: {
                                componentCompleted = true
                            }

                            text: qsTr("Sync lyrics to playback")
                            // Use a Binding element rather than an inline binding
                            // so manual clicks (which write `checked` directly)
                            // don't permanently break the source-of-truth link.
                            Binding on checked {
                                when: lyricsLoader.item
                                value: lyricsLoader.item ? lyricsLoader.item.lyricsSyncToPlayback : true
                                restoreMode: Binding.RestoreBindingOrValue
                            }
                            onClicked: {
                                if (lyricsLoader.item)
                                    lyricsLoader.item.lyricsSyncToPlayback = checked
                            }

                            Accessible.role: Accessible.CheckBox
                            Accessible.name: qsTr("Sync lyrics to playback position")
                            AccessibleCompat.id: "syncToPlaybackCheckBox"

                            Navigation.parentItem: rootPlayer
                            Navigation.upItem: audioControls
                            Navigation.downItem: Player.isInteractive ? toggleControlBarButton : controlBar
                        }

                        // Terrikon: these lyrics are not the right ones: other
                        // versions found, a file of one's own
                        Widgets.ButtonExt {
                            id: otherLyricsButton

                            Layout.alignment: Qt.AlignHCenter
                            visible: syncToPlaybackCheckBox.visible
                            text: qsTr("Other lyrics…")
                            onClicked: LyricsFinder.showMenu()

                            Connections {
                                target: LyricsFinder
                                function onChoicesReady() { LyricsFinder.showMenu() }
                            }
                        }

                        // Terrikon: track details and a short view of the play queue.
                        RowLayout {
                            id: infoCards
                            opacity: audioFocusScope.chromeOpacity

                            readonly property int cardWidth: Math.min(VLCStyle.dp(320, VLCStyle.scale),
                                                                      (centerContent.width - VLCStyle.margin_xlarge * 3) / 2)
                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: VLCStyle.margin_large
                            spacing: VLCStyle.margin_normal

                            readonly property bool wantsCards: !audioFocusScope.lyricsLayoutActive
                                && Visualizer.musicCards && Player.videoTracks.count === 0
                                && cardWidth > VLCStyle.dp(160, VLCStyle.scale)

                            visible: false
                            Binding on visible {
                                delayed: true
                                when: infoCards.componentCompleted
                                value: infoCards.wantsCards
                                       && centerContent.height > (infoCards.y + infoCards.implicitHeight)
                            }
                            property bool componentCompleted: false
                            Component.onCompleted: componentCompleted = true

                            PlayerSurface {
                                tokens: VLCStyle.playerSurfaces
                                backdrop: materialBackdrop
                                Layout.preferredWidth: infoCards.cardWidth
                                Layout.alignment: Qt.AlignTop
                                implicitHeight: Math.max(detailsColumn.implicitHeight, queueColumn.implicitHeight) + VLCStyle.margin_normal * 2

                                TrackDetailsContent {
                                    id: detailsColumn
                                    anchors.fill: parent
                                    anchors.margins: VLCStyle.margin_normal
                                    details: rootPlayer._trackDetails
                                }
                            }

                            // "Next in queue"
                            PlayerSurface {
                                id: queueCard

                                readonly property bool orderedPlayback: !MainPlaylistController.random
                                    && MainPlaylistController.repeatMode === PlaylistController.PLAYBACK_REPEAT_NONE
                                    && MainPlaylistController.mediaStopAction === PlaylistController.MEDIA_STOPPED_CONTINUE

                                Layout.preferredWidth: infoCards.cardWidth
                                Layout.alignment: Qt.AlignTop
                                implicitHeight: Math.max(detailsColumn.implicitHeight, queueColumn.implicitHeight) + VLCStyle.margin_normal * 2

                                tokens: VLCStyle.playerSurfaces
                                backdrop: materialBackdrop

                                MusicQueuePreview {
                                    id: queuePreview
                                    source: MainPlaylistController
                                    // The rows affect the fit test; do not depend on its result.
                                    active: audioFocusScope.visible && infoCards.wantsCards
                                }

                                ColumnLayout {
                                    id: queueColumn
                                    anchors.fill: parent
                                    anchors.margins: VLCStyle.margin_normal
                                    spacing: VLCStyle.margin_xxsmall

                                    RowLayout {
                                        Layout.fillWidth: true

                                        Widgets.MenuLabel {
                                            Layout.fillWidth: true
                                            text: queueCard.orderedPlayback ? qsTr("Next in queue") : qsTr("Playlist order")
                                            font.weight: Font.Bold
                                            color: VLCStyle.playerSurfaces.overlayText
                                            elide: Text.ElideRight
                                        }

                                        Widgets.IconToolButton {
                                            text: VLCIcons.playlist
                                            description: qsTr("Play Queue")
                                            onClicked: playlistVisibility.togglePlaylistVisibility()
                                            AccessibleCompat.id: "audioPreviewPlayQueueButton"
                                        }
                                    }
                                    Repeater {
                                        model: queuePreview.entries
                                        delegate: RowLayout {
                                            required property var modelData

                                            Layout.fillWidth: true
                                            spacing: VLCStyle.margin_small

                                            Text {
                                                text: modelData.title + (modelData.artist ? " — " + modelData.artist : "")
                                                color: VLCStyle.playerSurfaces.overlayText
                                                font.pixelSize: VLCStyle.fontSize_normal
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                            }
                                            Text {
                                                text: modelData.duration.formatHMS()
                                                color: VLCStyle.playerSurfaces.overlayText
                                                opacity: 0.6
                                                font.pixelSize: VLCStyle.fontSize_normal
                                            }
                                        }
                                    }
                                    Text {
                                        visible: queuePreview.entries.length === 0
                                        text: MainPlaylistController.empty ? qsTr("The queue is empty") : qsTr("End of playlist order")
                                        color: VLCStyle.playerSurfaces.overlayText
                                        opacity: 0.6
                                        font.pixelSize: VLCStyle.fontSize_normal
                                    }
                                }
                            }
                        }
                    }

                    Widgets.SubtitleLabel {
                        id: labelVolume

                        anchors.right: parent.right
                        anchors.top: parent.top

                        anchors.rightMargin: VLCStyle.margin_normal
                        anchors.topMargin: VLCStyle.margin_xxsmall

                        visible: false

                        text: qsTr("Volume %1%").arg(Math.round(Player.volume * 100))

                        color: centerTheme.fg.primary

                        font.weight: Font.Normal

                        Connections {
                            target: Player

                            // Terrikon: the toast says it, as for a video
                            enabled: false
                            function onVolumeChanged() {
                                animationVolume.restart()
                            }
                        }

                        SequentialAnimation {
                            id: animationVolume

                            PropertyAction { target: labelVolume; property: "visible"; value: true }

                            PauseAnimation { duration: VLCStyle.duration_humanMoment }

                            PropertyAction { target: labelVolume; property: "visible"; value: false }
                        }
                    }

                }
            }
        }
    }

    T.Popup {
        id: compactDetails

        parent: topBar.trackDetailsAnchor
        width: Math.max(0, Math.min(VLCStyle.dp(320, VLCStyle.scale),
                                    rootPlayer.width - 2 * margins))
        implicitHeight: implicitContentHeight + topPadding + bottomPadding
        x: parent.width - width
        y: parent.height + VLCStyle.margin_xsmall
        margins: VLCStyle.margin_small
        padding: VLCStyle.margin_normal
        focus: true
        modal: true
        dim: false

        NativeVideoModalBlocker { popup: compactDetails }
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

        onAboutToShow: rootPlayer.lockUnlockAutoHide(true)
        onAboutToHide: rootPlayer.lockUnlockAutoHide(false)
        onClosed: {
            if (parent.visible)
                parent.forceActiveFocus(Qt.PopupFocusReason)
        }

        background: PlayerSurface {
            tokens: VLCStyle.playerSurfaces
            backdrop: VLCStyle.playerBackdrop
            role: PlayerSurface.CompactPanel
        }
        contentItem: TrackDetailsContent { details: rootPlayer._trackDetails }

        Connections {
            target: topBar.trackDetailsAnchor
            function onVisibleChanged() {
                if (!target.visible && compactDetails.visible)
                    compactDetails.close()
            }
        }
    }

    TopBar {
        id: topBar

        // Terrikon: the one visualization button, for any music
        showVisualization: true   // a video too: drawn over it
        onVisualizationRequested: (globalPos) => rootPlayer.chooseVisualization(globalPos)
        showTrackDetails: !MainCtx.hasEmbededVideo && Player.videoTracks.count === 0
                          && playerSpecializationLoader.item?.showTrackDetails === true
        onTrackDetailsRequested: compactDetails.open()

        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right

        z: 1

        topMargin: VLCStyle.applicationVerticalMargin
        sideMargin: VLCStyle.applicationHorizontalMargin

        textWidth: playlistVisibility.isPlaylistVisible
                 ? rootPlayer.width - playlistpopup.width
                 : rootPlayer.width

        // NOTE: With pinned controls, the top controls are hidden when switching to
        //       fullScreen. Except when resume is visible
        // A native child cannot show QML over the video. Keep these
        // bars visible in the reserved margins, including while switching modes.
        visible: rootPlayer._nativeVideo || (topBarFade.fadeVisible && (!MainCtx.pinVideoControls
                  || MainCtx.intfMainWindow.visibility !== Window.FullScreen || resumeVisible))
        opacity: rootPlayer._nativeVideo ? 1 : topBarFade.fadeOpacity

        focus: true
        // Terrikon: with music the song's name is under the cover; the top
        // names the album it plays from, as Spotify does
        title: MainCtx.hasEmbededVideo ? Player.title : Player.album

        pinControls: MainCtx.pinVideoControls

        showCSD: MainCtx.clientSideDecoration && (MainCtx.intfMainWindow.visibility !== Window.FullScreen)
        showToolbar: MainCtx.hasToolbarMenu && (MainCtx.intfMainWindow.visibility !== Window.FullScreen)
        playlistVisible: playlistVisibility.isPlaylistVisible

        plListView: {
            if (playlistpopup.active)
                return playlistpopup.item
            else if (playlistWindowLoader?.status === Loader.Ready)
                return playlistWindowLoader.item.playlistView
            else
                return null
        }

        Navigation.parentItem: rootPlayer
        Navigation.downItem: {
            if (playlistVisibility.isPlaylistVisible)
                return playlistpopup
            if (MainCtx.hasEmbededVideo)
                return playerSpecializationLoader
            if (Player.isInteractive)
                return toggleControlBarButton
            return controlBar
        }

        //initial state value is "", using a binding avoid animation on startup
        Binding on state {
            when: playerToolbarVisibilityFSM.started
            value: (playerToolbarVisibilityFSM.isVisible || rootPlayer._controlsUnderVideo) ? "visible" : "hidden"
        }

        onTogglePlaylistVisibility: playlistVisibility.togglePlaylistVisibility()

        onRequestLockUnlockAutoHide: (lock) => {
            rootPlayer.lockUnlockAutoHide(lock)
        }

        onBackRequested: {
            rootPlayer._leavePlayer()
            MainCtx.playerView = false
        }

        FadeControllerStateGroup {
            id: topBarFade
            state: topBar.state
        }

        // TODO: Make TopBar a Control and use background
        Widgets.AcrylicBackground {
            id: topBarAcrylicBg

            z: -1

            anchors.fill: parent

            opacity: {
                if (MainCtx.hasEmbededVideo && !MainCtx.pinVideoControls && !rootPlayer.displayFadeRectangles) {
                    return 0.6
                } else if (MainCtx.intfMainWindow.visibility === Window.FullScreen && MainCtx.hasEmbededVideo) {
                    return MainCtx.pinOpacity
                } else {
                    return 1.0
                }
            }

            tintColor: windowTheme.bg.primary

            visible: MainCtx.pinVideoControls || (MainCtx.hasEmbededVideo && !rootPlayer.displayFadeRectangles)
        }
    }

    Loader {
        id: playlistpopup

        anchors {
            // NOTE: When the controls are pinned we display the playqueue under the topBar.
            top: (rootPlayer._controlsUnderVideo) ? topBar.bottom
                                                  : parent.top

            right: parent.right
            bottom: parent.bottom

            bottomMargin: parent.height - rootPlayer.positionSliderY
        }

        focus: false

        active: MainCtx.playqueuePanel.docked

        //initial state value is "", using a binding avoid animation on startup
        Binding on state {
            when: playlistVisibility.started
            value: (status === Loader.Ready && playlistVisibility.isPlaylistVisible) ? "expanded" : "retracted"
        }

        Component.onCompleted: {
            Qt.callLater(() => { playlistTransition.enabled = true; })
        }

        states: [
            State {
                name: "expanded"
                PropertyChanges {
                    playlistpopup.width: playlistpopup.implicitWidth
                    playlistpopup.visible: true
                }
           }, State {
                name: "retracted"
                PropertyChanges {
                    playlistpopup.width: 0
                    playlistpopup.visible: false
                }
           }
        ]

        transitions: Transition {
            id: playlistTransition
            enabled: false

            from: "retracted"; to: "expanded";
            reversible: true

            SequentialAnimation {
                PropertyAction { property: "visible" }

                NumberAnimation {
                    property: "width"
                    duration: VLCStyle.duration_short
                    easing.type: Easing.InOutSine
                }
            }
        }

        sourceComponent: PlaylistPane {
            id: playlistView

            property real maximumWidth: (rootPlayer.width + playlistView.rightPadding) / 2

            implicitWidth: Helpers.clamp(MainCtx.playqueuePanel.width
                                 , playlistView.minimumWidth
                                 , playlistView.maximumWidth)
            height: playlistpopup.height

            useAcrylic: false
            focus: true

            Binding {
                target: playlistView.background
                property: "opacity"
                value: MainCtx.panelOpacity
            }

            wheelEnabled: true

            rightPadding: VLCStyle.applicationHorizontalMargin
            topPadding:  {
                if (rootPlayer._controlsUnderVideo)
                    return VLCStyle.margin_normal
                else
                    // NOTE: We increase the padding accordingly to avoid overlapping the TopBar.
                    return topBar.reservedHeight
            }
            bottomPadding: 0

            background: Rectangle {
                color: windowTheme.bg.primary.alpha(0.8)
            }

            view.fadingEdge.pixelAlignedForDPR: !controlBar.visible

            Navigation.parentItem: rootPlayer
            Navigation.upItem: topBar
            Navigation.downItem: Player.isInteractive ? toggleControlBarButton : controlBar
            Navigation.leftAction: closePlaylist
            Navigation.cancelAction: closePlaylist

            function closePlaylist() {
                playlistVisibility.togglePlaylistVisibility()
                if (audioControls.visible)
                    audioControls.forceActiveFocus()
                else
                    controlBar.forceActiveFocus()
            }


            Widgets.HorizontalResizeHandle {
                id: resizeHandle

                property bool _inhibitMainCtxUpdate: false

                parent: playlistView

                anchors {
                    top: parent.top
                    bottom: parent.bottom
                    left: parent.left
                }

                atRight: false
                currentWidth: playlistpopup.width

                maximumWidth: playlistView.maximumWidth
                minimumWidth: playlistView.minimumWidth

                onRequestedWidthChanged: {
                    if (!_inhibitMainCtxUpdate)
                        MainCtx.playqueuePanel.width = requestedWidth
                }

                Component.onCompleted:  _updateFromMainCtx()

                function _updateFromMainCtx() {
                    if (requestedWidth === MainCtx.playqueuePanel.width)
                        return

                    _inhibitMainCtxUpdate = true
                    requestedWidth = MainCtx.playqueuePanel.width
                    _inhibitMainCtxUpdate = false
                }

                Connections {
                    target: MainCtx.playqueuePanel

                    function onWidthChanged() {
                        resizeHandle._updateFromMainCtx()
                    }
                }
            }
        }
    }

    Timer {
        // NavigationBox's visibility depends on this timer
        id: interactiveAutoHideTimer
        running: false
        repeat: false
        interval: 3000
    }

    NavigationBox {
        id: navBox
        visible: Player.isInteractive && navBox.show
                    && (interactiveAutoHideTimer.running
                    || navBox.hovered || !MainCtx.hasEmbededVideo)

        x: rootPlayer.x + VLCStyle.margin_normal + VLCStyle.applicationHorizontalMargin
        y: controlBar.y - navBox.height - VLCStyle.margin_normal

        dragXMin: 0
        dragXMax: rootPlayer.width - navBox.width
        dragYMin: 0
        dragYMax: rootPlayer.height - navBox.height

        Drag.onDragStarted: (controlId) => {
            navBox.x = drag.x
            navBox.y = drag.y
        }
    }

    Connections {
        target: MainCtx
        function onNavBoxToggled() { interactiveAutoHideTimer.restart() }
    }

    Connections {
        target: rootPlayer
        function onWidthChanged() {
            if (navBox.x > navBox.dragXMax)
                navBox.x = navBox.dragXMax
        }
        function onHeightChanged() {
            if (navBox.y > navBox.dragYMax)
                navBox.y = navBox.dragYMax
        }
    }

    Widgets.ButtonExt {
        id: toggleControlBarButton
        visible: Player.isInteractive
                 && MainCtx.hasEmbededVideo
                 && !(MainCtx.pinVideoControls && !Player.fullscreen)
                 && (interactiveAutoHideTimer.running === true
                     || controlBar.state !== "hidden" || toggleControlBarButton.hovered)
        focus: true
        anchors {
            bottom: controlBar.state === "hidden" ? parent.bottom : controlBar.top
            horizontalCenter: parent.horizontalCenter
        }
        iconSize: VLCStyle.icon_large
        iconTxt: controlBar.state === "hidden" ? VLCIcons.expand_inverted : VLCIcons.expand

        Navigation.parentItem: rootPlayer
        Navigation.upItem: playlistVisibility.isPlaylistVisible ? playlistpopup : (MainCtx.hasEmbededVideo ? playerSpecializationLoader : topBar)
        Navigation.downItem: controlBar

        onClicked:{
            playerToolbarVisibilityFSM.askShow();
        }
    }

    Widgets.FloatingNotification {
        id: notif

        anchors {
            bottom: controlBar.top
            left: parent.left
            right: parent.right
            margins: VLCStyle.margin_large
        }
    }

    ClipCropFrame {
        anchors.fill: playerSpecializationLoader
        overlayEnabled: !rootPlayer._nativeVideo
    }

    // Speed before a press and hold, 0 when not holding
    property real _heldRate: 0

    // Qt draws without the graphics card (set by the music view)
    property bool _softwareRenderer: false

    // There the blurred cover behind the music is off, as the real blur
    // costs too much. Asked once: a cheap blur instead, or none. The
    // music menu keeps the switch.
    Rectangle {
        id: softBlurCard

        objectName: "softBlurCard"
        visible: rootPlayer._softwareRenderer && !MainCtx.hasEmbededVideo
                 && Visualizer.softBlur === Visualizer.SoftBlurAsk
                 && !Visualizer.economyMode && Visualizer.background === 0
        z: 10
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: VLCStyle.dp(72, VLCStyle.scale)

        width: Math.min(VLCStyle.dp(440, VLCStyle.scale), rootPlayer.width - VLCStyle.margin_large * 2)
        height: softBlurColumn.implicitHeight + VLCStyle.margin_normal * 2
        radius: VLCStyle.dp(8, VLCStyle.scale)
        color: VLCStyle.playerSurfaces.noticeFill

        Column {
            id: softBlurColumn

            anchors.fill: parent
            anchors.margins: VLCStyle.margin_normal
            spacing: VLCStyle.margin_small

            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Terrikon is drawn without the graphics card here, so the blurred cover is off. A simplified blur costs almost nothing.")
                color: VLCStyle.playerSurfaces.overlayText
                font.pixelSize: VLCStyle.fontSize_normal
            }

            Row {
                anchors.right: parent.right
                spacing: VLCStyle.margin_small

                Widgets.ActionButtonOverlay {
                    text: qsTr("Keep it off")
                    onClicked: Visualizer.softBlur = Visualizer.SoftBlurOff
                }

                Widgets.ActionButtonPrimary {
                    text: qsTr("Use simplified blur")
                    onClicked: Visualizer.softBlur = Visualizer.SoftBlurCheap
                }
            }
        }
    }
    property double _holdEndedAt: 0

    // Short messages for what keys and wheels do: a jump, the volume, the
    // speed, a track, a mark. VLC's own text over the video is off.
    Rectangle {
        id: osdToast

        property string text: ""
        readonly property bool hintsEnabled: MainCtx.playerAids.playbackHints
        onHintsEnabledChanged: {
            if (!hintsEnabled) {
                if (osdHideTimer)
                    osdHideTimer.stop()
                text = ""
                opacity = 0
            }
        }

        function show(message) {
            if (!hintsEnabled)
                return
            text = message
            opacity = 1
            osdHideTimer.restart()
        }

        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: VLCStyle.margin_xlarge

        visible: hintsEnabled && text !== "" && opacity > 0 && rootPlayer._heldRate === 0
        opacity: 0
        Behavior on opacity { NumberAnimation { duration: VLCStyle.playerSurfaces.controlTransition } }

        width: osdLabel.implicitWidth + VLCStyle.margin_normal * 2
        height: osdLabel.implicitHeight + VLCStyle.margin_xsmall * 2
        radius: height / 2
        color: VLCStyle.playerSurfaces.noticeFill

        Text {
            id: osdLabel
            anchors.centerIn: parent
            text: osdToast.text
            color: VLCStyle.playerSurfaces.overlayText
            font.pixelSize: VLCStyle.fontSize_large
            font.weight: Font.DemiBold
        }

        Timer {
            id: osdHideTimer
            interval: VLCStyle.playerSurfaces.noticeHold
            onTriggered: osdToast.opacity = 0
        }
    }

    // At the end of a video that stays on its last frame (autoplay off), a
    // card names the next video in the queue; a click plays it. Nothing is
    // started by itself.
    PlayerActionButton {
        id: nextCard

        readonly property bool atEnd: Player.hasVideoOutput && Player.pausedAtEof
        readonly property string nextTitle: atEnd ? MainPlaylistController.orderedNextTitle : ""

        objectName: "nextCard"
        visible: MainCtx.playerAids.nextCard && nextTitle !== ""
        z: 10
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: VLCStyle.margin_large
        anchors.bottomMargin: VLCStyle.dp(110, VLCStyle.scale)

        width: Math.min(VLCStyle.dp(360, VLCStyle.scale), rootPlayer.width - VLCStyle.margin_large * 2)
        height: nextColumn.implicitHeight + VLCStyle.margin_normal * 2
        text: qsTr("Up next") + ": " + nextTitle
        onClicked: MainPlaylistController.next()

        background: Rectangle {
            radius: VLCStyle.dp(8, VLCStyle.scale)
            color: VLCStyle.playerSurfaces.noticeFill
            border.width: nextCard.visualFocus ? Math.max(1, VLCStyle.playerSurfaces.outlineWidth) : 0
            border.color: VLCStyle.playerSurfaces.overlayText
        }

        contentItem: Column {
            id: nextColumn
            Accessible.ignored: true
            spacing: VLCStyle.margin_xxxsmall
            Text {
                text: qsTr("Up next")
                color: Qt.rgba(1, 1, 1, 0.65)
                font.pixelSize: VLCStyle.fontSize_normal
            }
            Text {
                width: parent.width
                text: nextCard.nextTitle
                color: "white"
                font.pixelSize: VLCStyle.fontSize_large
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
        }
        padding: VLCStyle.margin_normal
        HoverHandler { cursorShape: VLCStyle.pointerCursor }
    }

    // Counters of the input (key Alt+I): rates, decoded and lost frames. Hidden
    // by default, no setting.
    Rectangle {
        id: statsCard

        function _rate(v) {
            return v >= 1e6 ? (v / 1e6).toFixed(2) + " Mb/s" : Math.round(v / 1e3) + " kb/s"
        }

        // The counters change several times a second: followed only while
        // shown. A hidden card still takes part in the scene, so each new
        // value would make the whole window draw again.
        readonly property var _s: visible ? Player.stats : ({})
        readonly property var _rows: [
            [qsTr("Input"), _rate(_s.inputBitrate || 0)],
            [qsTr("Stream"), _rate(_s.demuxBitrate || 0)],
            [qsTr("Video decoded"), "" + (_s.decodedVideo || 0)],
            [qsTr("Shown"), "" + (_s.displayed || 0)],
            [qsTr("Late"), "" + (_s.late || 0)],
            [qsTr("Lost frames"), "" + (_s.lost || 0)],
            [qsTr("Audio decoded"), "" + (_s.decodedAudio || 0)],
            [qsTr("Lost audio"), "" + (_s.lostAudio || 0)],
            [qsTr("Corrupted"), "" + (_s.corrupted || 0)]
        ]

        objectName: "statsCard"
        visible: rootPlayer.statsVisible
        z: 10
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.leftMargin: VLCStyle.margin_large
        anchors.topMargin: VLCStyle.dp(72, VLCStyle.scale)

        width: statsColumn.implicitWidth + VLCStyle.margin_normal * 2
        height: statsColumn.implicitHeight + VLCStyle.margin_normal * 2
        radius: VLCStyle.playerSurfaces.compactRadius
        color: VLCStyle.playerSurfaces.secondaryNoticeFill

        Column {
            id: statsColumn
            anchors.centerIn: parent
            spacing: VLCStyle.margin_xxxsmall

            // One row per counter, made once: a new array of rows as the
            // model would make every row again at each update
            Repeater {
                model: statsCard._rows.length
                delegate: Row {
                    required property int index
                    readonly property var modelData: statsCard._rows[index]
                    spacing: VLCStyle.margin_normal
                    Text {
                        width: VLCStyle.dp(110, VLCStyle.scale)
                        text: modelData[0]
                        color: VLCStyle.playerSurfaces.overlaySecondaryText
                        font.pixelSize: VLCStyle.fontSize_normal
                    }
                    Text {
                        width: VLCStyle.dp(90, VLCStyle.scale)
                        horizontalAlignment: Text.AlignRight
                        text: modelData[1]
                        color: VLCStyle.playerSurfaces.overlayText
                        font.pixelSize: VLCStyle.fontSize_normal
                        font.weight: Font.DemiBold
                    }
                }
            }
        }
    }

    function _delayText(ms) {
        return (ms > 0 ? "+" : ms < 0 ? "−" : "") + qsTr("%1 s").arg((Math.abs(ms) / 1000).toLocaleString(Qt.locale(Qt.locale().name), "f", 1))
    }

    // A jump by a key, on the side it goes, as video sites show it: arrows
    // running that way and how far; jumps in a row add up
    Rectangle {
        id: seekHint

        property int total: 0
        readonly property bool forward: total > 0
        property real phase: 0
        readonly property bool hintsEnabled: MainCtx.playerAids.seekHints
        onHintsEnabledChanged: {
            if (!hintsEnabled) {
                if (seekHintTimer)
                    seekHintTimer.stop()
                if (seekHintRun)
                    seekHintRun.stop()
                total = 0
                opacity = 0
            }
        }

        function show(seconds) {
            if (!hintsEnabled)
                return
            if (total !== 0 && opacity > 0 && (seconds > 0) === (total > 0))
                total += seconds
            else
                total = seconds
            opacity = 1
            seekHintTimer.restart()
            seekHintRun.restart()
        }

        function _amount(seconds) {
            const s = Math.abs(seconds)
            return (seconds > 0 ? "+" : "−")
                   + (s % 60 === 0 ? qsTr("%1 min").arg(s / 60) : qsTr("%1 s").arg(s))
        }

        anchors.verticalCenter: parent.verticalCenter
        x: (forward ? parent.width * 0.8 : parent.width * 0.2) - width / 2

        visible: hintsEnabled && total !== 0 && opacity > 0 && rootPlayer._heldRate === 0
        opacity: 0
        Behavior on opacity { NumberAnimation { duration: VLCStyle.playerSurfaces.controlTransition } }

        width: seekHintRow.implicitWidth + VLCStyle.margin_normal * 2
        height: seekHintRow.implicitHeight + VLCStyle.margin_small * 2
        radius: height / 2
        color: VLCStyle.playerSurfaces.gestureFill

        Row {
            id: seekHintRow
            anchors.centerIn: parent
            spacing: VLCStyle.margin_small
            // the arrows on the side it goes: "+5 >>>", "<<< -5"
            layoutDirection: seekHint.forward ? Qt.RightToLeft : Qt.LeftToRight

            // three arrows lit one after the other, the way it goes
            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: -VLCStyle.dp(2, VLCStyle.scale)
                layoutDirection: seekHint.forward ? Qt.LeftToRight : Qt.RightToLeft

                Repeater {
                    model: 3
                    Text {
                        required property int index
                        text: seekHint.forward ? "\u25B8" : "\u25C2"
                        color: VLCStyle.playerSurfaces.overlayText
                        font.pixelSize: VLCStyle.fontSize_xlarge * 1.5
                        opacity: 0.25 + 0.75 * Math.max(0, 1 - Math.abs(seekHint.phase - index))
                    }
                }
            }

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: seekHint._amount(seekHint.total)
                color: VLCStyle.playerSurfaces.overlayText
                font.pixelSize: VLCStyle.fontSize_large
                font.weight: Font.DemiBold
            }
        }

        NumberAnimation {
            id: seekHintRun
            target: seekHint
            property: "phase"
            from: -0.5
            to: 3
            duration: VLCStyle.playerSurfaces.gestureSweep
        }

        Timer {
            id: seekHintTimer
            interval: VLCStyle.playerSurfaces.gestureHold
            onTriggered: seekHint.opacity = 0
        }
    }

    Connections {
        target: TerrikonActions
        function onOsd(text) { osdToast.show(text) }
        function onJumped(seconds) { seekHint.show(seconds) }
    }

    Connections {
        target: TerrikonActions
        function onStatsToggleRequested() { rootPlayer.statsVisible = !rootPlayer.statsVisible }
    }

    // The player sets volume and speed while starting: no message then
    Timer {
        id: osdArmTimer
        interval: 2000
        running: true
    }

    Connections {
        target: Player
        enabled: !osdArmTimer.running

        function onVolumeChanged() {
            osdToast.show(qsTr("Volume %1%").arg(Math.round(Player.volume * 100)))
        }
        function onMutedChanged() {
            osdToast.show(Player.muted ? qsTr("Muted")
                                       : qsTr("Volume %1%").arg(Math.round(Player.volume * 100)))
        }
        function onRateChanged() {
            // press and hold has its own badge
            if (rootPlayer._heldRate !== 0 || Date.now() - rootPlayer._holdEndedAt < 600)
                return
            osdToast.show(qsTr("Speed %1×").arg(+Player.rate.toFixed(2)))
        }
        function onAudioDelayChanged() {
            osdToast.show(qsTr("Audio delay %1").arg(rootPlayer._delayText(Player.audioDelayMS)))
        }
        function onSubtitleDelayChanged() {
            osdToast.show(qsTr("Subtitle delay %1").arg(rootPlayer._delayText(Player.subtitleDelayMS)))
        }
        function onInputChanged() { osdArmTimer.restart() }
    }

    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: VLCStyle.margin_xlarge

        visible: rootPlayer._heldRate !== 0
        width: speedLabel.implicitWidth + VLCStyle.margin_normal * 2
        height: speedLabel.implicitHeight + VLCStyle.margin_xsmall * 2
        radius: height / 2
        color: VLCStyle.playerSurfaces.noticeFill

        Text {
            id: speedLabel
            anchors.centerIn: parent
            text: "2×  ▶▶"
            color: VLCStyle.playerSurfaces.overlayText
            font.pixelSize: VLCStyle.fontSize_large
            font.weight: Font.DemiBold
        }
    }

    // The queue may still cover the video during its closing animation.
    readonly property bool _edgeQueueAvailable: MainCtx.hasEmbededVideo
        && !rootPlayer._nativeVideo
        && !(playlistpopup.active && (playlistVisibility.isPlaylistVisible
                                     || (playlistpopup.visible && playlistpopup.width > 0)))

    // Previous and next video: a tall band at mid-height along each side.
    // Only a revealed button takes clicks; otherwise use the video surface.
    component EdgeZone: Item {
        id: zone

        property bool forward: true
        property bool available: false
        // Pointer in scene coordinates, from the video surface (_pointer)
        property point pointer: Qt.point(-1, -1)

        readonly property bool _hot: {
            const p = zone.mapFromItem(null, pointer.x, pointer.y)
            return p.x >= 0 && p.x <= width && p.y >= 0 && p.y <= height
        }

        signal activated()
        signal doubleActivated(bool forward)

        visible: rootPlayer._edgeQueueAvailable
                 && MainCtx.playerAids.edgeQueue && available && !ClipSelection.active
        onVisibleChanged: if (!visible) singleClick.stop()
        width: VLCStyle.dp(96, VLCStyle.scale)
        height: parent.height / 3
        anchors.verticalCenter: parent.verticalCenter

        // Takes the click only; the hover comes from the player (_pointer)
        MouseArea {
            anchors.fill: parent
            enabled: zone._hot
            acceptedButtons: Qt.LeftButton
            cursorShape: VLCStyle.pointerCursor
            onClicked: singleClick.restart()
            onDoubleClicked: {
                singleClick.stop()
                zone.doubleActivated(zone.forward)
            }
        }

        Timer {
            id: singleClick
            interval: Qt.styleHints.mouseDoubleClickInterval
            onTriggered: if (zone.visible) zone.activated()
        }

        // Do not apply a deferred click to the next input if the old
        // input ends or is replaced before the double-click interval.
        Connections {
            target: Player
            function onInputChanged() { singleClick.stop() }
        }

        Rectangle {
            anchors.centerIn: parent
            width: VLCStyle.dp(56, VLCStyle.scale)
            height: width
            radius: width / 2
            color: VLCStyle.playerSurfaces.mediaControlFill
            opacity: zone._hot ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: VLCStyle.playerSurfaces.controlTransition } }

            Text {
                anchors.centerIn: parent
                text: zone.forward ? VLCIcons.next : VLCIcons.previous
                color: VLCStyle.playerSurfaces.overlayText
                font.family: VLCIcons.fontFamily
                font.pixelSize: VLCStyle.icon_normal
            }
        }
    }

    // Where the pointer is over the video, in scene coordinates, for the
    // edge zones; forgotten when it stops moving, as the controls are
    property point _pointer: Qt.point(-1, -1)

    Timer {
        id: pointerRestTimer
        interval: 2500
        onTriggered: rootPlayer._pointer = Qt.point(-1, -1)
    }

    EdgeZone {
        anchors.left: parent.left
        pointer: rootPlayer._pointer
        forward: false
        available: MainPlaylistController.hasPrev
        onActivated: MainPlaylistController.prev()
        onDoubleActivated: (forward) => playerSpecializationLoader.item?.edgeDoubleClick(forward)
    }

    EdgeZone {
        anchors.right: parent.right
        pointer: rootPlayer._pointer
        forward: true
        available: MainPlaylistController.hasNext
        onActivated: MainPlaylistController.next()
        onDoubleActivated: (forward) => playerSpecializationLoader.item?.edgeDoubleClick(forward)
    }

    Loader {
        active: MainCtx.playerAids.chapterSkip
        sourceComponent: SkipChapterButton {
            controlsShown: controlBar.state === "visible"
        }

        anchors {
            right: parent.right
            bottom: (controlBar.state === "visible") ? controlBar.top : parent.bottom
            rightMargin: VLCStyle.margin_xlarge + VLCStyle.applicationHorizontalMargin
            bottomMargin: VLCStyle.margin_xlarge
        }
    }

    ControlBar {
        id: controlBar

        visible: rootPlayer._nativeVideo || controlBarFade.fadeVisible
        opacity: rootPlayer._nativeVideo ? 1 : controlBarFade.fadeOpacity

        anchors {
            bottom: parent.bottom
            left: parent.left
            right: parent.right
        }

        hoverEnabled: true

        focus: true

        rightPadding: VLCStyle.applicationHorizontalMargin
        leftPadding: VLCStyle.applicationHorizontalMargin
        bottomPadding: VLCStyle.applicationVerticalMargin + VLCStyle.margin_xsmall

        textPosition: (MainCtx.pinVideoControls)
                      ? ControlBar.TimeTextPosition.LeftRightSlider
                      : ControlBar.TimeTextPosition.AboveSlider

        // hide right text so that it won't overlap with play queue
        showRemainingTime: (textPosition !== ControlBar.TimeTextPosition.AboveSlider)
                           || !playlistVisibility.isPlaylistVisible

        onStateChanged: {
            if (state === "visible")
                showChapterMarks()
        }

        Navigation.parentItem: rootPlayer
        Navigation.upItem: {
            if (playlistVisibility.isPlaylistVisible)
                return playlistpopup
            if (Player.isInteractive)
                return toggleControlBarButton
            if (!MainCtx.hasEmbededVideo)
                return playerSpecializationLoader
            return topBar
        }

        //initial state value is "", using a binding avoid animation on startup
        Binding on state {
            when: playerToolbarVisibilityFSM.started
            value: (playerToolbarVisibilityFSM.isVisible || rootPlayer._controlsUnderVideo) ? "visible" : "hidden"
        }

        onRequestLockUnlockAutoHide: (lock) => rootPlayer.lockUnlockAutoHide(lock)

        identifier: (Player.hasVideoOutput) ? PlayerControlbarModel.Videoplayer
                                            : PlayerControlbarModel.Audioplayer

        onHoveredChanged: rootPlayer.lockUnlockAutoHide(hovered)

        background: Rectangle {
            id: controlBarBackground

            visible: !MainCtx.hasEmbededVideo || MainCtx.pinVideoControls || !rootPlayer.displayFadeRectangles

            opacity: {
                if (MainCtx.hasEmbededVideo && !MainCtx.pinVideoControls && !rootPlayer.displayFadeRectangles) {
                    return 0.6
                } else if ((Window.visibility === Window.FullScreen) && MainCtx.hasEmbededVideo) {
                    return MainCtx.pinOpacity
                } else if (AcrylicController.enabled || !MainCtx.hasEmbededVideo) {
                    return 0.7
                } else {
                    return 1.0
                }
            }

            color: windowTheme.bg.primary
        }

        FadeControllerStateGroup {
            id: controlBarFade
            state: controlBar.state
        }
    }

    QmlAudioContextMenu {
        id: audioContextMenu

        ctx: MainCtx
    }

    // Terrikon: while the panel of the visualization is open, the
    // visualization (not the ring) is moved up and down by dragging it. Let
    // go near the time line, it sticks to it and follows it; elsewhere it
    // keeps its distance from the bottom of the player. A press anywhere
    // else closes the panel and goes on as usual.
    MouseArea {
        id: visMover

        anchors.fill: parent
        z: 1000
        enabled: visPanel.visible
        hoverEnabled: true
        preventStealing: true
        cursorShape: (_over || pressed) ? Qt.SizeVerCursor : Qt.ArrowCursor

        property bool _over: false
        property bool _near: false
        property real _lineY: 0
        property real _pressY: 0
        property real _startBottom: 0

        readonly property Item _it: {
            const it = rootPlayer._visItem
            return (it && it.visible && it.style !== 0 && it.style !== 1) ? it : null
        }
        // where the bottom of the drawing is, and would be on the time line
        function _bottom() { return _it.mapToItem(visMover, 0, _it.height).y }
        function _lineBottom() { return _bottom() - _it.transform[0].y }
        // the drawing takes the lower third of the item, about
        function _hit(y) {
            return !!_it && y >= _it.mapToItem(visMover, 0, _it.height * .66).y - VLCStyle.margin_small
                         && y <= _bottom() + VLCStyle.margin_small
        }

        onPositionChanged: (mouse) => {
            if (!pressed) {
                _over = _hit(mouse.y)
                return
            }
            if (!_it)
                return
            const bottom = Math.max(_it.mapToItem(visMover, 0, 0).y + _it.height * .4,
                                    Math.min(height, _startBottom + mouse.y - _pressY))
            const line = _lineBottom()
            _lineY = line
            _near = Math.abs(bottom - line) < VLCStyle.dp(24, VLCStyle.scale)
            // in the coordinates of its parent, whose bottom it keeps to
            const parentBottom = _it.parent.mapFromItem(visMover, 0, bottom).y
            Visualizer.bottomGap = _it.parent.height - parentBottom
            Visualizer.onTimeLine = false
        }
        onPressed: (mouse) => {
            if (!_hit(mouse.y)) {
                mouse.accepted = false
                visPanel.close()
                return
            }
            _pressY = mouse.y
            _startBottom = _bottom()
        }
        onReleased: {
            if (_near)
                Visualizer.onTimeLine = true
            _near = false
        }
        onCanceled: _near = false

        // where it would stick
        Rectangle {
            visible: visMover._near && !!visMover._it
            x: 0
            width: parent.width
            height: 2
            y: visMover._lineY - 1
            color: windowTheme.accent
        }
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        enabled: !MainCtx.hasEmbededVideo

        onTapped: (eventPoint, button) => {
            if (button & Qt.RightButton) {
                audioContextMenu.popup(eventPoint.globalPosition)
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.BackButton
        propagateComposedEvents: true
        cursorShape: undefined
        onClicked: {
            MainCtx.playerView = false
        }
    }

    //filter key events to keep toolbar
    //visible when user navigates within the control bar
    KeyEventFilter {
    id: filter
    target: MainCtx.intfMainWindow

        Keys.onPressed: (event) => {
            if (Player.isInteractive)
                interactiveAutoHideTimer.restart()
            else
                playerToolbarVisibilityFSM.keyboardMove()
        }
    }
}
