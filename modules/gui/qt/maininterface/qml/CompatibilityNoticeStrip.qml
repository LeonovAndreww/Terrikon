// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls.Basic as Controls
import QtQuick.Layouts
import QtQuick.Window

Rectangle {
    id: root

    property color foregroundColor: "#ffffff"
    property color backgroundColor: "#242424"
    property color dividerColor: "#e87938"
    property int padding: 8
    property int fontPixelSize: 14
    property int displayDuration: 8500
    property bool presentationEnabled: true

    signal noticeRequested()
    signal frameRequested(QtObject window, int token)
    signal noticeShown(var noticeIds, int token, int duration)
    signal noticeDismissed(var noticeIds, string reason)
    signal detailsRequested()

    property var _notice: null
    property bool _shown: false
    property Item _previousFocus: null
    readonly property QtObject _window: Window.window
    readonly property bool _canPresent: presentationEnabled
                                      && width > buttons.implicitWidth + 3 * padding
                                      && Window.window && Window.window.visible
                                      && Window.window.visibility !== Window.Hidden
                                      && Window.window.visibility !== Window.Minimized

    // A regular scene item outside the video, including native child video.
    visible: _notice !== null
    height: visible ? Math.max(label.implicitHeight, buttons.implicitHeight) + 2 * padding : 0
    color: Qt.rgba(backgroundColor.r, backgroundColor.g, backgroundColor.b, 1)

    Rectangle {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 1
        color: root.dividerColor
    }

    Text {
        id: label
        anchors.verticalCenter: parent.verticalCenter
        anchors.left: parent.left
        anchors.right: buttons.left
        anchors.margins: root.padding
        text: root._notice === null ? "" : root._notice.message
        textFormat: Text.PlainText
        color: root.foregroundColor
        font.pixelSize: root.fontPixelSize
        wrapMode: Text.Wrap
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }

    RowLayout {
        id: buttons
        anchors.right: parent.right
        anchors.rightMargin: root.padding
        anchors.verticalCenter: parent.verticalCenter

        Controls.Button {
            id: detailsButton
            text: qsTr("Details")
            Layout.preferredWidth: Math.max(68, implicitContentWidth + leftPadding + rightPadding)
            enabled: root._shown
            focusPolicy: Qt.TabFocus
            onClicked: {
                root._dismiss("details")
                root.detailsRequested()
            }
        }

        Controls.Button {
            id: closeButton
            text: qsTr("Close")
            Layout.preferredWidth: Math.max(68, implicitContentWidth + leftPadding + rightPadding)
            enabled: root._shown
            focusPolicy: Qt.TabFocus
            onClicked: root._dismiss("close")
        }
    }

    Connections {
        target: root._notice === null ? null : root._window

        function onActiveFocusItemChanged() {
            const item = root.Window.window.activeFocusItem
            if (item && item !== closeButton && item !== detailsButton)
                root._previousFocus = item
        }
    }

    // Collect close-together decisions before reserving the strip. A rule
    // applied after a batch is shown stays pending for the next batch.
    Timer {
        id: collect
        interval: 300
        onTriggered: {
            if (root._canPresent && root._notice === null)
                root.noticeRequested()
        }
    }

    function schedule() {
        if (root._canPresent && root._notice === null && !collect.running)
            collect.start()
    }

    function rulesChanged() {
        if (root._notice !== null && !root._shown)
            root._dismiss("changed")
        root.schedule()
    }

    function present(noticeIds, message: string, token: int) {
        if (!root._canPresent || root._notice !== null || !noticeIds.length || !message.length)
            return
        root._previousFocus = root.Window.window.activeFocusItem
        root._notice = Object.freeze({
            ids: Object.freeze(Array.from(noticeIds)), message: message, token: token
        })
        root.frameRequested(root._window, token)
    }

    function confirmFrame(token: int) {
        const notice = root._notice
        if (!root._canPresent || notice === null || notice.token !== token || root._shown)
            return
        root._shown = true
        root.noticeShown(notice.ids, notice.token, root.displayDuration)
    }

    function expire(token: int) {
        if (root._shown && root._notice.token === token)
            root._dismiss("timeout")
    }

    function _dismiss(reason: string) {
        const notice = root._notice
        if (notice === null)
            return
        const shown = root._shown
        const restoreFocus = (closeButton.activeFocus || detailsButton.activeFocus) && root._canPresent
        const previousFocus = root._previousFocus
        root._notice = null
        root._shown = false
        root._previousFocus = null
        if (restoreFocus && previousFocus && previousFocus.visible && previousFocus.enabled
                && previousFocus.Window.window === root._window)
            previousFocus.forceActiveFocus(Qt.BacktabFocusReason)
        if (shown)
            root.noticeDismissed(notice.ids, reason)
        root.schedule()
    }

    on_CanPresentChanged: {
        // Invalidate the old frame token immediately on hide, even if the
        // window becomes visible again before the next event-loop turn.
        if (!_canPresent) {
            collect.stop()
            _dismiss("hidden")
        } else {
            schedule()
        }
    }
    Component.onCompleted: schedule()
}
