/* SPDX-License-Identifier: GPL-2.0-or-later */
import QtQuick

Timer {
    id: timer
    interval: 400
    property bool allowed: true
    property bool playing: false
    property real currentRate: 1
    property real heldRate: 0
    property double endedAt: 0
    signal holdRequested()
    signal restoreRequested(bool inputChanged)

    function press() {
        if (allowed && playing && heldRate === 0)
            restart()
    }

    function release(inputChanged = false) {
        stop()
        if (heldRate !== 0) {
            endedAt = Date.now()
            restoreRequested(inputChanged)
            heldRate = 0
        }
    }

    onAllowedChanged: if (!allowed) release()
    onPlayingChanged: if (!playing) release()
    Component.onDestruction: release()
    onTriggered: {
        if (!allowed || !playing)
            return
        heldRate = currentRate
        holdRequested()
    }
}
