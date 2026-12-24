#!/usr/bin/env python3
"""Test actual PiP tap handlers and view callbacks in Qt Quick Software."""
import os
from pathlib import Path
import re
from tempfile import TemporaryDirectory

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")
os.environ["QML_DISABLE_DISK_CACHE"] = "1"
from PySide6.QtCore import QUrl, QPoint, Qt
from PySide6.QtGui import QGuiApplication
from PySide6.QtQuick import QQuickView
from PySide6.QtTest import QTest

repo = Path(__file__).resolve().parents[2]
qt = repo / "modules/gui/qt"
player = (qt / "player/qml/PlayerView.qml").read_text()
pip = (qt / "player/qml/PIPPlayer.qml").read_text()
display = (qt / "maininterface/qml/MainDisplay.qml").read_text()

def block(source, token, start=0):
    begin = source.index(token, start)
    pos = source.index("{", begin)
    depth = 1
    end = pos + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[begin:end]

def mocked(code):
    for name, repl in {"MainCtx":"ctx", "Player":"player", "CompactPlayer":"compact",
                       "MainPlaylistController":"playlist", "g_mainDisplay":"library", "History":"history"}.items():
        code = re.sub(r"\b" + name + r"\b", repl, code)
    return code.replace("MAININTERFACE_MODE_MAINDISPLAY", "displayMode").replace("MAININTERFACE_MODE_MINIMAL", "minimalMode").replace("PLAYING_STATE_PLAYING", "playingMode").replace("PLAYING_STATE_STOPPED", "stoppedMode")

# The new implementation places background taps behind the buttons.
behind = pip.index("TapHandler {") > pip.index("background: VideoSurface")
taps = block(pip, "TapHandler {")
if behind:
    taps += "\n" + block(pip, "TapHandler {", pip.index("TapHandler {") + 1)
taps = mocked(taps)
leave = mocked(block(player, "function _leavePlayer()"))
pause = mocked(block(player, "function _pauseVideoLeft()"))
destruction = mocked(block(player, "Component.onDestruction:"))
completed = mocked(block(display, "Component.onCompleted:"))
# Test the actual signal handlers, not a simulated output result.
on_output = mocked(block(display, "function onHasVideoOutputChanged()"))
on_input = mocked(block(display, "function onInputChanged()"))
on_state = mocked(block(display, "function onPlayingStateChanged()",
                           display.index("property bool _leftVideo")))

app = QGuiApplication([])
interval = app.styleHints().mouseDoubleClickInterval()
failures = []

def require(ok, message):
    if not ok:
        failures.append(message)

