#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The preferences page must not launch a decoder when waves are disabled."""
import os
from pathlib import Path
from PySide6.QtCore import QUrl
from PySide6.QtGui import QGuiApplication
from PySide6.QtQml import QQmlComponent, QQmlEngine

repo = Path(os.environ.get("WAVEFORM_REPO", Path(__file__).resolve().parents[2]))
source = (repo / "modules/gui/qt/player/qml/TracksPopover.qml").read_text()
a = source.index("    readonly property var _waveStyles:")
b = source.index("    Component {\n        id: stylePage", a)
page = source[a:b]
# Keep the actual page, models and bindings; replace the application
# services with a countable boundary, and the painter with a view double.
for original, replacement in (("MainCtx", "mainCtx"), ("VLCStyle", "vlcStyle"),
                              ("Player.", "player."), ("WaveformLoader", "LoaderDouble"),
                              ("WaveformView", "WaveDouble")):
    page = page.replace(original, replacement)
for name, value in (("Curve", "0"), ("Bars", "1"), ("Mirror", "2")):
    page = page.replace("WaveDouble." + name, value)
qml = """import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
Item {
    id: root
    width: 400; height: 460
    property int loads: 0
    property int samples: 0
    property int _revision: 0
    QtObject { id: mainCtx; property string waveformStyle: "off" }
    QtObject { id: player; property url url: "file:///sample.mkv"
      property var audioTracks: ({trackStates:function(){return [{enabled:true,index:0},{enabled:true,index:1}]}}) }
    QtObject { id: vlcStyle
      property color playerPopoverPrimaryText: "white"
      property color playerPopoverSecondaryText: "gray"
      property int margin_small: 6
      property int margin_normal: 10
      property int margin_xxsmall: 2
      property int fontSize_normal: 14
      property real scale: 1
      function dp(v,s) { return v*s }
    }
    component PageHeader: Item { property string text; signal clicked() }
    component LoaderDouble: QtObject { function loadUrl(url) { root.loads++ } }
    component WaveDouble: Item {
      property var loader
      property bool sample: false
      property var colors
      property int style
      property var tracks
      Component.onCompleted: if(sample) root.samples++
    }
    Loader { anchors.fill: parent; sourceComponent: wavesPage }
""" + page + "}"
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")
app = QGuiApplication([])
engine = QQmlEngine()
component = QQmlComponent(engine)
component.setData(qml.encode(), QUrl())
assert component.isReady(), component.errorString()
item = component.create()
assert item, component.errorString()
app.processEvents()
assert item.property("loads") == 0, "Opening waveform styles decoded media while waves were Off"
assert item.property("samples") >= 8, "Missing fixed examples"
print("PASS production waveform style page: no media loads, fixed samples")
