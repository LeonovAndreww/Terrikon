/* SPDX-License-Identifier: GPL-2.0-or-later */
import QtQuick
import VLC.Player

WheelHandler {
    id: wheel
    target: null
    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad

    property bool unmuteOnIncrease: false
    signal adjusted()

    // One notch is 120 angle units. Accumulate high-resolution deltas
    // instead of turning every touchpad update into a full volume step.
    property int _pendingUnits: 0
    property bool _fromPixels: false

    onWheel: (event) => {
        const fromPixels = event.angleDelta.x === 0 && event.angleDelta.y === 0
        const delta = fromPixels ? event.pixelDelta : event.angleDelta
        if (delta.y === 0 || Math.abs(delta.x) >= Math.abs(delta.y)) {
            event.accepted = false
            return
        }
        if (_fromPixels !== fromPixels) {
            _pendingUnits = 0
            _fromPixels = fromPixels
        }

        // The volume slider's pixel gesture is about one step per 50 px.
        const notch = fromPixels ? 50 : 120
        _pendingUnits += event.inverted ? -delta.y : delta.y
        const steps = Math.trunc(_pendingUnits / notch)
        _pendingUnits -= steps * notch
        if (steps > 0) {
            Player.setVolumeUp(steps)
            if (unmuteOnIncrease && Player.muted)
                Player.muted = false
        }
        else if (steps < 0)
            Player.setVolumeDown(-steps)
        else
            return
        adjusted()
    }
}
