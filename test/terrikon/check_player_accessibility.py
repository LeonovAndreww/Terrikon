#!/usr/bin/env python3
"""Exercise Terrikon's player controls with real Qt Quick Software input."""

import os
from pathlib import Path
import re
import shutil
import sys
from tempfile import TemporaryDirectory

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ["QT_QUICK_BACKEND"] = "software"

from PySide6.QtCore import QEvent, QPoint, QPointF, QRectF, Qt, QUrl
from PySide6.QtGui import QAccessible, QGuiApplication, QWheelEvent
from PySide6.QtQml import QQmlComponent, QQmlEngine
from PySide6.QtQuick import QQuickItem, QQuickView, QSGRendererInterface
from PySide6.QtTest import QTest


QML = Path(__file__).resolve().parents[2] / "modules/gui/qt/player/qml"
STYLE = """
readonly property var playerSurfaces: ({
    optionFill: "#223344", optionHoverFill: "#325476",
    optionSelectedFill: "#456789", optionSelectedText: "white",
    overlayText: "white", outlineWidth: 2, swatchOutline: "white",
    controlTransition: 0, videoOverlayEdge: "#000000",
    videoOverlayVeil: "#000000", mediaControlFill: "#223344",
    mediaControlHoverFill: "#325476", panelRadius: 6, compactRadius: 5,
    floatingFill: "#333333", floatingOutline: "white", mediaProgressTrack: "#999999",
    artworkScrim: "#222222", artworkTextScrim: "#333333",
    overlaySecondaryText: "white", noticeFill: "#123456", gestureFill: "#333333"
})
readonly property int margin_small: 6
readonly property int margin_xxxsmall: 3
readonly property int margin_xxsmall: 4
readonly property int margin_xsmall: 5
readonly property int margin_normal: 12
readonly property int icon_normal: 18
readonly property int icon_small: 14
readonly property int icon_large: 24
readonly property int fontSize_normal: 14
readonly property int scale: 1
readonly property int pointerCursor: Qt.PointingHandCursor
readonly property url noArtAlbumCover: ""
property QtObject palette: QtObject {}
function dp(n, scale) { return n * scale }
"""


def singleton(folder, name, body):
    (folder / (name + ".qml")).write_text("pragma Singleton\nimport QtQuick\nQtObject {" + body + "}\n")


def inline_component(source, name):
    return re.search(rf"(?m)^([ \t]*)component {name}: [^\n]*\n.*?^\1}}$",
                     source, re.S | re.M)[0]


