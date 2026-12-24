#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the production choice/close logic with a genuinely animated Qt dialog."""

from pathlib import Path
import os
import sys

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")

from PySide6.QtCore import QObject, QPoint, QUrl, Qt
from PySide6.QtGui import QGuiApplication
from PySide6.QtQml import QQmlApplicationEngine
from PySide6.QtTest import QTest

app = QGuiApplication([])
engine = QQmlApplicationEngine()
repo = Path(__file__).resolve().parents[2]
source = (repo / "modules/gui/qt/dialogs/dialogs/qml/Dialogs.qml").read_text()
begin = source.index('    function showCurrent() {')
end = source.index('    function dismiss(', begin)
logic = source[begin:end].replace("VLCDialogModel", "dialogModel")
for name in ("Login", "Question", "Progress"):
    logic = logic.replace(f"dialogModel.{name}", f"dialogModel.{name.lower()}Kind")
engine.loadData(('''
import QtQuick
import QtQuick.Controls.Basic
ApplicationWindow {
    id: root
    width: 360; height: 240; visible: true
    property bool compactMode: false
    property bool _showCompact: false
    property var _request: ({})
    property var _popup: null
    property alias presented: questionDialog.opened
    property alias shown: questionDialog.visible
    property string answered: ""
    property string dismissed: ""
    property QtObject dialogModel: QtObject {
        property int questionKind: 2
        property int loginKind: 1
        property int progressKind: 3
        property var current: ({})
        onCurrentChanged: root.showCurrent()
    }
    property QtObject loginDialog: QtObject {}
    property QtObject progressDialog: QtObject {}
    function dismiss(token) { dismissed = token }
    function ask(token) { dialogModel.current = ({ kind: 2, token: token }) }
    function closeQuestion() { questionDialog.close() }
    function progressUpdate() {
        dialogModel.current = ({kind: 2, token: _request.token, text: "An updated question"})
    }
    Dialog {
        id: questionDialog
        width: 150; height: 110
        anchors.centerIn: Overlay.overlay
        modal: true
        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 100 } }
        // Software Qt can complete an OpacityAnimator synchronously. Use
        // the same opacity transition driven by a real animation duration.
        exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 250 } }
        onAboutToHide: root.popupHiding(questionDialog)
        contentItem: Button {
            text: "OK"
            onClicked: { root.answered = root._request.token; questionDialog.close() }
        }
    }
''' + logic + '\n}').encode(), QUrl('file:///sequential-questions.qml'))
assert len(engine.rootObjects()) == 1
window = engine.rootObjects()[0]
assert QTest.qWaitForWindowExposed(window)
window.ask('first')
QTest.qWait(200)
assert window.property('presented')
window.closeQuestion()
assert window.property('shown') and not window.property('presented')
QTest.qWait(50)
window.ask('second')
QTest.qWait(20)
window.progressUpdate()
QTest.qWait(440)
if not window.property('presented'):
    print('Second question lost during the first exit transition')
    sys.exit(1)
assert window.property('dismissed') == 'first'
QTest.mouseClick(window, Qt.LeftButton, Qt.NoModifier, QPoint(180, 120))
assert window.property('answered') == 'second'
print('Second animated question opened and answered with its own token')
