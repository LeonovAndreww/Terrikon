// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Window

Rectangle {
    id: root

    property color foregroundColor: "#ffffff"
    property color backgroundColor: "#242424"
    property color dividerColor: "#e87938"
    property int padding: 8
    property int fontPixelSize: 14
    property int displayDuration: 8500

    signal noticeRequested()
    signal noticeShown(int noticeId)
    signal noticeDismissed(int noticeId)

    property int _noticeId: -1
    property string _message
    readonly property bool _canPresent: width > 2 * padding && Window.window
                                      && Window.window.visible
                                      && Window.window.visibility !== Window.Hidden
                                      && Window.window.visibility !== Window.Minimized

    // A regular scene item: no window, popup, layer or input handler.
    // Reserve no space until a notice can actually be presented.
    visible: _noticeId >= 0
    height: visible ? label.implicitHeight + 2 * padding : 0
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
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: root.padding
        text: root._message
        textFormat: Text.PlainText
        color: root.foregroundColor
        font.pixelSize: root.fontPixelSize
        wrapMode: Text.Wrap
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }

    function schedule() {
        Qt.callLater(root._refresh)
    }

    function _refresh() {
        if (!root._canPresent)
            root._dismiss()
        else if (root._noticeId < 0)
            root.noticeRequested()
    }

    function present(noticeId: int, message: string) {
        if (!root._canPresent || root._noticeId >= 0 || noticeId < 0 || message.length === 0)
            return
        root._message = message
        root._noticeId = noticeId
        timeout.restart()
        root.noticeShown(noticeId)
    }

    function _dismiss() {
        const noticeId = root._noticeId
        if (noticeId < 0)
            return
        timeout.stop()
        root._noticeId = -1
        root._message = ""
        root.noticeDismissed(noticeId)
        root.schedule()
    }

    Timer {
        id: timeout
        interval: root.displayDuration
        onTriggered: root._dismiss()
    }

    on_CanPresentChanged: schedule()
    Component.onCompleted: schedule()
}
