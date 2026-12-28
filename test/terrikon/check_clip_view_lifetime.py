#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check clip ownership and the global result strip with Qt Quick Software."""

import os
from pathlib import Path
import sys
from PySide6.QtCore import QUrl
from PySide6.QtGui import QGuiApplication
from PySide6.QtQml import QQmlComponent, QQmlEngine
from PySide6.QtTest import QTest

root = Path(__file__).resolve().parents[2]
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")
panel = (root / "modules/gui/qt/player/qml/ClipPanel.qml").read_text()
registration = (root / "modules/gui/qt/maininterface/mainui.cpp").read_text()
owns = "ClipExporter {" in panel and "qmlRegisterType<terrikon::ClipExporter>" in registration
borrowed = "exporter: ClipExporter" in panel and "new terrikon::ClipExporter(this" in registration
assert owns != borrowed
source = """
import QtQuick
Item {
    id: root
    property bool displayPlayer: true
    property bool complete: false
    @session@
    Loader {
        active: root.displayPlayer
        sourceComponent: Item {
            @job@
            property var exporter: @exporter@
        }
        onLoaded: item.exporter.start()
    }
    function leave() { displayPlayer = false }
}
"""
source = source.replace('@session@', '' if owns else 'Timer { id: session; interval: 150; onTriggered: root.complete = true }')
source = source.replace('@job@', 'Timer { id: panel; interval: 150; onTriggered: root.complete = true }' if owns else '')
source = source.replace('@exporter@', 'panel' if owns else 'session')
app=QGuiApplication([])
engine=QQmlEngine()
comp=QQmlComponent(engine)
comp.setData(source.encode(), QUrl('file:///export-lifetime.qml'))
view=comp.create()
assert view, comp.errorString()
QTest.qWait(30)
view.leave()
QTest.qWait(250)
if not view.property("complete"):
    print("Leaving the player destroyed the export job")
    sys.exit(1)
print("Leaving the player kept the export job alive")

from PySide6.QtCore import QCoreApplication, QEvent
eng=QQmlEngine()
src=(root / "modules/gui/qt/maininterface/qml/MainInterface.qml").read_text()
a=src.index('        Rectangle {\n            id: clipExportStatus')
b=src.index('        // Keep the notice',a)
strip=src[a:b].replace('Widgets.ButtonExt','Button').replace('Widgets.TextToolButton','Button')
strip=strip.replace('id: clipExportStatus','id: clipExportStatus\n            objectName: "status"')
strip=strip.replace("ClipSelection.formatTime", "formatTime")
strip=strip.replace("ClipExporter","clipExporter").replace("VLCStyle","vlcStyle")
qml='''import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
Item {
width: 800; height: 600
property bool displayPlayer: true
property string currentName: "first %1.mp4"
function formatTime(seconds) { return seconds.toFixed(1) }
property var theme: ({bg:{primary:Qt.rgba(0,0,0,1)},fg:{primary:"white",negative:"red",secondary:"gray"}})
property var vlcStyle: ({margin_small:6,margin_xxsmall:2,fontSize_small:12,fontSize_normal:14})
QtObject {
    id: clipExporter
    property bool running: false
    property real progress: 0
    property bool copied: false
    property string note: ""
    property real overLimitBytes: 0
    property var origin
    function jobOrigin() { return origin }
    signal finished(bool ok, string output, string error, var origin)
    signal saveAsFailed(string error, var origin)
    function cancel() { running=false; finished(false,"","Cancelled.",origin) }
    function reveal(path) {}
}
Item { id: nativeVideoError; anchors.bottom: parent.bottom }
Loader { id: panel; active: displayPlayer; sourceComponent: Item { objectName:"clipPanel" } }
function start() {
    clipExporter.origin = {name: currentName, start: 1.5, end: 10.5}
    clipExporter.running = true
}
function complete() { clipExporter.running = false; clipExporter.finished(true,"/tmp/example.mp4","",clipExporter.origin) }
function fail() { clipExporter.running = false; clipExporter.finished(false,"","Failed",clipExporter.origin) }
function cancel() { clipExporter.cancel() }
''' + strip + '}'
c=QQmlComponent(eng)
c.setData(qml.encode(), QUrl())
assert c.isReady(), c.errors()
root=c.create(); assert root
from PySide6.QtCore import QObject, QMetaObject
status=root.findChild(QObject,'status')
def shows_origin(name):
    expected = f"{name} (1.5–10.5)"
    return any(item.property("text") == expected for item in status.findChildren(QObject))

def invoke(name): assert QMetaObject.invokeMethod(root,name)
def pump(): QCoreApplication.sendPostedEvents(None,QEvent.DeferredDelete);app.processEvents()
assert not status.property('visible')
invoke('start'); assert status.property('visible')
assert shows_origin('first %1.mp4')
root.setProperty('currentName', 'second.mp4')
root.setProperty('displayPlayer',False);pump()
assert root.findChild(QObject,'clipPanel') is None
invoke('complete'); assert status.property('visible') and status.property('resultPath')=='/tmp/example.mp4'
assert shows_origin('first %1.mp4')
root.setProperty('displayPlayer',True);pump(); assert root.findChild(QObject,'clipPanel')
invoke('start'); assert status.property('resultPath')==''
assert shows_origin('second.mp4')
root.setProperty('displayPlayer',False);pump();invoke('fail');assert status.property('error')=='Failed'
invoke('start'); invoke('cancel');assert status.property('error')=='Cancelled.'
print("PASS real Qt Quick offscreen Loader, extracted production status strip: unload/reload, success, failure, cancellation")