with TemporaryDirectory() as tmp:
    def view_for(name, text):
        path = Path(tmp) / (name + ".qml")
        path.write_text(text)
        view = QQuickView()
        view.setSource(QUrl.fromLocalFile(str(path)))
        assert view.status() == QQuickView.Ready, view.errors()
        view.show()
        QTest.qWait(80)
        return view

    for scenario in ("button", "double", "single", "drag"):
        view = view_for(scenario, f'''
import QtQuick
import QtQuick.Templates as T
Item {{
    id: scene
    width: 220; height: 180
    property int toggles: 0
    property int expands: 0
    property int videoDoubles: 0
    property int drags: 0
    QtObject {{
        id: ctx
        property bool playerFromPip: false
        property bool playerView: false
        onPlayerViewChanged: if (playerView) {{ scene.expands++; viewLoader.active = false }}
    }}
    QtObject {{ id: playlist; function togglePlayPause() {{ scene.toggles++ }} }}
    Loader {{
        id: viewLoader
        anchors.fill: parent
        sourceComponent: Component {{
            Item {{
                id: root
                property bool hideControls: false
                DragHandler {{
                    id: dragHandler
                    target: root
                    dragThreshold: 0
                    grabPermissions: PointerHandler.CanTakeOverFromAnything
                    onActiveChanged: if (active) scene.drags++
                }}
                {taps if not behind else ""}
                Rectangle {{
                    anchors.fill: parent; color: "gray"; z: -1
                    MouseArea {{ anchors.fill: parent; onDoubleClicked: scene.videoDoubles++ }}
                }}
                Item {{ anchors.fill: parent; z: -0.5; {taps if behind else ""} }}
                T.Button {{
                    width: 70; height: 40; x:0; y:0
                    onClicked: {{ ctx.playerFromPip = true; ctx.playerView = true }}
                }}
            }}
        }}
    }}
}}
''')
        item = view.rootObject()
        if scenario == "button":
            QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(35,20))
        elif scenario == "double":
            QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(150,100))
            QTest.mouseDClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(150,100))
            QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, QPoint(150,100))
        elif scenario == "drag":
            QTest.mousePress(view, Qt.LeftButton, Qt.NoModifier, QPoint(150,100))
            QTest.mouseMove(view, QPoint(170,110), 20)
            QTest.mouseMove(view, QPoint(180,120), 20)
            QTest.mouseRelease(view, Qt.LeftButton, Qt.NoModifier, QPoint(180,120))
        else:
            QTest.mouseClick(view, Qt.LeftButton, Qt.NoModifier, QPoint(150,100))
        QTest.qWait(interval + 80)
        expected = (0, 0) if scenario == "drag" else (0, 1) if scenario == "single" else (1, 0)
        if scenario == "drag":
            require(item.property("drags") == 1, "PiP dragging no longer works")
        actual = (item.property("expands"), item.property("toggles"))
        require(actual == expected, f"{scenario}: expands/toggles {actual} != {expected}")
        require(item.property("videoDoubles") == 0, f"{scenario}: duplicate video double click")
        view.close()

    for name, origin, back, playing in (
        ("expanded", True, False, 1), ("enabled", False, True, 1),
        ("disabled", False, False, 1), ("paused", True, False, 2)
    ):
        view = view_for(name, f'''
import QtQuick
Item {{
    id: scene
    width: 200; height: 180
    property int pauses: 0
    property int stops: 0
    property alias inputOrigin: ctx.playerFromPip
    property alias miniShown: viewLoader.item
    function backAction() {{ viewLoader.item.leavePlayer() }}
    function lossAndRestore() {{ player.hasVideoOutput = false; player.hasVideoOutput = true }}
    function changeInput() {{ ctx.playerFromPip=false; player.inputChanged() }}
    QtObject {{
        id: ctx
        readonly property int displayMode: 3
        readonly property int minimalMode: 2
        property int effectiveMainInterfaceMode: 1
        property bool playerFromPip: {str(origin).lower()}
        property bool backToPip: {str(back).lower()}
        property bool canShowVideoPIP: true
        property bool hasEmbededVideo: true
        property bool preferHotkeys: false
        property bool playerView: true
    }}
    QtObject {{
        id: player
        readonly property int playingMode: 1
        readonly property int stoppedMode: 3
        property int playingState: {playing}
        property var videoTracks: ({{count:1}})
        property bool hasVideoOutput: true
        signal inputChanged()
    }}
    QtObject {{ id: compact; property bool active: false }}
    QtObject {{
        id: playlist
        function pause() {{scene.pauses++; player.playingState=2}}
        function stop() {{scene.stops++; player.playingState=3}}
    }}
    QtObject {{ id: history; property bool previousEmpty: false }}
    Loader {{
        id: viewLoader
        anchors.fill: parent
        sourceComponent: ctx.playerView ? fullPlayer : smallLibrary
    }}
    Component {{
        id: fullPlayer
        Item {{
            {leave}
            {pause}
            {destruction}
            function leavePlayer() {{
                _leavePlayer()
                ctx.effectiveMainInterfaceMode = ctx.displayMode
                ctx.playerView = false
            }}
        }}
    }}
    Component {{
        id: smallLibrary
        Item {{
            id: library
            property bool _leftVideo: false
            property bool _showMiniPlayer: false
            QtObject {{ id: pipPlayerComponent; function createObject(parent) {{ }} }}
            function loadCurrentHistoryView(reason) {{}}
            {completed}
            Connections {{
                target: player
                {on_input}
                {on_state}
                {on_output}
            }}
        }}
    }}
}}
''')
        root = view.rootObject()
        root.backAction()
        QTest.qWait(100)
        mini = root.property("miniShown")
        expected_pauses = int(name == "disabled")
        expected_visible = name in ("expanded", "enabled")
        require(root.property("pauses") == expected_pauses, f"{name}: unintended pause")
        require(root.property("stops") == 0, f"{name}: unintended stop")
        require(mini.property("_showMiniPlayer") == expected_visible, f"{name}: wrong mini state")
        root.lossAndRestore()
        QTest.qWait(40)
        require(mini.property("_showMiniPlayer") == expected_visible, f"{name}: mini lost after output rebind")
        root.changeInput()
        QTest.qWait(40)
        require(not mini.property("_showMiniPlayer"), f"{name}: stale mini after new input")
        view.close()

assert not failures, "\n".join(failures)
print("PiP buttons, background tap, Back and output rebind passed")
