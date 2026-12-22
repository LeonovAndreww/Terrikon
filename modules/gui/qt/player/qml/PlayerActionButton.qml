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
import QtQuick.Templates as T

// Keep checked state on the caller's model, not on the button. Some actions
// open a dialog and don't change that state until the user accepts.
T.Button {
    id: control

    focusPolicy: Qt.StrongFocus

    Accessible.name: text
    Accessible.onPressAction: {
        if (control.enabled)
            control.clicked()
    }

    // QQuickAbstractButton handles Space; unlike desktop buttons, Return
    // isn't a default activation key. Don't let it reach the VLC hotkeys.
    property bool _returnHeld: false
    onActiveFocusChanged: {
        if (!activeFocus)
            _returnHeld = false
    }

    Keys.onShortcutOverride: (event) => {
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
            event.accepted = true
    }

    Keys.onPressed: (event) => {
        if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter)
            return
        if (!event.isAutoRepeat)
            _returnHeld = true
        event.accepted = true
    }

    Keys.onReleased: (event) => {
        if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter)
            return
        event.accepted = true
        if (!event.isAutoRepeat && _returnHeld) {
            _returnHeld = false
            clicked()
        }
    }
}
