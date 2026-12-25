#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Render the production first-run update notice in Qt Quick Software.

The C++ settings writer is not built here. The fixture records QML frame
requests and confirms them after a real frame, only while visible.
"""
import os
from pathlib import Path
import re
from tempfile import TemporaryDirectory

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")
os.environ["QML_DISABLE_DISK_CACHE"] = "1"
from PySide6.QtCore import QPoint, QUrl, Qt
from PySide6.QtGui import QColor, QGuiApplication
from PySide6.QtQuick import QQuickView
from PySide6.QtTest import QTest

repo = Path(__file__).resolve().parents[2]
source = (repo / "modules/gui/qt/maininterface/qml/MainInterface.qml").read_text()
start = source.rindex("        Rectangle {", 0, source.index("id: automaticUpdateNotice"))
end = source.index("\n        Loader {", start)
notice = source[start:end]
for before, after in {"MainCtx":"ctx", "DialogsProvider":"dialogs", "VLCStyle":"skin"}.items():
    notice = re.sub(r"\b" + before + r"\b", after, notice)
notice = notice.replace("Widgets.ButtonExt", "TestButton").replace("Widgets.TextToolButton", "TestButton")

app = QGuiApplication([])
with TemporaryDirectory() as tmp:
    path = Path(tmp) / "notice.qml"
    path.write_text('''
import QtQuick
import QtQuick.Window
import QtQuick.Layouts
import QtQuick.Controls.Basic
Rectangle {
    id: scene
    width: 440; height: 240; color: "#123456"
    property alias pending: ctx.automaticUpdateNotice
    property alias prefs: dialogs.prefsDialogVisible
    property alias noticeVisible: automaticUpdateNotice.visible
    property alias noticeHeight: automaticUpdateNotice.height
    property int requests: 0
    property int frames: 0
    property int optOut: 0
    property bool failSave: false
    property bool awaitingFrame: false
    property var theme: ({bg: {primary: "#eeeeee"}, fg: {primary: "#222222"}})
    QtObject {
        id: skin
        property real margin_small: 8
        property real fontSize_normal: 14
    }
    QtObject {
        id: dialogs
        property bool prefsDialogVisible: false
    }
    QtObject {
        id: ctx
        property bool automaticUpdateNotice: false
        property var intfMainWindow: scene.Window.window
        function waitForAutomaticUpdateNoticeFrame(item) {
            if (!item.visible || !intfMainWindow || !intfMainWindow.visible)
                return
            scene.requests++
            scene.awaitingFrame = true
            intfMainWindow.update()
        }
        function dismissAutomaticUpdateNotice(disable) {
            if (disable && scene.failSave)
                return false
            if (disable)
                scene.optOut++
            ctx.automaticUpdateNotice = false
            return true
        }
    }
    Connections {
        target: scene.Window.window
        function onFrameSwapped() {
            if (scene.awaitingFrame && automaticUpdateNotice.visible)
                scene.frames++
            scene.awaitingFrame = false
        }
    }
    component TestButton: Button {}
    Item {
        id: compatibilityNotice
        anchors.bottom: parent.bottom
        height: 0
    }
''' + notice + '''
}
''')
    view = QQuickView()
    view.setResizeMode(QQuickView.SizeRootObjectToView)
    view.setSource(QUrl.fromLocalFile(str(path)))
    assert view.status() == QQuickView.Ready, view.errors()
    root = view.rootObject()
    view.resize(440, 240)
    view.show()
    QTest.qWait(50)
    view.showFullScreen()
    QTest.qWait(100)
    assert view.visibility() == QQuickView.FullScreen
    root.setProperty("pending", True)
    QTest.qWait(100)
    assert not root.property("noticeVisible"), "notice appeared during fullscreen"
    assert root.property("noticeHeight") == 0, "fullscreen video space was reserved"
    assert root.property("requests") == 0 and root.property("frames") == 0, "hidden notice requested a frame"
    assert root.property("pending"), "fullscreen consumed the pending notice"

    view.showNormal()
    view.resize(440, 240)
    QTest.qWait(150)
    assert root.property("noticeVisible") and root.property("noticeHeight") > 0
    assert root.property("requests") > 0, "restored notice did not request a frame"
    image = view.grabWindow()
    assert not image.isNull()
    assert image.pixelColor(2, image.height()-2) == QColor("#eeeeee"), "notice did not render"
    assert root.property("frames") > 0, "no real frame acknowledged by the fixture"

    root.setProperty("prefs", True)
    QTest.qWait(60)
    assert not root.property("noticeVisible") and root.property("noticeHeight") == 0
    requests = root.property("requests")
    root.setProperty("prefs", False)
    QTest.qWait(100)
    assert root.property("noticeVisible") and root.property("requests") > requests

    view.showFullScreen()
    QTest.qWait(100)
    assert not root.property("noticeVisible") and root.property("pending")
    view.showNormal()
    view.resize(440, 240)
    QTest.qWait(100)
    assert root.property("noticeVisible")

    # Click the actual production Turn off connection, first with a save
    # failure then success; neither fullscreen nor prefs consumed it.
    def turn_off(button):
        point = button.mapToScene(button.boundingRect().center())
        QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(round(point.x()), round(point.y())))
        QTest.qWait(80)
    # The rendered buttons are discoverable by their text even without an objectName.
    from PySide6.QtQuick import QQuickItem
    buttons = [i for i in root.findChildren(QQuickItem) if i.property("text") == "Turn off" and i.property("enabled")]
    assert buttons
    button = buttons[0]
    root.setProperty("failSave", True)
    turn_off(button)
    assert root.property("pending") and root.property("optOut") == 0
    root.setProperty("failSave", False)
    turn_off(button)
    assert not root.property("pending") and root.property("optOut") == 1
    assert not root.property("noticeVisible") and root.property("noticeHeight") == 0
    view.close()

print("Fullscreen notice deferral, visible frame and opt-out passed")
