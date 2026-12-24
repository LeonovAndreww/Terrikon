#!/usr/bin/env python3
"""Exercise the actual side-zone QML with real software Quick pointer input."""

import os
from pathlib import Path
import re
import sys

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")

from PySide6.QtCore import QPoint, QPointF, QUrl, Qt
from PySide6.QtGui import QGuiApplication
from PySide6.QtQml import QQmlComponent
from PySide6.QtQuick import QQuickView
from PySide6.QtTest import QTest


def run(source):
    component = re.search(r"(?ms)^    component EdgeZone:.*?^    }", source)[0]
    gate = re.search(r"(?ms)^    readonly property bool _edgeQueueAvailable:.*?\n\n", source)
    gate = gate[0] if gate else ""
    dispatch = re.search(r"(?ms)^                function edgeDoubleClick\(forward\) \{.*?^                }", source)
    dispatch = dispatch[0] if dispatch else ""
    double_handler = ("onDoubleActivated: (forward) => rootPlayer.edgeDoubleClick(forward)"
                      if "signal doubleActivated" in component else "")
    qml = """
import QtQuick
Item {
    id: rootPlayer
    width: 400; height: 300
    property int ordinary: 0
    property int queueJumps: 0
    property int normalDoubles: 0
    property int edgeDoubles: 0
    property int fullscreenDoubles: 0
    property point pointer: Qt.point(-1, -1)
    property bool _nativeVideo: false
    QtObject {
        id: MainCtx
        property bool hasEmbededVideo: true
        property var playerAids: ({ edgeQueue: true })
    }
    QtObject { id: playlistVisibility; property bool isPlaylistVisible: false }
    Item { id: playlistpopup; visible: false; width: 0
           property bool active: false }
    QtObject { id: ClipSelection; property bool active: false }
    QtObject { id: Player; signal inputChanged() }
    QtObject {
        id: videoSurface
        property bool edgeDoubleClickSeek: true
        function edgeDoubleClicked(forward) {
            if (forward) ++rootPlayer.edgeDoubles
        }
        function mouseDblClicked(button) {
            if (button === 0) ++rootPlayer.fullscreenDoubles
        }
    }
    property alias edgeSeek: videoSurface.edgeDoubleClickSeek
    function replaceInput() { Player.inputChanged() }
    QtObject {
        id: VLCStyle
        property int scale: 1
        property int pointerCursor: Qt.PointingHandCursor
        property var playerSurfaces: ({ mediaControlFill: "black", controlTransition: 0,
                                         overlayText: "white" })
        property int icon_normal: 20
        function dp(x, scale) { return x }
    }
    QtObject {
        id: VLCIcons
        property string fontFamily: "Sans"
        property string next: ">"
        property string previous: "<"
    }
    property alias video: MainCtx.hasEmbededVideo
    property alias playlistOpen: playlistVisibility.isPlaylistVisible
    property alias playlistActive: playlistpopup.active
    property alias playlistShown: playlistpopup.visible
    property alias playlistWidth: playlistpopup.width
    property alias clipActive: ClipSelection.active
    MouseArea {
        anchors.fill: parent
        onClicked: ++rootPlayer.ordinary
        onDoubleClicked: ++rootPlayer.normalDoubles
    }
    """ + gate + dispatch + component + """
    EdgeZone {
        anchors.right: parent.right
        available: true
        pointer: rootPlayer.pointer
        onActivated: rootPlayer.queueJumps++
        """ + double_handler + """
    }
}
"""
    # Bind Terrikon's imported singletons to local fixture objects.
    for name in ("MainCtx", "ClipSelection", "VLCStyle", "VLCIcons", "Player"):
        qml = re.sub(r"\b" + name + r"\b", name[0].lower() + name[1:], qml)
    view = QQuickView()
    fixture = QQmlComponent(view.engine())
    fixture.setData(qml.encode(), QUrl())
    root = fixture.create()
    assert root is not None, fixture.errors()
    view.setContent(QUrl(), fixture, root)
    view.show()
    assert QTest.qWaitForWindowExposed(view)
    delay = QGuiApplication.styleHints().mouseDoubleClickInterval() + 80

    def click():
        QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, QPoint(380, 150))
        QTest.qWait(delay)

    # No arrow: pointer is resting/away. An ordinary click cannot jump queue.
    click()
    assert root.property("ordinary") == 1 and root.property("queueJumps") == 0, "hidden zone swallowed a click"
    root.setProperty("pointer", QPointF(380, 150))
    root.setProperty("video", False)
    click()
    assert root.property("ordinary") == 2 and root.property("queueJumps") == 0, "music click swallowed"
    root.setProperty("video", True)
    root.setProperty("playlistActive", True)
    root.setProperty("playlistOpen", True)
    root.setProperty("playlistShown", True)
    root.setProperty("playlistWidth", 100)
    click()
    assert root.property("ordinary") == 3 and root.property("queueJumps") == 0, "queue click swallowed"
    root.setProperty("playlistOpen", False)
    click()
    assert root.property("ordinary") == 4 and root.property("queueJumps") == 0, "closing queue click swallowed"
    root.setProperty("playlistWidth", 0)
    root.setProperty("playlistShown", False)
    click()
    assert root.property("ordinary") == 4 and root.property("queueJumps") == 1, "visible queue button not working"

    # A double click following its first click must not also jump the queue.
    QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, QPoint(380, 150))
    QTest.mouseDClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, QPoint(380, 150))
    QTest.qWait(delay)
    assert root.property("queueJumps") == 1 and root.property("edgeDoubles") == 1, "ambiguous edge gesture"
    root.setProperty("edgeSeek", False)
    QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, QPoint(380, 150))
    QTest.mouseDClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, QPoint(380, 150))
    QTest.qWait(delay)
    assert root.property("queueJumps") == 1 and root.property("fullscreenDoubles") == 1

    # A state change during deferral cancels the pending click.
    QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, QPoint(380, 150))
    root.replaceInput()
    QTest.qWait(delay)
    assert root.property("queueJumps") == 1
    QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, QPoint(380, 150))
    root.setProperty("clipActive", True)
    QTest.qWait(delay)
    assert root.property("queueJumps") == 1
    view.close()


if __name__ == "__main__":
    app = QGuiApplication(sys.argv[:1])
    path = (Path(sys.argv[1]) if len(sys.argv) > 1 else
            Path(__file__).resolve().parents[2] / "modules/gui/qt/player/qml/PlayerView.qml")
    run(path.read_text())
