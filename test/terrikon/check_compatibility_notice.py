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
CHILD = "win7-native-video-child"
WINE = "wine-no-hang-dump"
X11 = "x11-qt-egl-overlay"

FIXTURE = """
import QtQuick
import "NOTICE_DIRECTORY" as Main

Item {
    id: root
    width: 520
    height: 300
    required property bool nativeVideoChild
    property var activeKeys: []
    property var seen: []
    property int clicks: 0
    property int keyPresses: 0
    property int detailsOpens: 0
    property bool preferencesVisible: false

    onActiveKeysChanged: strip.rulesChanged()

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

        presentationEnabled: !root.preferencesVisible
        onNoticeRequested: {
            const ids = root.activeKeys.filter(key => !root.seen.includes(key)
                && key !== "mingw-qt-regexp-no-jit" && key !== "wine-no-hang-dump")
            if (ids.length)
                present(ids, "Compatibility adjustments applied: " + ids.length,
                        frameClock.allocateToken())
        }
        onFrameRequested: (window, token) => frameClock.request(window, token)
        onNoticeShown: (noticeIds, token, duration) => {
            root.seen = [...root.seen, ...noticeIds]
            frameClock.recordShown(noticeIds.join("|"), token, duration)
        }
        onNoticeDismissed: (noticeIds, reason) => frameClock.recordDismissed(noticeIds.join("|"), reason)
        onDetailsRequested: {
            root.preferencesVisible = true
            root.detailsOpens++
        }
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
        self.shown.append((tuple(key.split("|")), token, monotonic()))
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
        self.dismissed.append((tuple(key.split("|")), reason, monotonic()))


def wait_for(predicate, timeout_ms=2500):
    end = monotonic() + timeout_ms / 1000
    while not predicate():
        assert monotonic() < end, "Timed out waiting for notice"
        QTest.qWait(15)


def check_message(strip, count):
    assert any(item.property("text") == f"Compatibility adjustments applied: {count}"
               for item in strip.childItems())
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
    view.setInitialProperties({"nativeVideoChild": native})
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


def find_button(item, text):
    if item.property("text") == text:
        return item
    for child in item.childItems():
        if button := find_button(child, text):
            return button
    return None


def click(view, button):
    p = button.mapToScene(button.boundingRect().center()).toPoint()
    QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, p)


def run_native(fixture, output=None):
    view, clock, root, strip, player = open_view(fixture, True)
    root.setProperty("activeKeys", [JIT, WINE])
    view.show()
    view.requestActivate()
    QTest.qWait(420)
    assert not (clock.frames or clock.shown), "Settings-only rules created a strip"

    root.setProperty("activeKeys", [GDI, JIT])
    QTest.qWait(70)
    root.setProperty("activeKeys", [GDI, JIT, RASTER, CHILD])
    wait_for(lambda: len(clock.frames) == 1 and player.hasActiveFocus())
    assert not clock.shown
    check_message(strip, 3)
    check_pixels(view, strip)

    clock.hold = False
    clock.frameReady.emit(clock.frames[0])
    first = clock.frames[0]
    QTest.qWait(40)
    check_pixels(view, strip, output)
    assert clock.shown[0][:2] == ((GDI, RASTER, CHILD), first)
    # A late rule neither edits the visible snapshot nor consumes a new ID.
    root.setProperty("activeKeys", [RASTER, X11, WINE])
    QTest.qWait(70)
    check_message(strip, 3)
    assert player.height() == strip.y() and player.hasActiveFocus()
    QTest.keyClick(view, Qt.Key.Key_Space)
    QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, QPoint(40, 72))
    assert root.property("keyPresses") == 1 and root.property("clicks") == 1

    wait_for(lambda: len(clock.shown) == 2, 10200)
    assert_elapsed(clock, 0, (GDI, RASTER, CHILD), 8500)
    assert clock.shown[1][0] == (X11,)
    check_message(strip, 1)
    clock.expired.emit(first)
    clock.frameReady.emit(first)
    assert len(clock.dismissed) == 1 and len(clock.shown) == 2
    click(view, find_button(strip, "Details"))
    assert clock.dismissed[1][:2] == ((X11,), "details")
    assert root.property("detailsOpens") == 1
    assert not strip.isVisible() and player.height() == root.height()
    root.setProperty("preferencesVisible", False)
    QTest.qWait(400)
    assert len(clock.shown) == 2, "Seen rule was shown again"
    view.hide()
    print("Qt Quick Software: grouped notice, timer, late rule, and Details PASS")


def run_regular(fixture):
    view, clock, root, strip, player = open_view(fixture, False)
    root.setProperty("activeKeys", [GDI])
    QTest.qWait(420)
    assert not clock.frames
    view.show()
    view.requestActivate()
    wait_for(lambda: len(clock.frames) == 1)
    first = clock.frames[0]
    root.setProperty("activeKeys", [GDI, RASTER])
    clock.frameReady.emit(first)
    assert not clock.shown, "An obsolete frame consumed a changed batch"
    wait_for(lambda: len(clock.frames) == 2)
    view.hide()
    clock.frameReady.emit(clock.frames[1])
    assert not (clock.shown or clock.dismissed), "Hidden pre-ack frame consumed a batch"
    view.show()
    view.requestActivate()
    wait_for(lambda: len(clock.frames) == 3 and player.hasActiveFocus())
    clock.frameReady.emit(clock.frames[1])
    assert not clock.shown
    clock.hold = False
    clock.frameReady.emit(clock.frames[2])
    assert clock.shown[0][0] == (GDI, RASTER)
    check_message(strip, 2)

    find_button(strip, "Close").forceActiveFocus(Qt.FocusReason.TabFocusReason)
    QTest.keyClick(view, Qt.Key.Key_Space)
    assert clock.dismissed[0][:2] == ((GDI, RASTER), "close")
    assert player.hasActiveFocus() and not strip.isVisible()
    root.setProperty("activeKeys", [RASTER, X11])
    root.setProperty("preferencesVisible", True)
    QTest.qWait(420)
    assert len(clock.shown) == 1, "Preferences consumed a pending batch"
    root.setProperty("preferencesVisible", False)
    wait_for(lambda: len(clock.shown) == 2)
    assert clock.shown[1][0] == (X11,)
    view.hide()
    assert clock.dismissed[1][:2] == ((X11,), "hidden")
    print("Qt Quick Software: stale frames, hidden window, focus and preferences pause PASS")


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
