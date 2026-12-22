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
import VLC.MainInterface
import QtQuick.Layouts
import QtQuick.Templates as T

import VLC.Player
import VLC.Style
import VLC.Util
import VLC.Widgets as Widgets
import VLC.Terrikon

// Clip mode card, above the seek bar on the left. The range is edited on
// the seek bar and plays in a loop; this card sets what the clip contains
// and saves or copies it.
FocusScope {
    id: root

    // Original copies intact GOPs and encodes frames at the cuts as needed.
    // Re-encode also lets the user choose a codec or fit a file size.
    property bool reencode: false
    property bool nativeCropControls: false
    // Original on video that cannot be cut exactly (not H.264): re-encode
    // the clip instead of starting it at a keyframe
    property bool reencodeInexact: false
    property string codec: "h264"
    property bool fitSize: false
    property int targetMB: 25 // user choice; a shorter range must not replace it
    readonly property int _effectiveTargetMB: Math.min(targetMB, _originalMB)
    readonly property string _preset: !reencode ? "copy" : (fitSize ? "size" : "quality")

    // The clip's audio: starts as the player plays it, then edited here
    // without touching playback. [{ index, title, enabled, volume }]
    property var tracks: []
    // The boost past 100%, as the player plays it: the clip sounds as heard
    property real boost: 1
    property bool mix: true
    readonly property int _includedTracks: tracks.filter(t => t.enabled).length

    readonly property bool _running: exporter.running
    property string _resultPath: ""
    property bool _resultCopied: false
    property string _error: ""

    implicitWidth: Math.min(VLCStyle.dp(560, VLCStyle.scale), parent ? parent.width : 0)
    implicitHeight: column.implicitHeight + 2 * VLCStyle.margin_normal

    visible: ClipSelection.active

    readonly property ColorContext colorContext: ColorContext {
        id: theme
        colorSet: ColorContext.Window
    }

    function _currentSeconds() {
        return Player.position * ClipSelection.mediaLength
    }

    function _setTrack(i, key, value) {
        const copy = tracks.slice()
        copy[i] = Object.assign({}, copy[i])
        copy[i][key] = value
        tracks = copy
    }

    function _params(extra) {
        const p = {
            input: Player.url.toString(),
            start: ClipSelection.start,
            end: ClipSelection.end,
            mediaLength: ClipSelection.mediaLength,
            tracks: tracks.map(t => ({ index: t.index, enabled: t.enabled, volume: t.volume })),
            boost: boost,
            merge: mix && _includedTracks > 1,
            preset: _preset,
            reencodeInexact: reencodeInexact,
            codec: codec,
            vertical: ClipSelection.vertical,
            cropX: ClipSelection.cropX,
            cropY: ClipSelection.cropY,
            cropZoom: ClipSelection.cropZoom
        }
        if (_preset === "size")
            p.targetBytes = _effectiveTargetMB * 1024 * 1024
        for (const key in extra)
            p[key] = extra[key]
        return p
    }

    function _formatSize(bytes) {
        if (bytes <= 0)
            return ""
        const mb = bytes / (1024 * 1024)
        return mb < 10 ? qsTr("%1 MB").arg(mb.toFixed(1)) : qsTr("%1 MB").arg(Math.round(mb))
    }

    function _start(params) {
        if (_running || exporter.saveAsPending)
            return
        _resultPath = ""
        _error = ""
        _resultCopied = !!params.copyToClipboard && !!params.temporary
        // a refusal reports its reason through finished(), keep that one
        if (!exporter.start(params) && _error === "")
            _error = qsTr("Could not start making the clip.")
    }

    function save() {
        _start(_params({}))
    }

    function saveAs() {
        if (!_running && !exporter.saveAsPending) {
            _error = ""
            exporter.requestSaveAs(_params({}))
        }
    }

    function copy() {
        _start(_params({ temporary: true, copyToClipboard: true }))
    }

    // The size is measured again once the settings stop changing: the
    // packets of the file are summed when copying, a few pieces are
    // encoded when re-encoding
    readonly property var _measureKey: JSON.stringify(_params({}))
    on_MeasureKeyChanged: {
        exporter?.cancelSaveAs()
        measureTimer.restart()
    }
    onVisibleChanged: {
        if (!visible)
            exporter?.cancelSaveAs()
    }
    Component.onCompleted: measureTimer.restart()

    Timer {
        id: measureTimer
        interval: 500
        onTriggered: {
            if (!root._running)
                exporter.measure(root._params({}))
        }
    }

    // Bound the active limit by the size of the unmodified range.
    readonly property int _originalMB: {
        void exporter.sourceRevision
        const bytes = exporter.estimateBytes(_params({ preset: "copy", vertical: false }))
        return bytes > 0 ? Math.max(1, Math.ceil(bytes / (1024 * 1024))) : 4000
    }

    ClipExporter {
        id: exporter

        onSaveAsAccepted: (params) => root._start(params)
        onSaveAsFailed: (error) => { root._error = error }

        onFinished: (ok, output, error) => {
            root._resultPath = ok ? output : ""
            root._error = ok ? "" : error
        }
    }

    Connections {
        target: ClipSelection

        function onActiveChanged() {
            if (!ClipSelection.active) {
                exporter.cancelSaveAs()
                return
            }
            root.tracks = Player.audioTracks.trackStates()
            root.boost = Math.max(1, Player.volume)
            root._resultPath = ""
            root._error = ""
            // Show the range from its start; it then plays in a loop
            if (ClipSelection.mediaLength > 0)
                Player.position = ClipSelection.start / ClipSelection.mediaLength
        }

        function onRangeChanged() {
            root._resultPath = ""
            root._error = ""
        }
    }

    // Loop the range: past its end, back to its start. A seek far beyond the
    // end (on purpose, on the seek bar) is left alone.
    Connections {
        target: Player
        enabled: ClipSelection.active && !root._running

        function onInputChanged() { exporter.cancelSaveAs() }

        function onPositionChanged() {
            const now = root._currentSeconds()
            if (now >= ClipSelection.end && now < ClipSelection.end + 1.5)
                Player.position = ClipSelection.start / ClipSelection.mediaLength
        }
    }

    Connections {
        target: TerrikonActions
        function onClipExportRequested() {
            if (!root._running)
                root.save()
        }
    }

    // A thin underline marks the chosen one, as in the subtitle style page
    component Choice: Widgets.TextToolButton {
        id: choice

        property bool current: false

        font.bold: current
        focusPolicy: Qt.StrongFocus
        Accessible.role: Accessible.RadioButton
        Accessible.checkable: true
        Accessible.checked: current

        Rectangle {
            visible: choice.current
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.leftMargin: choice.leftPadding
            anchors.rightMargin: choice.rightPadding
            height: VLCStyle.dp(2, VLCStyle.scale)
            radius: height / 2
            color: "white"
        }
    }

    PlayerSurface {
        anchors.fill: parent
        tokens: VLCStyle.playerSurfaces
        role: PlayerSurface.EditingSheet
        sheetBase: theme.bg.primary
    }

    ColumnLayout {
        id: column

        anchors.fill: parent
        anchors.margins: VLCStyle.margin_normal

        spacing: VLCStyle.margin_small

        // Title, range, close
        RowLayout {
            Layout.fillWidth: true
            spacing: VLCStyle.margin_small

            Text {
                text: qsTr("Clip")
                color: theme.fg.primary
                font.pixelSize: VLCStyle.fontSize_large
                font.weight: Font.DemiBold
            }

            Text {
                Layout.fillWidth: true
                text: qsTr("%1 – %2 · %3 s")
                        .arg(ClipSelection.formatTime(ClipSelection.start))
                        .arg(ClipSelection.formatTime(ClipSelection.end))
                        .arg(ClipSelection.duration.toFixed(1))
                color: theme.fg.secondary
                font.pixelSize: VLCStyle.fontSize_normal
            }

            Widgets.IconToolButton {
                text: VLCIcons.close
                description: qsTr("Close clip mode") + TerrikonActions.hint("clip-toggle")
                enabled: !root._running
                onClicked: ClipSelection.close()
            }
        }

        // Audio: which tracks go in, how loud, mixed or not
        Text {
            visible: root.tracks.length > 0
            text: qsTr("Audio")
            color: theme.fg.secondary
            font.pixelSize: VLCStyle.fontSize_small
        }

        Repeater {
            model: root.tracks

            RowLayout {
                required property var modelData
                required property int index

                Layout.fillWidth: true
                spacing: VLCStyle.margin_small

                Widgets.CheckBoxExt {
                    Layout.preferredWidth: VLCStyle.dp(170, VLCStyle.scale)
                    text: modelData.title
                    checked: modelData.enabled
                    enabled: !root._running
                    onClicked: root._setTrack(index, "enabled", checked)
                }

                Widgets.SliderExt {
                    Accessible.name: qsTr("Volume: %1").arg(modelData.title)
                    Layout.fillWidth: true
                    from: 0
                    to: 2
                    stepSize: 0.05
                    value: modelData.volume
                    enabled: modelData.enabled && !root._running
                    onMoved: root._setTrack(index, "volume", value)
                }

                Text {
                    Layout.preferredWidth: VLCStyle.dp(44, VLCStyle.scale)
                    horizontalAlignment: Text.AlignRight
                    text: Math.round(modelData.volume * 100) + "%"
                    color: theme.fg.secondary
                    font.pixelSize: VLCStyle.fontSize_small
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: root._includedTracks > 0
            spacing: VLCStyle.margin_small

            Text {
                Layout.preferredWidth: VLCStyle.dp(170, VLCStyle.scale)
                text: qsTr("Boost")
                color: theme.fg.primary
                font.pixelSize: VLCStyle.fontSize_normal
            }

            Widgets.SliderExt {
                Accessible.name: qsTr("Boost")
                Layout.fillWidth: true
                from: 1
                to: 2
                stepSize: 0.05
                value: root.boost
                enabled: !root._running
                onMoved: root.boost = value
            }

            Text {
                Layout.preferredWidth: VLCStyle.dp(44, VLCStyle.scale)
                horizontalAlignment: Text.AlignRight
                text: Math.round(root.boost * 100) + "%"
                color: root.boost > 1 ? theme.fg.negative : theme.fg.secondary
                font.pixelSize: VLCStyle.fontSize_small
            }
        }

        Widgets.CheckBoxExt {
            visible: root._includedTracks > 1
            text: qsTr("Mix into one track")
            checked: root.mix
            enabled: !root._running
            onClicked: root.mix = checked
        }

        // Format and shape
        RowLayout {
            Layout.fillWidth: true
            spacing: VLCStyle.margin_xxsmall

            Choice {
                text: qsTr("Original")
                Accessible.description: qsTr("Frame-accurate H.264 cut. Encodes only where needed.")
                current: !root.reencode
                enabled: !root._running
                onClicked: root.reencode = false
            }
            Choice {
                text: qsTr("Re-encode")
                current: root.reencode
                enabled: !root._running
                onClicked: root.reencode = true
            }

            Item { Layout.fillWidth: true }

            Widgets.CheckBoxExt {
                text: qsTr("Vertical 9:16")
                checked: ClipSelection.vertical
                enabled: !root._running
                onClicked: ClipSelection.vertical = checked
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: root.nativeCropControls && ClipSelection.vertical
            enabled: !root._running

            Text {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("The crop preview needs desktop composition. You can still adjust the exported crop here.")
                color: theme.fg.secondary
                font.pixelSize: VLCStyle.fontSize_small
            }

            RowLayout {
                Layout.fillWidth: true

                Repeater {
                    model: [qsTr("Horizontal"), qsTr("Vertical"), qsTr("Zoom")]

                    ColumnLayout {
                        id: cropControl
                        required property int index
                        required property string modelData
                        Layout.fillWidth: true

                        Text {
                            text: cropControl.modelData
                            color: theme.fg.primary
                            font.pixelSize: VLCStyle.fontSize_small
                        }

                        Widgets.SliderExt {
                            Accessible.name: cropControl.modelData
                            Layout.fillWidth: true
                            from: cropControl.index === 2 ? 1 : 0
                            to: cropControl.index === 2 ? 4 : 1
                            stepSize: cropControl.index === 2 ? 0.05 : 0.01
                            value: cropControl.index === 0 ? ClipSelection.cropX
                                   : cropControl.index === 1 ? ClipSelection.cropY : ClipSelection.cropZoom
                            onMoved: {
                                if (cropControl.index === 0)
                                    ClipSelection.cropX = value
                                else if (cropControl.index === 1)
                                    ClipSelection.cropY = value
                                else
                                    ClipSelection.cropZoom = value
                            }
                        }
                    }
                }
            }
        }

        Widgets.CheckBoxExt {
            visible: !root.reencode && !ClipSelection.vertical
            text: qsTr("Re-encode videos that cannot be cut exactly")
            checked: root.reencodeInexact
            enabled: !root._running
            onClicked: root.reencodeInexact = checked
        }

        // Re-encoding: codec, then quality or a file size to fit
        RowLayout {
            Layout.fillWidth: true
            visible: root.reencode
            spacing: VLCStyle.margin_xxsmall

            Repeater {
                model: [ { key: "h264", name: "H.264" }, { key: "hevc", name: "H.265" }, { key: "av1", name: "AV1" } ]

                Choice {
                    required property var modelData
                    // The ffmpeg found may lack an encoder (AV1 in some builds)
                    readonly property bool available: {
                        void exporter.encoderRevision
                        return exporter.canEncode(modelData.key)
                    }
                    text: modelData.name
                    current: root.codec === modelData.key
                    enabled: !root._running && available
                    opacity: available ? 1 : 0.4
                    onClicked: root.codec = modelData.key
                }
            }

            Item { Layout.fillWidth: true }

            Choice {
                text: qsTr("Best quality")
                current: !root.fitSize
                enabled: !root._running
                onClicked: root.fitSize = false
            }
            Choice {
                text: qsTr("Fit in")
                current: root.fitSize
                enabled: !root._running
                onClicked: root.fitSize = true
            }
            // Always shown, so "Fit in" reads as "fit in N MB"; changing
            // the number picks this choice
            Widgets.SpinBoxExt {
                Accessible.name: qsTr("Target size (MB)")
                from: 1
                to: root._originalMB
                value: root._effectiveTargetMB
                editable: true
                enabled: !root._running
                opacity: root.fitSize ? 1 : 0.6
                onValueModified: {
                    root.targetMB = value
                    root.fitSize = true
                }
            }
            Text {
                text: qsTr("MB")
                color: theme.fg.secondary
                font.pixelSize: VLCStyle.fontSize_normal
            }
        }

        // What to do with it, then its size under the buttons
        RowLayout {
            Layout.fillWidth: true
            spacing: VLCStyle.margin_small

            Item { Layout.fillWidth: true }

            Widgets.ButtonExt {
                visible: !root._running
                enabled: !exporter.saveAsPending
                text: qsTr("Copy")
                onClicked: root.copy()
            }
            Widgets.ButtonExt {
                visible: !root._running
                enabled: !exporter.saveAsPending
                text: qsTr("Save as…")
                onClicked: root.saveAs()
            }
            Widgets.ActionButtonPrimary {
                visible: !root._running
                enabled: !exporter.saveAsPending
                text: qsTr("Save") + TerrikonActions.hint("clip-export")
                onClicked: root.save()
            }

            Widgets.ProgressBarExt {
                visible: root._running || exporter.saveAsPending
                indeterminate: exporter.saveAsPending
                background: null   // its own square of the window colour showed on the panel
                Layout.preferredWidth: VLCStyle.dp(160, VLCStyle.scale)
                from: 0
                to: 1
                value: exporter.progress
            }
            // How far, and how long still at the pace so far
            Text {
                visible: root._running
                text: {
                    const percent = qsTr("%1%").arg(Math.floor(exporter.progress * 100))
                    const left = exporter.secondsLeft
                    if (left < 0)
                        return percent
                    const s = Math.ceil(left)
                    const time = Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0")
                    return qsTr("%1, %2 left").arg(percent).arg(time)
                }
                color: theme.fg.secondary
                font.pixelSize: VLCStyle.fontSize_normal
            }
            Widgets.ButtonExt {
                visible: root._running || exporter.saveAsPending
                text: qsTr("Cancel")
                onClicked: {
                    if (exporter.saveAsPending)
                        exporter.cancelSaveAs()
                    else
                        exporter.cancel()
                }
            }
        }

        // The same for all three: copy, save as, save
        Text {
            Layout.alignment: Qt.AlignRight
            visible: !root._running && text !== ""
            text: {
                // The measured size once known; while a few pieces are
                // encoded to find it out, a guess that can be far off
                if (exporter.measuring && exporter.measuredBytes <= 0)
                    return qsTr("Working out the size…")
                void exporter.sourceRevision
                const bytes = exporter.measuredBytes > 0 ? exporter.measuredBytes
                                                         : exporter.estimateBytes(root._params({}))
                const size = root._formatSize(bytes)
                return size === "" ? "" : "≈ " + size
            }
            color: theme.fg.secondary
            font.pixelSize: VLCStyle.fontSize_normal
        }

        // What happened
        RowLayout {
            Layout.fillWidth: true
            visible: !root._running && (root._resultPath !== "" || root._error !== "")
            spacing: VLCStyle.margin_small

            Text {
                Layout.fillWidth: true
                wrapMode: root._error === "" ? Text.NoWrap : Text.Wrap
                elide: root._error === "" ? Text.ElideMiddle : Text.ElideNone
                text: {
                    if (root._error !== "")
                        return root._error
                    if (exporter.overLimitBytes > 0)
                        return qsTr("Came out at %1, over the limit; the file is kept.")
                                   .arg(root._formatSize(exporter.overLimitBytes))
                    if (root._resultCopied)
                        return qsTr("Copied. Paste it into a chat or a folder.")
                    return qsTr("Saved to %1").arg(root._resultPath)
                }
                color: root._error !== "" ? theme.fg.negative : theme.fg.primary
                font.pixelSize: VLCStyle.fontSize_normal
            }

            Widgets.TextToolButton {
                visible: root._resultPath !== "" && !root._resultCopied
                text: qsTr("Show in folder")
                onClicked: exporter.reveal(root._resultPath)
            }
        }

        // Not cut exactly: what was done instead
        Text {
            Layout.fillWidth: true
            visible: !root._running && root._resultPath !== "" && exporter.note !== ""
            wrapMode: Text.Wrap
            text: exporter.note
            color: theme.fg.secondary
            font.pixelSize: VLCStyle.fontSize_small
        }
    }
}
