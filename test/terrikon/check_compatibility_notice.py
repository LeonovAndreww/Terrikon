#!/usr/bin/env python3
"""Render the production compatibility strip with Qt Quick Software (PySide6)."""

import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from time import monotonic

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ["QT_QUICK_BACKEND"] = "software"

from PySide6.QtCore import QPoint, Qt, QUrl
from PySide6.QtGui import QGuiApplication
from PySide6.QtQuick import QQuickItem, QQuickView, QSGRendererInterface
from PySide6.QtTest import QTest


FIXTURE = """
import QtQuick
import "NOTICE_DIRECTORY" as Main

Item {
    id: root
    width: 520
    height: 300
    required property bool nativeVideoChild
    property int pending: 0
    property int shown: 0
    property int dismissed: 0
    property int clicks: 0
    property int keyPresses: 0
    property bool enabledToShow: false

    function allowNotices() {
        enabledToShow = true
        strip.schedule()
    }

    // Stand-in for MainInterface's loaded view and, in native mode, its
    // separately rendered video rectangle. The real Win7 HWND is not here.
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
            if (!root.enabledToShow)
                return
            if (root.pending === 0)
                present(0, "GDI video output was chosen automatically. The VirtualBox OpenGL driver can crash on Windows 7.")
            else if (root.pending === 1)
                present(4, "Software interface rendering was chosen automatically.")
        }
        onNoticeShown: (id) => {
            if (id !== (root.pending === 0 ? 0 : 4))
                throw new Error("Unexpected notice ID")
            root.pending++
            root.shown++
        }
        onNoticeDismissed: (id) => {
            if (id !== (root.dismissed === 0 ? 0 : 4))
                throw new Error("Unexpected dismissal ID")
            root.dismissed++
        }
    }
}
"""


def wait_for(predicate, timeout_ms=2500):
    end = monotonic() + timeout_ms / 1000
    while not predicate():
        assert monotonic() < end, "Timed out waiting for the notice"
        QTest.qWait(20)


def check_pixels(view, strip, output=None):
    QTest.qWait(60)
    img = view.grabWindow()
    assert not img.isNull(), "Software scene did not render"
    ratio = img.devicePixelRatio()
    y = round(strip.y() * ratio)
    assert img.pixelColor(3, y + 4).name() == "#242424"
    # Find rendered glyph rows in the opaque strip, excluding its divider.
    rows = []
    for r in range(y + 2, img.height() - 2):
        if sum(
            img.pixelColor(x, r).value() >= 230 for x in range(8, img.width() - 8)
        ) >= 5:
            rows.append(r)
    assert len(rows) >= 10, "Label is missing from the rendered image"
    assert any(b - a > 2 for a, b in zip(rows, rows[1:])), "Label did not wrap"
    if output is not None:
        assert img.save(str(output))


def run(fixture, native, screenshot):
    view = QQuickView()
    view.setInitialProperties({"nativeVideoChild": native})
    view.setSource(QUrl.fromLocalFile(str(fixture)))
    assert view.status() == QQuickView.Status.Ready, view.errors()
    root = view.rootObject()
    strip = root.findChild(QQuickItem, "strip")
    player = root.findChild(QQuickItem, "loadedView")

    duration = strip.property("displayDuration")
    assert duration == 8500
    if not native:
        duration = 450
        strip.setProperty("displayDuration", duration)

    root.allowNotices()
    QTest.qWait(80)
    assert root.property("shown") == 0, "A hidden window consumed a notice"
    started = monotonic()
    view.show()
    view.requestActivate()
    wait_for(lambda: root.property("shown") == 1 and player.hasActiveFocus())
    assert view.rendererInterface().graphicsApi() == QSGRendererInterface.GraphicsApi.Software
    assert strip.isVisible() and player.height() == strip.y()
    assert strip.height() > 40 and not strip.hasActiveFocus()
    check_pixels(view, strip, screenshot)

    QTest.keyClick(view, Qt.Key.Key_Space)
    QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, QPoint(40, 72))
    assert player.hasActiveFocus() and root.property("keyPresses") == 1
    assert root.property("clicks") == 1

    wait_for(lambda: root.property("shown") == 2, duration + 1800)
    assert root.property("dismissed") == 1
    assert monotonic() - started >= duration / 1000 - 0.1
    assert strip.isVisible() and player.hasActiveFocus()
    if native:
        # Hide while the second notice is active: it should dismiss once,
        # not steal focus or consume another notice when the window returns.
        view.hide()
        wait_for(lambda: root.property("dismissed") == 2)
        view.show()
        view.requestActivate()
    else:
        wait_for(lambda: root.property("dismissed") == 2)
    wait_for(lambda: player.hasActiveFocus())
    assert not strip.isVisible() and player.height() == root.height()
    strip.schedule()
    QTest.qWait(100)
    assert root.property("shown") == 2 and root.property("dismissed") == 2
    view.hide()
    print(f"Qt Quick Software: {'native layout' if native else 'regular layout'} PASS")


def main():
    app = QGuiApplication([sys.argv[0]])
    app.setQuitOnLastWindowClosed(False)
    source = Path(__file__).resolve().parents[2] / "modules/gui/qt/maininterface/qml"
    shots = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else None
    with TemporaryDirectory() as tmp:
        fixture = Path(tmp) / "NoticeFixture.qml"
        fixture.write_text(FIXTURE.replace("NOTICE_DIRECTORY", source.as_uri()), encoding="utf-8")
        for native in (True, False):
            output = shots / f"notice-{'native' if native else 'regular'}.png" if shots else None
            run(fixture, native, output)


if __name__ == "__main__":
    main()
