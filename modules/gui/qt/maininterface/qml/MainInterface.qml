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

// NOTE: All available modules used throughout the interface, at least the ones
//       that are unconditionally available, must be imported here as well, so
//       that if they can not be imported the interface can close gracefully:
import QtQml
import QtQml.Models
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import QtQuick.Templates
import QtQuick.Window

import VLC.MainInterface
import VLC.Widgets as Widgets
import VLC.Style
import VLC.Util
import VLC.Playlist
import VLC.Player
import VLC.Dialogs
// import VLC.MediaLibrary
import VLC.Menus
import VLC.Network
import VLC.PlayerControls
import VLC.Terrikon

Item {
    id: root

    Accessible.role: Accessible.Client
    Accessible.name: qsTr("Main interface")
    AccessibleCompat.id: "mainInterface"

    property bool _extendedFrameVisible: MainCtx.windowSuportExtendedFrame
                                      && MainCtx.clientSideDecoration
                                      && (MainCtx.intfMainWindow.visibility === Window.Windowed)

    Item {
        id: g_mainInterface

        anchors.fill: parent
        anchors.topMargin: MainCtx.windowExtendedMargin
        anchors.leftMargin: MainCtx.windowExtendedMargin
        anchors.rightMargin: MainCtx.windowExtendedMargin
        anchors.bottomMargin: MainCtx.windowExtendedMargin

        Binding {
            target: VLCStyle
            property: "appWidth"
            value: g_mainInterface.width
        }

        Binding {
            target: VLCStyle
            property: "appHeight"
            value: g_mainInterface.height
        }

        Binding {
            target: MainCtx
            property: "windowExtendedMargin"
            value: _extendedFrameVisible ? (Qt.platform.pluginName.startsWith("wayland") ? 60 : 30) : 0
        }

        Window.onWindowChanged: {
            if (Window.window && !Qt.colorEqual(Window.window.color, "transparent")) {
                Window.window.color = Qt.binding(function() {
                    const bg = theme.bg.primary
                    return MainCtx.nativeVideoChild ? Qt.rgba(bg.r, bg.g, bg.b, 1) : bg
                })
            }
        }

        DragHandler {
            id: historyDragHandler

            acceptedDevices: PointerDevice.TouchScreen | PointerDevice.TouchPad

            target: null

            minimumPointCount: 2
            maximumPointCount: 2

            grabPermissions: PointerHandler.CanTakeOverFromAnything

            yAxis.enabled: false

            property double accumulatedDelta: 0.0

            readonly property real threshold: 80.0

            xAxis.onActiveValueChanged: (delta) => {
                // We do not want to set enabled based on history condition, because the gesture should be captured
                // regardless to prevent confusion:
                if (History.previousEmpty && (MainCtx.effectiveMainInterfaceMode === MainCtx.MAININTERFACE_MODE_MAINDISPLAY))
                    return

                historyDragHandler.accumulatedDelta = Math.min(threshold, historyDragHandler.accumulatedDelta + delta)
            }

            onActiveChanged: {
                if (!active) {
                    if (historyDragHandler.accumulatedDelta >= threshold) {
                        if (MainCtx.playerView)
                            MainCtx.playerView = false
                        else if (MainCtx.minimalView)
                            MainCtx.minimalView = false
                        else
                            History.previous()
                    }

                    historyDragHandler.accumulatedDelta = 0.0
                    accumulatedDelta = 0.0
                }
            }
        }

        // Going back indicator:
        Rectangle {
            id: goingBackIndicator

            z: 100

            anchors.verticalCenter: parent.verticalCenter

            visible: (historyDragHandler.accumulatedDelta > 0.0)

            scale: Math.min(Math.max(historyDragHandler.accumulatedDelta / historyDragHandler.threshold, 0.2), 1.0)

            readonly property real margin: VLCStyle.dp(128, VLCStyle.scale)

            x: (historyDragHandler.accumulatedDelta / historyDragHandler.threshold * margin)

            implicitWidth: implicitHeight
            implicitHeight: backArrowText.implicitHeight + VLCStyle.margin_small
            radius: (width / 2)

            border.width: 1
            border.color: theme.accent
            border.pixelAligned: (radius < Number.EPSILON)

            color: (historyDragHandler.accumulatedDelta >= historyDragHandler.threshold) ? theme.accent
                                                                                         : theme.bg.primary

            Behavior on color {
                ColorAnimation {
                    duration: VLCStyle.duration_short
                }
            }

            Widgets.IconLabel {
                id: backArrowText

                anchors.centerIn: parent

                text: VLCIcons.back

                font.pixelSize: VLCStyle.fontSize_xxxlarge * 1.2

                color: (historyDragHandler.accumulatedDelta >= historyDragHandler.threshold) ? theme.bg.primary
                                                                                             : theme.accent
            }

            Widgets.RoundedRectangleShadow {
                opacity: (historyDragHandler.accumulatedDelta >= historyDragHandler.threshold) ? 1.0
                                                                                               : 0.0

                color: theme.accent

                blurRadius: VLCStyle.dp(8, VLCStyle.scale)

                compensationFactor: 3.0

                visible: (opacity > 0.0)

                Behavior on opacity {
                    NumberAnimation {
                        duration: VLCStyle.duration_short
                    }
                }
            }
        }

        ColorContext {
            id: theme
            palette: VLCStyle.palette
            colorSet: ColorContext.View
        }

        Widgets.ToolTipExt {
            id: attachedToolTip

            parent: null
            z: 99
            colorContext.palette: parent && parent.colorContext ? parent.colorContext.palette
                                                                : VLCStyle.palette

            Component.onCompleted: {
                MainCtx.setAttachedToolTip(this)
            }
        }

        Widgets.PointingTooltip {
            parent: null
            z: 99

            colorContext.palette: parent && parent.colorContext ? parent.colorContext.palette
                                                                : VLCStyle.palette

            Widgets.PointingToolTipAttached.instance: this

            Component.onDestruction: {
                console.assert(Widgets.PointingToolTipAttached.instance === this)
                Widgets.PointingToolTipAttached.instance = null
            }
        }

        Loader {
            id: playlistWindowLoader
            asynchronous: true
            active: !MainCtx.playqueuePanel.docked
            source: "qrc:///qt/qml/VLC/Playlist/PlaylistDetachedWindow.qml"
        }

        Connections {
            target: Player
            function onPlayingStateChanged() {
                if (Player.playingState === Player.PLAYING_STATE_STOPPED) {
                    MainCtx.playerView = false
                }
            }
        }

        DropArea {
            id: dropArea
            readonly property bool chooseFolderAction: MainCtx.mediaLibraryAvailable
                                                       && MainCtx.playerAids.folderDropChooser !== false
            anchors.fill: parent
            z: -1

            onEntered: (drag) => {
                // Do not handle internal drag here:
                if (!drag.source) {
                    // Foreign drag, check if valid:
                    if (drag.hasUrls || drag.hasText) {
                        drag.accepted = true
                        return
                    }
                }

                drag.accepted = false
            }

            onDropped: (drop) => {
                let urls = []
                if (drop.hasUrls) {

                    for (let i = 0; i < drop.urls.length; i++)
                        urls.push(drop.urls[i])

                } else if (drop.hasText) {
                    /* Browsers give content as text if you dnd the addressbar,
                       so check if mimedata has valid url in text and use it
                       if we didn't get any normal Urls()*/

                    if (drop.text.includes("\n")) {
                        const normalizedLineEndingsDropText = drop.text.replace("\r\n", "\n")
                        urls.push(...normalizedLineEndingsDropText.split("\n"))
                    } else {
                        urls.push(drop.text)
                    }
                }

                if (urls.length > 0) {
                    // Every explicit drop supersedes autoplay, not earlier ordinary
                    // appends whose classifications are still pending.
                    const request = MediaFolders.beginDrop()
                    /* D&D of a subtitles file, add it on the fly */
                    if (Player.isStarted && urls.length == 1) {
                        if (Player.associateSubtitleFile(urls[0])) {
                            MediaFolders.finishDrop(request, [])
                            drop.accept()
                            return
                        }
                    }

                    // Terrikon: folders can go to the media library instead.
                    // Looking at them is done off the window's thread
                    // (MediaFolders.dropClassified), so a drive that does not
                    // answer cannot freeze it
                    drop.accept()
                    if (dropArea.chooseFolderAction)
                        MediaFolders.classifyDrop(urls, request)
                    else
                        MediaFolders.finishDrop(request, urls)
                }
            }

            Connections {
                target: MediaFolders
                function onDropClassified(request, urls, folders) {
                    const isDir = new Set(folders.map(String))
                    const ordinary = urls.filter(u => !isDir.has(String(u)))
                    // Older drops keep their ordinary files, but only the
                    // newest drop may ask what to do with folders.
                    if (!MediaFolders.isCurrentDrop(request)) {
                        MediaFolders.finishDrop(request, dropArea.chooseFolderAction ? ordinary : urls,
                                                dropArea.chooseFolderAction && folders.length > 0)
                        return
                    }
                    if (!dropArea.chooseFolderAction || folders.length === 0 || !dropFolders.item) {
                        MediaFolders.finishDrop(request, urls)
                        return
                    }
                    // The menu runs its own loop: not inside the signal
                    Qt.callLater(() => {
                        if (!MediaFolders.isCurrentDrop(request)) {
                            MediaFolders.finishDrop(request, dropArea.chooseFolderAction ? ordinary : urls,
                                                    dropArea.chooseFolderAction && folders.length > 0)
                            return
                        }
                        if (!dropArea.chooseFolderAction || !dropFolders.item) {
                            MediaFolders.finishDrop(request, urls)
                            return
                        }
                        const action = MediaFolders.askDropAction()
                        if (action === -2) {
                            MediaFolders.finishDrop(request, ordinary, folders.length > 0)
                            return
                        }
                        // The preference governs showing the chooser, not a
                        // decision the user has already made in it.
                        const library = dropFolders.item ? MainCtx.mediaLibrary : null
                        if (action === 1 && library)
                            folders.forEach(u => library.lookUpFolder(u, true))
                        MediaFolders.finishDrop(request, action === 0 ? urls
                            : action === 1 ? ordinary : [], action === 1 && !library && folders.length > 0)
                    })
                }
            }

            Connections {
                target: MainCtx.mediaLibraryAvailable ? MainCtx.mediaLibrary : null
                function onFolderLookedUp(url, found, id, title, addIfMissing) {
                    if (found)
                        History.push(["video", "all", "folder"], { parentId: id, title: title })
                    else if (addIfMissing && dropFolders.item)
                        dropFolders.item.add(url)
                }
            }

            // Where dropped folders are added, when there is a media library
            Loader {
                id: dropFolders
                active: MainCtx.mediaLibraryAvailable
                sourceComponent: MLFoldersModel { ctx: MainCtx }
            }
        }

        // The loaded player can switch back to Home upon a read error.
        // Reserve space outside the native HWND and either loaded view.
        NativeVideoErrorStrip {
            id: nativeVideoError
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            visible: MainCtx.nativeVideoChild && DialogErrorModel.repeatedMessageCount > 0

            color: Qt.rgba(theme.bg.primary.r, theme.bg.primary.g, theme.bg.primary.b, 1)
            foregroundColor: theme.fg.primary
            fontPixelSize: VLCStyle.fontSize_normal
            padding: VLCStyle.margin_small
            message: (DialogErrorModel.repeatedMessageCount > 1
                      ? "[" + DialogErrorModel.repeatedMessageCount + "] " : "")
                     + (DialogErrorModel.notificationMessage || DialogErrorModel.notificationText)
            onDetailsRequested: {
                DialogErrorModel.resetRepeatedMessageCount()
                DialogsProvider.messagesDialog(1)
            }
            onDismissRequested: DialogErrorModel.resetRepeatedMessageCount()
        }

        // Export jobs belong to the GUI session, not to a loaded player view.
        // Reserve space even over a native Win7 video child.
        Rectangle {
            id: clipExportStatus
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: nativeVideoError.top
            height: visible ? clipExportRow.implicitHeight + 2 * VLCStyle.margin_small : 0
            visible: ClipExporter.running || resultPath !== "" || error !== ""
            color: Qt.rgba(theme.bg.primary.r, theme.bg.primary.g, theme.bg.primary.b, 1)

            property string resultPath: ""
            property string error: ""
            property bool copied: false
            property string note: ""
            property var origin: null
            property real overLimit: 0
            readonly property int successDuration: 8000
            property double successUntil: 0
            property int successRemaining: 0

            // A hidden/minimized main window (including PiP) cannot keep
            // the result paused merely because the last pointer was inside.
            readonly property bool pauseSuccess: visible && clipStatusHover.hovered
                && Window.window !== null && Window.window.visible
                && Window.window.visibility !== Window.Minimized

            function clear() {
                clipSuccessTimer.stop()
                clipSuccessTimer.interval = successDuration
                successRemaining = 0
                successUntil = 0
                resultPath = ""
                error = ""
                note = ""
                origin = null
                overLimit = 0
                copied = false
            }

            function expireIfDue() {
                if (successUntil > 0 && Date.now() >= successUntil
                        && !ClipExporter.running && error === "")
                    clear()
            }

            function updateSuccessTimer() {
                expireIfDue()
                if (pauseSuccess) {
                    if (successUntil > 0) {
                        successRemaining = Math.max(0, successUntil - Date.now())
                        successUntil = 0
                        clipSuccessTimer.stop()
                        if (successRemaining === 0)
                            clear()
                    }
                } else if (successUntil === 0 && successRemaining > 0) {
                    successUntil = Date.now() + successRemaining
                    clipSuccessTimer.interval = successRemaining
                    successRemaining = 0
                    clipSuccessTimer.restart()
                }
            }

            HoverHandler {
                id: clipStatusHover
            }

            onPauseSuccessChanged: updateSuccessTimer()

            // QML timers share the animation driver, which may be suspended
            // while a window is hidden/minimized. Never show an expired
            // success again when returning from PiP or restoring the window.
            onVisibleChanged: expireIfDue()
            Connections {
                target: clipExportStatus.Window.window
                function onVisibilityChanged() { clipExportStatus.expireIfDue() }
            }

            // This is session-owned, not a loaded player view. A successful
            // result must expire even when the main window is hidden for PiP.
            Timer {
                id: clipSuccessTimer
                interval: clipExportStatus.successDuration
                repeat: false
                onTriggered: {
                    clipExportStatus.expireIfDue()
                    // If the animation clock fired slightly before the
                    // wall-clock deadline, keep the remaining budget.
                    if (clipExportStatus.successUntil > 0) {
                        interval = Math.max(1, clipExportStatus.successUntil - Date.now())
                        restart()
                    }
                }
            }

            Connections {
                target: ClipExporter
                function onRunningChanged() {
                    if (ClipExporter.running) {
                        clipExportStatus.clear()
                        clipExportStatus.origin = ClipExporter.jobOrigin()
                    }
                }
                function onSaveAsFailed(error, origin) {
                    clipExportStatus.clear()
                    clipExportStatus.error = error
                    clipExportStatus.origin = origin
                }
                function onFinished(ok, output, error, origin) {
                    // A completion slot can start the next export. Do not
                    // replace its active progress with an obsolete result.
                    if (ClipExporter.running)
                        return
                    clipExportStatus.clear()
                    clipExportStatus.origin = origin
                    clipExportStatus.resultPath = ok ? output : ""
                    clipExportStatus.error = ok ? "" : error
                    clipExportStatus.copied = ok && ClipExporter.copied
                    clipExportStatus.note = ok ? ClipExporter.note : ""
                    clipExportStatus.overLimit = ok ? ClipExporter.overLimitBytes : 0
                    // An over-limit file is a warning, just like an
                    // error. Keep its actions until the user dismisses it
                    // or starts another export.
                    if (ok && output !== "" && clipExportStatus.overLimit <= 0) {
                        clipExportStatus.successRemaining = clipExportStatus.successDuration
                        clipExportStatus.updateSuccessTimer()
                    }
                }
            }

            ColumnLayout {
                id: clipExportRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: VLCStyle.margin_small
                spacing: VLCStyle.margin_xxsmall

                Text {
                    Layout.fillWidth: true
                    visible: text !== ""
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                    text: {
                        const origin = clipExportStatus.origin
                        if (!origin || !origin.name)
                            return ""
                        if (origin.start === undefined)
                            return origin.name
                        // Insert the filename after the range placeholders.
                        return qsTr("%3 (%1–%2)").arg(ClipSelection.formatTime(origin.start))
                            .arg(ClipSelection.formatTime(origin.end)).arg(origin.name)
                    }
                    color: theme.fg.secondary
                    font.pixelSize: VLCStyle.fontSize_small
                }

                RowLayout {
                    Layout.fillWidth: true

                    Text {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: clipExportStatus.error !== "" ? theme.fg.negative : theme.fg.primary
                        font.pixelSize: VLCStyle.fontSize_normal
                        text: {
                            if (ClipExporter.running)
                                return qsTr("Making a clip") + " · " + qsTr("%1%").arg(Math.floor(ClipExporter.progress * 100))
                            if (clipExportStatus.error !== "")
                                return clipExportStatus.error
                            if (clipExportStatus.overLimit > 0) {
                                const mb = clipExportStatus.overLimit / (1024 * 1024)
                                return qsTr("Came out at %1, over the limit; the file is kept.")
                                    .arg(qsTr("%1 MB").arg(mb < 10 ? mb.toFixed(1) : Math.round(mb)))
                            }
                            if (clipExportStatus.copied)
                                return qsTr("Copied. Paste it into a chat or a folder.")
                            return qsTr("Saved to %1").arg(clipExportStatus.resultPath)
                        }
                    }

                    Widgets.ButtonExt {
                        visible: ClipExporter.running
                        text: qsTr("Cancel")
                        onClicked: ClipExporter.cancel()
                    }
                    Widgets.TextToolButton {
                        visible: !ClipExporter.running && clipExportStatus.resultPath !== "" && !clipExportStatus.copied
                        text: qsTr("Show in folder")
                        onClicked: ClipExporter.reveal(clipExportStatus.resultPath)
                    }
                    Widgets.TextToolButton {
                        visible: !ClipExporter.running
                        text: qsTr("Dismiss")
                        onClicked: clipExportStatus.clear()
                    }
                }

                Text {
                    Layout.fillWidth: true
                    visible: !ClipExporter.running && text !== ""
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    text: clipExportStatus.note
                    color: theme.fg.secondary
                    font.pixelSize: VLCStyle.fontSize_small
                }
            }
        }

        // Keep the notice outside the loaded view, including its native
        // video rectangle on Windows 7 without desktop composition.
        CompatibilityNoticeStrip {
            id: compatibilityNotice

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: clipExportStatus.top
            backgroundColor: theme.bg.primary
            foregroundColor: theme.fg.primary
            dividerColor: theme.accent
            padding: VLCStyle.margin_small
            fontPixelSize: VLCStyle.fontSize_normal

            presentationEnabled: !DialogsProvider.prefsDialogVisible
            onNoticeRequested: {
                const notice = MainCtx.nextCompatibilityNotice()
                if (notice.message)
                    present(notice.ids, notice.message, notice.token)
            }
            onFrameRequested: (window, token) => MainCtx.waitForCompatibilityNoticeFrame(window, token)
            onNoticeShown: (noticeIds, token, duration) => MainCtx.markCompatibilityNoticeShown(noticeIds, token, duration)
            onNoticeDismissed: (noticeIds, reason) => MainCtx.logCompatibilityNoticeDismissed(noticeIds, reason)
            onDetailsRequested: DialogsProvider.compatibilityPreferences()

            Connections {
                target: MainCtx
                function onCompatibilityChanged() { compatibilityNotice.rulesChanged() }
                function onCompatibilityNoticeFrame(token) { compatibilityNotice.confirmFrame(token) }
                function onCompatibilityNoticeTimeout(token) { compatibilityNotice.expire(token) }
            }
        }

        Rectangle {
            id: automaticUpdateNotice
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: compatibilityNotice.top
            // Do not take video space or acknowledge the pending banner
            // while the actual interface window is fullscreen.
            visible: MainCtx.automaticUpdateNotice && !DialogsProvider.prefsDialogVisible
                     && MainCtx.intfMainWindow
                     && MainCtx.intfMainWindow.visibility !== Window.FullScreen
            height: visible ? updateNoticeRow.implicitHeight + 2 * VLCStyle.margin_small : 0
            color: theme.bg.primary

            property bool saveFailed: false

            // A first-run banner is only acknowledged once a frame of the
            // visible interface has actually been submitted.
            function requestFrame() {
                if (visible)
                    MainCtx.waitForAutomaticUpdateNoticeFrame(automaticUpdateNotice)
            }

            Component.onCompleted: requestFrame()
            onVisibleChanged: requestFrame()
            Window.onWindowChanged: requestFrame()
            Connections {
                target: automaticUpdateNotice.Window.window
                function onVisibleChanged() { automaticUpdateNotice.requestFrame() }
            }

            RowLayout {
                id: updateNoticeRow
                anchors.fill: parent
                anchors.margins: VLCStyle.margin_small
                Text {
                    Layout.fillWidth: true
                    text: automaticUpdateNotice.saveFailed
                          ? qsTr("Could not save the update preference. Try again.")
                          : qsTr("Automatic update checks are on. The first automatic check will be on a later launch.")
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: theme.fg.primary
                    font.pixelSize: VLCStyle.fontSize_normal
                }
                Widgets.ButtonExt {
                    text: qsTr("Turn off")
                    onClicked: automaticUpdateNotice.saveFailed = !MainCtx.dismissAutomaticUpdateNotice(true)
                }
                Widgets.TextToolButton {
                    text: qsTr("Dismiss")
                    onClicked: MainCtx.dismissAutomaticUpdateNotice(false)
                }
            }
        }

        Loader {
            id: viewLoader

            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: automaticUpdateNotice.top

            focus: true
            // If there is depth buffer, clipping is not necessary:
            clip: _extendedFrameVisible && !effect.hasDepthBuffer

            source: {
                // priority applies accross modes
                // minimal > player > medialib
                // MEDIALIB_MODE flag should always be set

                switch (MainCtx.effectiveMainInterfaceMode) {
                case MainCtx.MAININTERFACE_MODE_MINIMAL:
                    return "qrc:///qt/qml/VLC/Player/MinimalView.qml"
                case  MainCtx.MAININTERFACE_MODE_PLAYER:
                    return "qrc:///qt/qml/VLC/Player/PlayerView.qml"
                default:
                    console.error("unexpected interface mode", MainCtx.effectiveMainInterfaceMode)
                case MainCtx.MAININTERFACE_MODE_MAINDISPLAY:
                    return "qrc:///qt/qml/VLC/MainInterface/MainDisplay.qml"
                }
            }
        }

        // Keep the core dialog host alive while the content view changes.
        Dialogs {
            z: 10
            bgContent: viewLoader.item
            compactMode: CompactPlayer.active
            anchors {
                left: viewLoader.left
                right: viewLoader.right
                bottom: viewLoader.bottom
                bottomMargin: viewLoader.item?.dialogBottomInset ?? 0
            }
        }

        Loader {
            asynchronous: true
            source: "qrc:///qt/qml/VLC/Menus/GlobalShortcuts.qml"
        }

        // Terrikon: the mini window of the visualizer, over all the others
        // Also while the player is minimized or put away, for music
        // Closed with its cross: until the player is back, or another song
        Connections {
            target: MainCtx.intfMainWindow
            function onActiveChanged() {
                if (MainCtx.intfMainWindow.active) {
                    Visualizer.miniDismissed = false
                    Visualizer.miniAsked = false
                }
            }
        }

        // Music and video each keep their own visualization
        Binding {
            target: Visualizer
            property: "forVideo"
            value: Player.videoTracks.count > 0
        }
        Connections {
            target: Player
            function onInputChanged() { Visualizer.miniDismissed = false }
        }

        // Shown when the player is not in sight: minimized, hidden, or
        // another window in front (Alt+Tab); hidden again when the player
        // comes back with the music on screen. "Over the others" keeps it
        // while browsing the library too.
        Loader {
            active: {
                if (Player.playingState === Player.PLAYING_STATE_STOPPED
                    || Player.videoTracks.count > 0 || Visualizer.miniDismissed)
                    return false
                const window = MainCtx.intfMainWindow
                const away = window.visibility === Window.Minimized
                             || window.visibility === Window.Hidden || !window.active
                if (away)
                    return MainCtx.pipOnMinimizeMusic || Visualizer.miniWindow || Visualizer.miniAsked
                return Visualizer.miniWindow && !MainCtx.playerView
            }
            source: "qrc:///qt/qml/VLC/Player/MiniVisualizer.qml"
        }

        Loader {
            active: {
                const windowVisibility = MainCtx.intfMainWindow.visibility
                return MainCtx.clientSideDecoration && !MainCtx.platformHandlesResizeWithCSD()
                        && (windowVisibility !== Window.Maximized)
                        && (windowVisibility !== Window.FullScreen)

            }
            Component.onCompleted: {
                setSource(
                    "qrc:///qt/qml/VLC/Widgets/CSDMouseStealer.qml", {
                        target: g_mainInterface,
                        anchorInside: Qt.binding(() => !_extendedFrameVisible)
                    })
            }
        }
    }

    //draw the window drop shadow ourselve when the windowing system doesn't
    //provide them but support extended frame
    Widgets.RoundedRectangleShadow {
        id: effect
        parent: g_mainInterface
        hollow: (z >= 0) || (Window.window && (Window.window.color.a < 1.0)) // the interface may be translucent if the window has backdrop blur
        // No need for blending, even if this is above everything (when there is depth buffer). This item does not need to be blended in the scene
        // graph. The system compositor is still going to respect the transparency when compositing the window. By disabling blending, this is treated
        // as opaque in the scene graph by the renderer, which makes it possible to not use a clip node for the content due to depth test (since
        // this item is quasi-opaque, the content pixels obscured by the shadow pixels are not painted), and at the same time not spend effort on
        // blending. Note that this optimization relies on hollow mode that discards the inner pixels, so the actual content area is still painted.
        blending: false
        visible: _extendedFrameVisible && !MainCtx.platformHandlesShadowsWithCSD()
        color: Qt.rgba(0.0, 0.0, 0.0, 0.5) // sg opacity < 1.0 force enables blending, so we adjust the color instead

        // If there is depth buffer, we enable hollow mode. The inner area is discarded, so we can do this:
        z: hasDepthBuffer ? 99 : -1

        readonly property bool hasDepthBuffer: (Window.window && MainCtx.windowHasDepthBuffer(Window.window))

        // Blur radius can not be greater than (margin / compensationFactor), as in that case it would need bigger
        // size than the window to compensate. If you want bigger blur radius, either decrease the compensation
        // factor which can lead to visible clipping, or increase the window extended margin:
        blurRadius: (MainCtx.windowExtendedMargin / effect.compensationFactor)

        compensationFactor: MainCtx.intfMainWindow.active ? (implicitCompensationFactor)
                                                          : (implicitCompensationFactor * 2)

        Behavior on compensationFactor {
            // FIXME: Use UniformAnimator instead
            NumberAnimation {
                duration: VLCStyle.duration_veryShort
            }
        }
    }
}