def set_up(folder, source):
    shutil.copyfile(QML / "PlayerActionButton.qml", folder / "PlayerActionButton.qml")
    singleton(folder, "VLCStyle", STYLE)
    singleton(folder, "Player", """
        enum State { PLAYING_STATE_STOPPED, PLAYING_STATE_PLAYING }
        property int playingState: 1
        property string name: "A film"
        property string title: name
        property string artist: ""
        property url artwork: ""
        property var videoTracks: ({ count: 0 })
        property bool seekable: true
        property bool muted: false
        property real position: 0.3
        property real volume: 0.5
        property bool cap: true
        property int volumeCalls: 0
        property int lastVolumeSteps: 0
        function setVolumeUp(steps) {
            steps = steps === undefined ? 1 : steps
            volumeCalls++
            lastVolumeSteps = steps
            volume = Math.min(cap ? Math.max(1, volume) : 1.25, volume + .05 * steps)
        }
        function setVolumeDown(steps) {
            steps = steps === undefined ? 1 : steps
            volumeCalls++
            lastVolumeSteps = -steps
            volume = Math.max(0, volume - .05 * steps)
        }
        property var time: ({ toSeconds: function() { return 30 } })
        property var length: ({ toSeconds: function() { return 100 } })
        property int shortJumpSeconds: 7
        property int back: 0
        property int forward: 0
        function jumpBwd() { back += shortJumpSeconds }
        function jumpFwd() { forward += shortJumpSeconds }
    """)
    singleton(folder, "MainPlaylistController", """
        property int toggles: 0
        property int previous: 0
        function prev() { previous++ }
        function next() {}
        function togglePlayPause() { toggles++ }
        function pause() {}
    """)
    singleton(folder, "TerrikonActions", """function hint(action) { return "" }""")
    singleton(folder, "MainCtx", "property int hotkeys: 0; function sendHotkey() { hotkeys++ }")
    singleton(folder, "CompactPlayer", "function leave() {}")
    singleton(folder, "VLCIcons", """
        property string fontFamily: "Sans"
        property string close: "X"
        property string previous: "<"
        property string next: ">"
        property string play_filled: ">"
        property string pause_filled: "II"
        property string skip_back: "<"
        property string skip_for: ">"
    """)
    singleton(folder, "SVGColorImage", """
        function colorize(path) {
            return { color1: function(color) { return { uri: function() { return "" } } } }
        }
    """)
    singleton(folder, "Visualizer", """
        property int style: 0
        property int miniShape: 0
        property bool miniWindow: true
        property bool miniDismissed: false
        property point miniPosition
        property bool colorByHeight: false
        property bool gradient: false
        property color color: "blue"
        property color color2: "green"
        function miniSize(shape) { return Qt.size(390, 250) }
        function miniPlace(size) { return Qt.point(180, 180) }
        function miniClamp(point, size) { return point }
        function setMiniSize(shape, size) {}
    """)
    (folder / "qmldir").write_text("".join(
        f"singleton {p.stem} 1.0 {p.name}\n" for p in sorted(folder.glob("*.qml"))
        if p.name != "PlayerActionButton.qml"))
    (folder / "VolumeWidget.qml").write_text("""
        import QtQuick
        Item {
            property real sliderWidth
            property bool wheelHandledByParent: false
            implicitWidth: sliderWidth; implicitHeight: 16
            MouseArea {
                anchors.fill: parent
                onWheel: (event) => { event.accepted = !parent.wheelHandledByParent }
            }
        }
    """)
    widgets = folder / "widgets"
    widgets.mkdir()
    (widgets / "SliderExt.qml").write_text("""
        import QtQuick
        import QtQuick.Templates as T
        T.Slider { property color color; implicitHeight: 12; focusPolicy: Qt.StrongFocus }
    """)

    chip = inline_component(source.joinpath("PlayerView.qml").read_text(), "Chip")
    (folder / "Chips.qml").write_text("""
        import QtQuick
        Item {
            id: test
            property int actions: 0
            property int leakedKeys: 0
            property bool selected: true
            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                    leakedKeys++
            }
            Row {
                x: 20; y: 20; spacing: 10
                Chip {
                    objectName: "selected"
                    label: "Spectrum"; on: test.selected
                    onPicked: test.actions++
                }
                Chip {
                    label: "Disabled"; enabled: false
                }
                Chip {
                    objectName: "toggle"
                    label: "Round cover"; exclusiveChoice: false
                    onPicked: test.actions++
                }
            }
    """.replace('; exclusiveChoice: false', '; exclusiveChoice: false' if 'exclusiveChoice' in chip else '') + chip + "\n}")

    (folder / "AudioVisualizer.qml").write_text("""
        import QtQuick
        Item {
            property int style
            property color color
            property color color2
            property bool fill
            property bool gradient
            property bool byHeight
            property real bottomRadius
            property Item cover
            property real level: 0
        }
    """)
    (folder / "StringListMenu.qml").write_text("""
        import QtQuick
        QtObject { property QtObject ctx; signal selected(int index, string text) }
    """)
    (widgets / "ImageExt.qml").write_text("import QtQuick\nImage { property real radius }")
    (widgets / "IconLabel.qml").write_text("import QtQuick\nText {}")
    (folder / "ColorContext.qml").write_text("""
        import QtQuick
        QtObject {
            enum ColorSet { Tooltip }
            property QtObject palette
            property int colorSet
            readonly property var fg: ({ primary: "white" })
            readonly property var bg: ({ primary: "black" })
            readonly property color border: "white"
        }
    """)
    (widgets / "TestColorContext.qml").write_text("import QtQuick\nQtObject { property QtObject palette }")
    (widgets / "ToolTipExt.qml").write_text("""
        import QtQuick
        Item { property string text; property TestColorContext colorContext: TestColorContext {} }
    """)
    for filename in ("PipOverlay.qml", "MiniVisualizer.qml"):
        original = source.joinpath(filename).read_text()
        original = re.sub(r"(?m)^import VLC\..*\n", "", original)
        if filename == "MiniVisualizer.qml" and 'objectName: "miniVolumeHint"' not in original:
            original = original.replace("id: volumeHint\n", 'id: volumeHint\n            objectName: "miniVolumeHint"\n', 1)
        (folder / filename).write_text(original.replace("import QtQuick\n", 'import QtQuick\nimport "widgets" as Widgets\n', 1))

    if (source / "PlayerVolumeWheel.qml").exists():
        wheel = (source / "PlayerVolumeWheel.qml").read_text().replace("import VLC.Player\n", "")
        (folder / "PlayerVolumeWheel.qml").write_text(wheel)
    (folder / "MiniFixture.qml").write_text("""
        import QtQuick
        MiniVisualizer {
            property QtObject testPlayer: Player
            property QtObject testVisualizer: Visualizer
            readonly property int toggles: MainPlaylistController.toggles
        }
    """)

    minimal = source.joinpath("MinimalView.qml").read_text()
    key_handler = minimal[minimal.rindex("    Keys.onPressed:") : minimal.rindex("\n}")]
    (folder / "PipFixture.qml").write_text("""
        import QtQuick
        Item {
            id: root
            property QtObject testPlayer: Player
            property int leakedKeys: MainCtx.hotkeys
            property alias shown: pipOverlay.shown
            property int toggles: MainPlaylistController.toggles
            property int back: Player.back
            property int forward: Player.forward
            property int jumpSeconds: 7
            property bool playing: true
            onJumpSecondsChanged: Player.shortJumpSeconds = jumpSeconds
            onPlayingChanged: Player.playingState = playing
                ? Player.PLAYING_STATE_PLAYING : Player.PLAYING_STATE_STOPPED
            Item { focus: true }
            PipOverlay { id: pipOverlay; anchors.fill: parent }
    """ + key_handler + "\n}")


