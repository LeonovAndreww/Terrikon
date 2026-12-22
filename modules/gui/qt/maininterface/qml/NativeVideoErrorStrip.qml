// SPDX-License-Identifier: GPL-2.0-or-later
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

Rectangle {
    id: strip

    property alias message: label.text
    property alias foregroundColor: label.color
    property alias fontPixelSize: label.font.pixelSize
    property int padding: 6

    signal detailsRequested()
    signal dismissRequested()

    height: visible ? row.implicitHeight + 2 * padding : 0
    Accessible.role: Accessible.AlertMessage
    Accessible.name: message

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.margins: strip.padding

        Label {
            id: label
            objectName: "nativeVideoErrorText"
            Layout.fillWidth: true
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }

        Button {
            objectName: "nativeVideoErrorDetails"
            text: qsTr("Show Details")
            onClicked: strip.detailsRequested()
        }

        Button {
            objectName: "nativeVideoErrorDismiss"
            text: qsTr("Dismiss")
            onClicked: strip.dismissRequested()
        }
    }
}
