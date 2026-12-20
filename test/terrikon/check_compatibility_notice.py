#!/usr/bin/env python3
"""Render the compatibility queue with real Qt Quick Software (PySide6)."""

import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from time import monotonic

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ["QT_QUICK_BACKEND"] = "software"

from PySide6.QtCore import QObject, QPoint, QRunnable, Qt, QTimer, QUrl, Signal, Slot
from PySide6.QtGui import QGuiApplication
from PySide6.QtQuick import QQuickItem, QQuickView, QQuickWindow, QSGRendererInterface
from PySide6.QtTest import QTest


JIT = "mingw-qt-regexp-no-jit"
GDI = "win7-vboxgl-gdi"
RASTER = "win7-no-dwm-qt-raster"
WINE = "wine-no-hang-dump"
MESSAGES = {
    JIT: "Regular expressions without JIT. Qt can crash when a worker thread exits.",
    GDI: "GDI video output was chosen automatically. The VirtualBox OpenGL driver can crash on Windows 7.",
    RASTER: "Software interface rendering. Desktop composition is unavailable.",
    WINE: "Automatic hang dumps disabled under Wine.",
}

FIXTURE = """
import QtQuick
import "NOTICE_DIRECTORY" as Main

Item {
    id: root
    width: 520
    height: 300
    required property bool nativeVideoChild
    required property var messages
    property var activeKeys: []
    property var seen: []
    property int clicks: 0
    property int keyPresses: 0

    onActiveKeysChanged: strip.schedule()

    Rectangle {
        objectName: "loadedView"
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: strip.top
        color: root.nativeVideoChild ? "#164174" : "#194f44"
        focus: true
        Keys.onSpacePressed: root.keyPresses++
        MouseArea {
            anchors.fill: parent
            onClicked: root.clicks++
        }
    }

    Main.CompatibilityNoticeStrip {
        id: strip
        objectName: "strip"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        fontPixelSize: 18

        onNoticeRequested: {
            for (const key of root.activeKeys) {
                if (!root.seen.includes(key)) {
                    present(key, root.messages[key], frameClock.allocateToken())
                    break
                }
            }
        }
        onFrameRequested: (window, token) => frameClock.request(window, token)
        onNoticeShown: (noticeId, token, duration) => {
            root.seen = [...root.seen, noticeId]
            frameClock.recordShown(noticeId, token, duration)
        }
        onNoticeDismissed: (noticeId, reason) => frameClock.recordDismissed(noticeId, reason)
        Connections {
            target: frameClock
            function onFrameReady(token) { strip.confirmFrame(token) }
            function onExpired(token) { strip.expire(token) }
        }
    }
}
"""


class AfterSyncJob(QRunnable):
    def __init__(self, window, submitted):
        super().__init__()
        self.setAutoDelete(False)  # the PySide wrapper holds ownership
        self.window = window
        self.submitted = submitted

    def run(self):
        flags = Qt.ConnectionType.QueuedConnection.value | Qt.ConnectionType.SingleShotConnection.value
        self.window.frameSwapped.connect(self.submitted, Qt.ConnectionType(flags))


class FrameClock(QObject):
    # The same real Qt render stages and precise timer as the MainCtx bridge.
    # The test can hold frame acknowledgements to inject stale deliveries.
    frameReady = Signal(int)
    expired = Signal(int)

    def __init__(self):
        super().__init__()
        self.jobs = []
        self.frames = []
        self.shown = []
        self.dismissed = []
        self.hold = True
        self.token = 0

    @Slot(result=int)
    def allocateToken(self):
        self.token += 1
        return self.token

    @Slot(QObject, int)
    def request(self, window, token):
        def submitted():
            self.frames.append(token)
            if not self.hold:
                self.frameReady.emit(token)

        job = AfterSyncJob(window, submitted)
        self.jobs.append(job)
        window.scheduleRenderJob(job, QQuickWindow.RenderStage.AfterSynchronizingStage)
        window.update()

    @Slot(str, int, int)
    def recordShown(self, key, token, duration):
        self.shown.append((key, token, monotonic()))
        timer = QTimer(self)
        timer.setTimerType(Qt.TimerType.PreciseTimer)
        timer.setSingleShot(True)

        def expire():
            self.expired.emit(token)
            timer.deleteLater()

        timer.timeout.connect(expire)
        timer.start(duration)

    @Slot(str, str)
    def recordDismissed(self, key, reason):
        self.dismissed.append((key, reason, monotonic()))


def wait_for(predicate, timeout_ms=2500):
    end = monotonic() + timeout_ms / 1000
    while not predicate():
        assert monotonic() < end, "Timed out waiting for notice"
        QTest.qWait(15)


def check_message(strip, key):
    assert any(item.property("text") == MESSAGES[key] for item in strip.childItems())
    assert strip.isVisible() and strip.height() > 0


def check_pixels(view, strip, output=None):
    img = view.grabWindow()
    assert not img.isNull(), "Software scene did not render"
    ratio = img.devicePixelRatio()
    y = round(strip.y() * ratio)
    assert img.pixelColor(3, y + 4).name() == "#242424"
    # The opaque background alone is insufficient: find bright glyph pixels
    # in the label, without counting the divider or the Close button.
    rows = [
        row for row in range(y + 2, img.height() - 2)
        if sum(img.pixelColor(x, row).value() >= 230 for x in range(8, 350)) >= 5
    ]
    assert len(rows) >= 10, "Label did not paint"
    if output is not None:
        assert img.save(str(output))