def view(folder, component):
    window = QQuickView()
    window.setResizeMode(QQuickView.ResizeMode.SizeRootObjectToView)
    window.resize(430, 240)
    window.setSource(QUrl.fromLocalFile(str(folder / (component + ".qml"))))
    assert window.status() == QQuickView.Status.Ready, window.errors()
    window.show()
    assert QTest.qWaitForWindowExposed(window)
    window.requestActivate()
    assert QTest.qWaitForWindowActive(window)
    assert window.rendererInterface().graphicsApi() == QSGRendererInterface.GraphicsApi.Software
    return window


def accessible(item, name, role):
    interface = QAccessible.queryAccessibleInterface(item)
    assert interface and interface.text(QAccessible.Text.Name) == name, name
    assert interface.role() == role, interface.role()
    return interface


def centre(item):
    return item.mapToScene(QPointF(item.width() / 2, item.height() / 2)).toPoint()


def test_chips(folder):
    window = view(folder, "Chips")
    root = window.rootObject()
    chip = root.findChild(QQuickItem, "selected")
    toggle = root.findChild(QQuickItem, "toggle")
    QTest.keyClick(window, Qt.Key.Key_Tab)
    assert window.activeFocusItem() == chip, "First Tab must focus the actual visualization chip"
    assert chip.property("visualFocus"), "Keyboard focus must be visible"
    api = accessible(chip, "Spectrum", QAccessible.Role.RadioButton)
    assert api.state().checkable and api.state().checked
    img = window.grabWindow()
    pixel = chip.mapToScene(QPointF(chip.width() / 2, 0)).toPoint()
    assert img.pixelColor(pixel).lightness() > 220, "Focus outline not painted"
    for count, key in enumerate((Qt.Key.Key_Space, Qt.Key.Key_Return, Qt.Key.Key_Enter), start=1):
        QTest.keyClick(window, key)
        assert root.property("actions") == count
        assert root.property("leakedKeys") == 0
        assert api.state().checked
    root.setProperty("selected", False)
    assert not api.state().checked
    action = api.actionInterface()
    assert action and action.pressAction() in action.actionNames()
    action.doAction(action.pressAction())
    assert root.property("actions") == 4
    QTest.keyClick(window, Qt.Key.Key_Tab)
    assert window.activeFocusItem() == toggle
    assert accessible(toggle, "Round cover", QAccessible.Role.CheckBox).state().checkable
    QTest.keyClick(window, Qt.Key.Key_Tab, Qt.KeyboardModifier.ShiftModifier)
    assert window.activeFocusItem() == chip
    QTest.mouseClick(window, Qt.MouseButton.LeftButton, pos=centre(chip))
    assert root.property("actions") == 5
    window.close()


