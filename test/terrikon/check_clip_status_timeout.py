#!/usr/bin/env python3
"""Real QML strip expiry, hover budget, persistent warnings and hidden (PiP) view."""
import os
from pathlib import Path
from tempfile import TemporaryDirectory

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ["QT_QUICK_BACKEND"] = "software"
from PySide6.QtCore import QObject, Property, Signal, Slot, QUrl, QMetaObject, QPoint
from PySide6.QtGui import QGuiApplication
from PySide6.QtQuick import QQuickView
from PySide6.QtTest import QTest

repo = Path(__file__).resolve().parents[2]
source = (repo / "modules/gui/qt/maininterface/qml/MainInterface.qml").read_text()
start = source.index("        Rectangle {\n            id: clipExportStatus")
end = source.index("\n            ColumnLayout {", start)
strip = source[start:end].replace("id: clipExportStatus", 'id: clipExportStatus\n            objectName: "clipExportStatus"')
strip = strip.replace("VLCStyle.", "styleStub.").replace("id: clipSuccessTimer", 'id: clipSuccessTimer\n                objectName: "clipSuccessTimer"')
fixture = '''
import QtQuick
import QtQuick.Window
Item {
    id: root
    width: 400; height: 200
    property bool pip: false
    property var theme: ({bg: {primary: Qt.rgba(0.1, 0.1, 0.1, 1)}})
    QtObject { id: styleStub; property int margin_small: 6 }
    Item {
        id: presentation
        anchors.fill: parent
        visible: !root.pip
        Item { id: nativeVideoError; anchors.bottom: parent.bottom; height: 0 }
''' + strip + '''
            Item { id: clipExportRow; implicitHeight: 30 }
        }
    }
}
'''

class Exporter(QObject):
    runningChanged = Signal()
    finished = Signal(bool, str, str, "QVariantMap")
    saveAsFailed = Signal(str, "QVariantMap")

    def __init__(self):
        super().__init__()
        self._running = False
        self.over_limit = 0

    @Property(bool, notify=runningChanged)
    def running(self):
        return self._running

    @Property(bool, constant=True)
    def copied(self):
        return False

    @Property(str, constant=True)
    def note(self):
        return "note"

    @Property(float, constant=True)
    def overLimitBytes(self):
        return self.over_limit

    @Slot(result="QVariantMap")
    def jobOrigin(self):
        return {"name": "source.mp4", "start": 1.5, "end": 10.5}

    def setRunning(self, value):
        self._running = value
        self.runningChanged.emit()

app = QGuiApplication([])
exporter = Exporter()
with TemporaryDirectory() as folder:
    file = Path(folder) / "fixture.qml"
    file.write_text(fixture)
    view = QQuickView()
    view.rootContext().setContextProperty("ClipExporter", exporter)
    view.setSource(QUrl.fromLocalFile(str(file)))
    assert view.status() == QQuickView.Ready, view.errors()
    view.show()
    QTest.qWait(100)
    root = view.rootObject()
    status = root.findChild(QObject, "clipExportStatus")
    assert status is not None

    # The global strip remains in the engine when a PiP window hides the
    # main view. Its success expiry must still run.
    exporter.finished.emit(True, "/sample/clip.mp4", "", exporter.jobOrigin())
    assert status.property("resultPath") == "/sample/clip.mp4"
    assert status.property("visible")
    root.setProperty("pip", True)
    view.hide()
    QTest.qWait(8300)
    view.show()
    root.setProperty("pip", False)
    QTest.qWait(200)
    assert status.property("resultPath") == "", "successful clip strip did not expire in PiP"
    assert not status.property("visible")

    # A mouse already over the result must preserve the remaining time.
    exporter.finished.emit(True, "/sample/hover.mp4", "", exporter.jobOrigin())
    QTest.qWait(2000)
    QTest.mouseMove(view, QPoint(200, 180))
    QTest.qWait(8300)
    assert status.property("resultPath") == "/sample/hover.mp4", "success expired under cursor"
    QTest.mouseMove(view, QPoint(200, 80))
    QTest.qWait(6800)
    assert status.property("resultPath") == "", "hover reset the entire 8s budget instead of resuming"

    # Hiding the strip while hovered resumes expiry; PiP does not leave a
    # success paused forever when its window no longer receives mouse input.
    exporter.finished.emit(True, "/sample/hidden-hover.mp4", "", exporter.jobOrigin())
    QTest.mouseMove(view, QPoint(200, 180))
    QTest.qWait(200)
    root.setProperty("pip", True)
    view.hide()
    QTest.qWait(8300)
    view.show()
    root.setProperty("pip", False)
    QTest.qWait(200)
    assert status.property("resultPath") == "", "hidden hover prevented expiry"
    QTest.mouseMove(view, QPoint(200, 80))

    # Over-limit is a warning, not a transient success. It must remain
    # actionable independently of hover, and can be explicitly dismissed.
    exporter.over_limit = 20 * 1024 * 1024
    exporter.finished.emit(True, "/sample/large.mp4", "", exporter.jobOrigin())
    QTest.qWait(8300)
    assert status.property("resultPath") == "/sample/large.mp4", "over-limit warning expired"
    assert QMetaObject.invokeMethod(status, "clear")
    assert not status.property("visible")
    exporter.over_limit = 0

    timer = root.findChild(QObject, "clipSuccessTimer")
    assert timer and timer.property("interval") == 8000
    exporter.finished.emit(True, "/sample/one.mp4", "", exporter.jobOrigin())
    assert timer.property("running")
    exporter.finished.emit(True, "/sample/two.mp4", "", exporter.jobOrigin())
    assert timer.property("running") and status.property("resultPath") == "/sample/two.mp4"

    # A new job cancels the previous success timer, including a stale
    # completion delivered after a new export began.
    exporter.setRunning(True)
    assert not timer.property("running") and status.property("resultPath") == ""
    exporter.finished.emit(True, "/sample/old.mp4", "", exporter.jobOrigin())
    assert status.property("resultPath") == ""
    exporter.setRunning(False)
    exporter.finished.emit(True, "/sample/new.mp4", "", exporter.jobOrigin())
    assert timer.property("running")
    exporter.saveAsFailed.emit("Save As failed", exporter.jobOrigin())
    assert not timer.property("running")
    QTest.qWait(8200)
    assert status.property("error") == "Save As failed" and status.property("visible")
    assert QMetaObject.invokeMethod(status, "clear")
    assert not status.property("visible")

    exporter.finished.emit(False, "", "Export failed", exporter.jobOrigin())
    assert not timer.property("running")
    assert status.property("error") == "Export failed" and status.property("visible")
    view.close()
    view.setSource(QUrl())  # Tear down QML before destroying the exporter context.
print("Clip success expiry, hover/resume, PiP, persistent warnings and new jobs passed")
