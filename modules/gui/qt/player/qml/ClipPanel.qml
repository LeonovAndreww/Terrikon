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

    // Original: the video is copied as it is. Re-encoded: with a codec, at
    // its best quality or to fit a file size.
    property bool reencode: false
    property string codec: "h264"
    property bool fitSize: false
    property int targetMB: 25
    readonly property string _preset: !reencode ? "copy" : (fitSize ? "size" : "quality")

    // The clip's audio: starts as the player plays it, then edited here
    // without touching playback. [{ index, title, enabled, volume }]
    property var tracks: []
    // The boost past 100%, as the player plays it: the clip sounds as heard
    property real boost: 1
    property bool mix: true
    readonly property int _includedTracks: tracks.filter(t => t.enabled).length

    readonly property bool _running: exporter.running
    // A job can outlive the selection that started it. Keep its identity
    // with the request, and keep the last outcome with that same job.
    property int _selectionRevision: 0
    property var _job: null
    property var _result: null
    readonly property var _earlierJob: {
        const job = _running ? _job : (_result && _result.job)
        return job && !_belongsToSelection(job) ? job : null
    }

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
            codec: codec,
            vertical: ClipSelection.vertical,
            cropX: ClipSelection.cropX,
            cropY: ClipSelection.cropY,
            cropZoom: ClipSelection.cropZoom
        }
        if (_preset === "size")
            p.targetBytes = targetMB * 1024 * 1024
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

    function _exportParams(extra) {
        const params = _params(extra)
        const leaf = params.input.slice(params.input.lastIndexOf("/") + 1)
        let name = leaf || params.input || qsTr("Unknown source")
        try {
            name = decodeURIComponent(name)
        } catch (error) {
            // A display name can contain an unescaped percent sign.
        }
        params.clipOrigin = {
            revision: _selectionRevision,
            source: params.input,
            name: name,
            start: params.start,
            end: params.end,
            copied: !!params.copyToClipboard && !!params.temporary
        }
        return params
    }

    function _belongsToSelection(job) {
        return ClipSelection.active && job.revision === _selectionRevision
    }

    function _originText(job) {
        // Insert the filename last: a literal "%2" in it is not a placeholder.
        return qsTr("%3 (%1–%2)").arg(ClipSelection.formatTime(job.start))
            .arg(ClipSelection.formatTime(job.end)).arg(job.name)
    }

    function _recordResult(job, ok, output, error) {
        _result = {
            job: job,
            output: ok ? output : "",
            error: ok ? "" : error,
            overLimit: ok ? exporter.overLimitBytes : 0
        }
    }

    function _complete(ok, output, error) {
        const job = _job
        if (!job)
            return
        _job = null
        _recordResult(job, ok, output, error)
    }

    function _start(params) {
        if (_running)
            return
        const exportParams = Object.assign({}, params)
        _job = exportParams.clipOrigin
        _result = null
        // Presentation data must not affect the encoder's measurement key.
        delete exportParams.clipOrigin
        // A synchronous refusal can already complete the request.
        if (!exporter.start(exportParams) && _job)
            _complete(false, "", qsTr("Could not start making the clip."))
    }

    function save() {
        _start(_exportParams({}))
    }

    function saveAs() {
        const params = _exportParams({})
        const path = exporter.askSavePath(exporter.defaultOutput(params))
        if (path !== "") {
            params.output = path
            _start(params)
        }
    }

    function copy() {
        _start(_exportParams({ temporary: true, copyToClipboard: true }))
    }

    // The size is measured again once the settings stop changing: the
    // packets of the file are summed when copying, a few pieces are
    // encoded when re-encoding
    readonly property var _measureKey: JSON.stringify(_params({}))
    on_MeasureKeyChanged: {
        ++_selectionRevision
        measureTimer.restart()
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

    // Size of the clip copied as it is: fitting into more makes no sense,
    // so the limit follows it down
    readonly property int _originalMB: {
        void exporter.sourceRevision
        const bytes = exporter.estimateBytes(_params({ preset: "copy", vertical: false }))
        return bytes > 0 ? Math.max(1, Math.ceil(bytes / (1024 * 1024))) : 4000
    }
    on_OriginalMBChanged: {
        if (targetMB > _originalMB)
            targetMB = _originalMB
    }

    ClipExporter {
        id: exporter

        onFinished: (ok, output, error) => root._complete(ok, output, error)
    }

    Connections {
        target: ClipSelection

        function onActiveChanged() {
            ++root._selectionRevision
            if (!ClipSelection.active)
                return
            root.tracks = Player.audioTracks.trackStates()
            root.boost = Math.max(1, Player.volume)
            // Show the range from its start; it then plays in a loop
            if (ClipSelection.mediaLength > 0)
                Player.position = ClipSelection.start / ClipSelection.mediaLength
        }
    }

    Connections {
        target: Player
        function onInputChanged() { ++root._selectionRevision }
    }

    // Loop the range: past its end, back to its start. A seek far beyond the
    // end (on purpose, on the seek bar) is left alone.
    Connections {
        target: Player
        enabled: ClipSelection.active && !root._running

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
                from: 1
                to: root._originalMB
                value: root.targetMB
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
                text: qsTr("Copy")
                onClicked: root.copy()
            }
            Widgets.ButtonExt {
                visible: !root._running
                text: qsTr("Save as…")
                onClicked: root.saveAs()
            }
            Widgets.ActionButtonPrimary {
                visible: !root._running
                text: qsTr("Save") + TerrikonActions.hint("clip-export")
                onClicked: root.save()
            }

            Widgets.ProgressBarExt {
                visible: root._running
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
                visible: root._running
                text: qsTr("Cancel")
                onClicked: exporter.cancel()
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

        // Earlier work is not the outcome of whatever clip is open now.
        Text {
            Layout.fillWidth: true
            visible: !!root._earlierJob
            text: {
                const job = root._earlierJob
                if (!job)
                    return ""
                const origin = root._originText(job)
                return root._running ? qsTr("Exporting earlier clip: %1").arg(origin)
                                     : qsTr("Earlier clip: %1").arg(origin)
            }
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            color: theme.fg.secondary
            font.pixelSize: VLCStyle.fontSize_normal
            HoverHandler { id: originHover }
            T.ToolTip.visible: visible && originHover.hovered
            T.ToolTip.text: root._earlierJob ? root._earlierJob.source : ""
            Accessible.description: T.ToolTip.text
        }

        RowLayout {
            Layout.fillWidth: true
            visible: !root._running && !!root._result
            spacing: VLCStyle.margin_small

            Text {
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                textFormat: Text.PlainText
                text: {
                    const result = root._result
                    if (!result)
                        return ""
                    if (result.error !== "")
                        return result.error
                    if (result.overLimit > 0)
                        return qsTr("Came out at %1, over the limit; the file is kept.")
                                   .arg(root._formatSize(result.overLimit))
                    if (result.job.copied)
                        return qsTr("Copied. Paste it into a chat or a folder.")
                    return qsTr("Saved to %1").arg(result.output)
                }
                color: root._result && root._result.error !== "" ? theme.fg.negative : theme.fg.primary
                font.pixelSize: VLCStyle.fontSize_normal
            }

            Widgets.TextToolButton {
                visible: !!root._result && root._result.output !== "" && !root._result.job.copied
                text: qsTr("Show in folder")
                onClicked: exporter.reveal(root._result.output)
            }
        }
    }
}