def open_view(fixture, native):
    view = QQuickView()
    clock = FrameClock()
    view.rootContext().setContextProperty("frameClock", clock)
    view.setInitialProperties({"nativeVideoChild": native, "messages": MESSAGES})
    view.setSource(QUrl.fromLocalFile(str(fixture)))
    assert view.status() == QQuickView.Status.Ready, view.errors()
    root = view.rootObject()
    strip = root.findChild(QQuickItem, "strip")
    player = root.findChild(QQuickItem, "loadedView")
    assert strip.property("displayDuration") == 8500
    assert view.rendererInterface().graphicsApi() == QSGRendererInterface.GraphicsApi.Software
    return view, clock, root, strip, player


def assert_elapsed(clock, index, key, duration):
    assert clock.shown[index][0] == key
    assert clock.dismissed[index][:2] == (key, "timeout")
    elapsed = clock.dismissed[index][2] - clock.shown[index][2]
    assert duration / 1000 - 0.04 <= elapsed <= duration / 1000 + 1.5, elapsed


def run_native(fixture, output=None):
    view, clock, root, strip, player = open_view(fixture, True)
    root.setProperty("activeKeys", [JIT])
    QTest.qWait(50)
    assert not (clock.frames or clock.shown), "Hidden window consumed a notice"
    view.show()
    view.requestActivate()
    wait_for(lambda: len(clock.frames) == 1 and player.hasActiveFocus())
    assert not clock.shown
    check_message(strip, JIT)
    check_pixels(view, strip)

    clock.hold = False
    clock.frameReady.emit(clock.frames[0])
    wait_for(lambda: len(clock.shown) == 1)
    first = clock.frames[0]
    # Reordering/removing an active rule never changes the current snapshot.
    root.setProperty("activeKeys", [GDI, RASTER, WINE])
    QTest.qWait(50)
    check_message(strip, JIT)
    assert player.height() == strip.y() and player.hasActiveFocus()
    QTest.keyClick(view, Qt.Key.Key_Space)
    QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, QPoint(40, 72))
    assert root.property("keyPresses") == 1 and root.property("clicks") == 1

    wait_for(lambda: len(clock.shown) == 2, 10200)
    assert_elapsed(clock, 0, JIT, 8500)
    check_message(strip, GDI)
    check_pixels(view, strip, output)
    clock.expired.emit(first)
    clock.frameReady.emit(first)
    assert len(clock.dismissed) == 1 and len(clock.shown) == 2
    wait_for(lambda: len(clock.shown) == 3, 10200)
    assert_elapsed(clock, 1, GDI, 8500)
    check_message(strip, RASTER)

    button = next(item for item in strip.childItems() if item.property("text") == "Close")
    p = button.mapToScene(button.boundingRect().center()).toPoint()
    QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, p)
    wait_for(lambda: len(clock.shown) == 4)
    assert clock.dismissed[2][:2] == (RASTER, "close") and player.hasActiveFocus()
    check_message(strip, WINE)

    button.forceActiveFocus(Qt.FocusReason.TabFocusReason)
    QTest.keyClick(view, Qt.Key.Key_Space)
    wait_for(lambda: len(clock.dismissed) == 4)
    assert clock.dismissed[3][:2] == (WINE, "close") and player.hasActiveFocus()
    assert not strip.isVisible() and player.height() == root.height()
    view.hide()
    print("Qt Quick Software: exact ID/text pairs, two 8.5 s timers and mouse/keyboard close PASS")


def run_regular(fixture):
    view, clock, root, strip, player = open_view(fixture, False)
    strip.setProperty("displayDuration", 350)
    root.setProperty("activeKeys", [JIT, GDI])
    view.show()
    view.requestActivate()
    wait_for(lambda: len(clock.frames) == 1)
    first = clock.frames[0]
    view.hide()
    clock.frameReady.emit(first)
    assert not (clock.shown or clock.dismissed), "Hidden pre-ack frame consumed the notice"
    view.show()
    view.requestActivate()
    wait_for(lambda: len(clock.frames) == 2)
    clock.frameReady.emit(first)
    assert not clock.shown, "A stale frame consumed a new presentation"
    clock.hold = False
    clock.frameReady.emit(clock.frames[1])
    wait_for(lambda: len(clock.shown) == 2, 2100)
    assert_elapsed(clock, 0, JIT, 350)
    check_message(strip, GDI)
    check_pixels(view, strip)
    view.hide()
    wait_for(lambda: len(clock.dismissed) == 2)
    assert clock.dismissed[1][:2] == (GDI, "hidden")

    root.setProperty("activeKeys", [JIT, GDI, RASTER])
    view.show()
    view.requestActivate()
    wait_for(lambda: len(clock.shown) == 3 and player.hasActiveFocus())
    check_message(strip, RASTER)
    wait_for(lambda: len(clock.dismissed) == 3)
    assert_elapsed(clock, 2, RASTER, 350)
    assert not strip.isVisible() and player.height() == root.height()
    assert [event[0] for event in clock.shown] == [JIT, GDI, RASTER], clock.shown
    view.hide()
    print("Qt Quick Software: first frame, stale token, hide/restore and no duplicate PASS")


def main():
    app = QGuiApplication([sys.argv[0]])
    app.setQuitOnLastWindowClosed(False)
    source = Path(__file__).resolve().parents[2] / "modules/gui/qt/maininterface/qml"
    output = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else None
    with TemporaryDirectory() as tmp:
        fixture = Path(tmp) / "NoticeFixture.qml"
        fixture.write_text(FIXTURE.replace("NOTICE_DIRECTORY", source.as_uri()), encoding="utf-8")
        run_regular(fixture)
        run_native(fixture, output)


if __name__ == "__main__":
    main()