def wheel_event(window, at, angular=QPoint(), pixels=QPoint(), inverted=False):
    event = QWheelEvent(QPointF(at), QPointF(window.mapToGlobal(at)), pixels, angular,
                        Qt.MouseButton.NoButton, Qt.KeyboardModifier.NoModifier,
                        Qt.ScrollPhase.NoScrollPhase, inverted)
    QGuiApplication.sendEvent(window, event)


def test_volume(window, state, at, *, mini_hint=None, require_hint=False):
    state.setProperty("volume", .95)
    state.setProperty("cap", True)
    window.requestActivate()
    QTest.mouseMove(window, at)
    calls = state.property("volumeCalls")
    wheel_event(window, at, QPoint(0, 240))
    if require_hint:
        assert mini_hint and mini_hint.opacity() == 1 and mini_hint.isVisible(), "Mini volume hint did not show on wheel input"
        assert any(item.property("text") == "100 %" for item in mini_hint.childItems())
    assert state.property("volumeCalls") == calls + 1, "Wheel did not use one player volume operation"
    assert state.property("lastVolumeSteps") == 2
    assert abs(state.property("volume") - 1) < .001

    wheel_event(window, at, QPoint(120, 0)) # Horizontal scroll must not lower volume.
    assert state.property("volumeCalls") == calls + 1
    state.setProperty("cap", False)
    wheel_event(window, at, QPoint(0, 60))
    assert state.property("volumeCalls") == calls + 1
    wheel_event(window, at, QPoint(0, 60))
    assert state.property("volumeCalls") == calls + 2
    assert state.property("lastVolumeSteps") == 1 and abs(state.property("volume") - 1.05) < .001

    state.setProperty("cap", True)
    wheel_event(window, at, QPoint(0, 120))
    assert state.property("volumeCalls") == calls + 3
    assert abs(state.property("volume") - 1.05) < .001 # Do not reduce a deliberate boost.
    wheel_event(window, at, pixels=QPoint(0, -50))
    assert state.property("volumeCalls") == calls + 4 and state.property("lastVolumeSteps") == -1
    assert abs(state.property("volume") - 1) < .001

    wheel_event(window, at, QPoint(0, 120), inverted=True)
    assert state.property("volumeCalls") == calls + 5 and state.property("lastVolumeSteps") == -1
    if mini_hint:
        QTest.qWait(950)
        assert mini_hint.opacity() == 0, "Mini volume hint did not hide"


