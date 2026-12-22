// SPDX-License-Identifier: GPL-2.0-or-later
import QtQml
import VLC.MainInterface

QtObject {
    id: blocker

    required property QtObject popup

    property Connections lifecycle: Connections {
        target: blocker.popup

        function onAboutToShow() {
            if (MainCtx)
                MainCtx.setNativeVideoBlocked(blocker, true)
        }

        function onClosed() {
            if (MainCtx)
                MainCtx.setNativeVideoBlocked(blocker, false)
        }
    }
}