def test_pip(folder):
    window = view(folder, "PipFixture")
    root = window.rootObject()
    QGuiApplication.sendEvent(window, QEvent(QEvent.Type.Leave))
    assert not root.property("shown"), "No pointer hover or keyboard focus yet"
    QTest.keyClick(window, Qt.Key.Key_Tab)
    assert root.property("shown"), "Keyboard must reveal the overlay without hover"
    accessible(window.activeFocusItem(), "Back to the player", QAccessible.Role.Button)
    QTest.keyClick(window, Qt.Key.Key_Tab)
    accessible(window.activeFocusItem(), "Close", QAccessible.Role.Button)
    QTest.keyClick(window, Qt.Key.Key_Tab)
    back = window.activeFocusItem()
    accessible(back, "Back 7 s", QAccessible.Role.Button)
    assert back.property("tip") == "Back 7 s"
    QTest.keyClick(window, Qt.Key.Key_Return)
    assert root.property("back") == 7 and root.property("toggles") == 0
    root.setProperty("jumpSeconds", 17)
    accessible(back, "Back 17 s", QAccessible.Role.Button)
    QTest.keyClick(window, Qt.Key.Key_Tab)
    play = window.activeFocusItem()
    accessible(play, "Pause", QAccessible.Role.Button)
    root.setProperty("playing", False)
    accessible(play, "Play", QAccessible.Role.Button)
    assert play.property("tip") == "Play"
    root.setProperty("playing", True)
    accessible(play, "Pause", QAccessible.Role.Button)
    QTest.keyClick(window, Qt.Key.Key_Tab)
    forward = window.activeFocusItem()
    accessible(forward, "Forward 17 s", QAccessible.Role.Button)
    QTest.keyClick(window, Qt.Key.Key_Enter)
    assert root.property("forward") == 17
    QTest.mouseClick(window, Qt.MouseButton.LeftButton, pos=centre(play))
    assert root.property("toggles") == 1, "Overlay button also clicked the video"
    QTest.mouseClick(window, Qt.MouseButton.LeftButton, pos=QPoint(30, 90))
    assert root.property("toggles") == 2, "Video click stopped working"
    assert root.property("leakedKeys") == 0
    player = root.property("testPlayer")
    player.setProperty("muted", True)
    test_volume(window, player, QPoint(30, 90))
    assert not player.property("muted")
    # The embedded slider delegates wheel input to the same parent route.
    widget = next(item for item in root.findChildren(QQuickItem)
                  if item.property("sliderWidth") is not None)
    test_volume(window, player, centre(widget))
    window.close()


def test_mini(folder):
    engine = QQmlEngine()
    component = QQmlComponent(engine, QUrl.fromLocalFile(str(folder / "MiniFixture.qml")))
    mini = component.create()
    assert mini, component.errors()
    assert QTest.qWaitForWindowExposed(mini)
    mini.requestActivate()
    assert QTest.qWaitForWindowActive(mini)
    QGuiApplication.sendEvent(mini, QEvent(QEvent.Type.Leave))
    assert not mini.property("controlsShown"), "Mini controls always exposed"
    QTest.keyClick(mini, Qt.Key.Key_Tab)
    assert mini.property("controlsShown")
    accessible(mini.activeFocusItem(), "Back to the player", QAccessible.Role.Button)
    QTest.keyClick(mini, Qt.Key.Key_Tab)
    accessible(mini.activeFocusItem(), "Close", QAccessible.Role.Button)
    QTest.keyClick(mini, Qt.Key.Key_Tab)
    previous = mini.activeFocusItem()
    accessible(previous, "Previous", QAccessible.Role.Button)
    QTest.keyClick(mini, Qt.Key.Key_Tab)
    play = mini.activeFocusItem()
    accessible(play, "Pause", QAccessible.Role.Button)
    assert play.property("visualFocus")
    QTest.keyClick(mini, Qt.Key.Key_Tab)
    accessible(mini.activeFocusItem(), "Next", QAccessible.Role.Button)
    QTest.keyClick(mini, Qt.Key.Key_Tab)
    position = mini.activeFocusItem()
    accessible(position, "Playback position", QAccessible.Role.Slider)
    before = position.property("value")
    QTest.keyClick(mini, Qt.Key.Key_Right)
    assert position.property("value") > before
    QTest.mouseClick(mini, Qt.MouseButton.LeftButton, pos=centre(previous))
    test_volume(mini, mini.property("testPlayer"), QPoint(20, 100),
                mini_hint=mini.findChild(QQuickItem, "miniVolumeHint"), require_hint=True)
    other = QQuickView()
    other.show()
    other.requestActivate()
    assert QTest.qWaitForWindowActive(other)
    QGuiApplication.sendEvent(mini, QEvent(QEvent.Type.Leave))
    assert not mini.property("controlsShown"), "Hidden Mini must not retain its keyboard overlay"
    mini.requestActivate()
    assert QTest.qWaitForWindowActive(mini)
    QTest.keyClick(mini, Qt.Key.Key_Tab, Qt.KeyboardModifier.ShiftModifier)
    assert mini.property("controlsShown"), "Backtab must reopen the controls after deactivation"
    assert mini.activeFocusItem().property("visualFocus")

    # A strip may be short and narrow, not just the minimum-height fixture.
    # Reserve space for all controls and the cover/title at each resize.
    visualizer = mini.property("testVisualizer")
    visualizer.setProperty("miniShape", 2)
    def bounds(item):
        return QRectF(item.mapToScene(QPointF(0, 0)), item.size())
    def button(tip):
        return next(item for item in mini.findChildren(QQuickItem)
                    if item.property("tip") == tip)
    for style in (0, 1):
        visualizer.setProperty("style", style)
        for width in (200, 220, 240, 280, 390):
            for height in (44, 50, 56, 60, 65, 70, 75, 79, 80, 90, 100, 120, 160, 250):
                mini.resize(width, height)
                QTest.qWait(15)
                playback = bounds(button("Pause").parentItem())
                window_buttons = bounds(button("Close").parentItem())
                title = next(item for item in mini.findChildren(QQuickItem)
                             if item.property("text") == "A film")
                cover = next(item for item in mini.findChildren(QQuickItem)
                             if item.property("source") is not None
                             and item.property("radius") is not None and item.width() > 0)
                context = (style, width, height)
                assert not playback.intersects(window_buttons), context
                assert not playback.intersects(bounds(cover)), context
                assert title.width() >= 20, (context, title.width())
    visualizer.setProperty("style", 0)

    # At the strip's minimum height, the hint shares space with the controls.
    QTest.mouseMove(mini, QPoint(0, 0))
    mini.property("testVisualizer").setProperty("miniShape", 2)
    mini.resize(240, mini.minimumHeight())
    QTest.qWait(50)
    play = next(item for item in mini.findChildren(QQuickItem) if item.property("tip") == "Pause")
    point = centre(play)
    QTest.mouseMove(mini, point)
    QTest.qWait(50)
    assert play.property("hovered")
    hint = next((item for item in mini.findChildren(QQuickItem)
                 if item.isVisible() and item.property("text") == "Pause" and item != play), None)
    assert hint, "Pause hint did not show on hover"
    assert hint.contains(hint.mapFromScene(QPointF(point))), "The test click must be under the hint"
    before = mini.property("toggles")
    QTest.mouseClick(mini, Qt.MouseButton.LeftButton, pos=point)
    assert mini.property("toggles") == before + 1, "The visible hint swallowed the playback click"
    close = next(item for item in mini.findChildren(QQuickItem) if item.property("tip") == "Close")
    QTest.mouseMove(mini, centre(close))
    QTest.mouseClick(mini, Qt.MouseButton.LeftButton, pos=centre(close))
    assert not mini.property("testVisualizer").property("miniWindow"), "Close is covered by the playback controls"
    mini.close()
    other.close()



if __name__ == "__main__":
    app = QGuiApplication([])
    QAccessible.setActive(True)
    source = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else QML
    with TemporaryDirectory() as tmp:
        folder = Path(tmp)
        set_up(folder, source)
        test_chips(folder)
        test_pip(folder)
        test_mini(folder)
    print("PASS: Qt Quick software focus, screen-reader roles, checked state and single activation")
