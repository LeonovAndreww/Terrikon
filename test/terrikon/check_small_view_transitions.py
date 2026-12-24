#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise player Loader transitions with actual Qt Quick."""

import os
from pathlib import Path

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
os.environ.setdefault('QT_QUICK_BACKEND', 'software')
from PySide6.QtCore import QUrl, QCoreApplication, QEvent
from PySide6.QtGui import QGuiApplication
from PySide6.QtQml import QQmlEngine, QQmlComponent
app=QGuiApplication([])
eng=QQmlEngine()
repo = Path(os.environ['SMALL_VIEW_REPO']) if 'SMALL_VIEW_REPO' in os.environ else Path(__file__).resolve().parents[2]
file='modules/gui/qt/player/qml/PlayerView.qml'
source=(repo/file).read_text()
def extract(s,begin,end):
 a=s.index(begin);b=s.index(end,a);return s[a:b]
def mock(s):
 for a,b in {'MainCtx':'ctx','Player':'player','CompactPlayer':'compactPlayer','MainPlaylistController':'playlist'}.items():
  # replace whole identifier only; avoid _pauseVideoLeft etc.
  import re
  s=re.sub(r'\b'+a+r'\b',b,s)
 return s.replace('MAININTERFACE_MODE_MINIMAL','minimalMode').replace('PLAYING_STATE_PLAYING','playingMode')
def run(source,mode,back,support,playing):
 destruction=extract(source,'    Component.onDestruction: {','    // Terrikon keys')
 pause=extract(source,'    function _pauseVideoLeft() {','    // Terrikon: the visualizations')
 qml='''import QtQuick
Item {
 width: 200; height: 200
 property int pauses: 0
 property alias mode: ctx.effectiveMainInterfaceMode
 QtObject {
   id: ctx
   property int effectiveMainInterfaceMode: 1
   readonly property int minimalMode: 2
   property bool preferHotkeys: false
   property bool hasEmbededVideo: true
   property bool canShowVideoPIP: SUPPORT
   property bool backToPip: BACK
 }
 QtObject {
   id: player
   property var videoTracks: ({count:1})
   readonly property int playingMode: 1
   property int playingState: PLAYING
 }
 QtObject { id: compactPlayer; property bool active: false }
 QtObject { id: playlist; function pause() { root.pauses++; player.playingState=2 } }
 id: root
 Loader {
   sourceComponent: ctx.effectiveMainInterfaceMode === 1 ? playerView
                    : ctx.effectiveMainInterfaceMode === 2 ? minimalView : mainDisplay
 }
 Component {
   id: playerView
   Item {
 ''' + mock(destruction)+mock(pause)+'''
   }
 }
 Component { id: minimalView; Item {} }
 Component { id: mainDisplay; Item {} }
}
'''
 qml=qml.replace('SUPPORT',str(support).lower()).replace('BACK',str(back).lower()).replace('PLAYING\n',str(playing)+'\n')
 comp=QQmlComponent(eng);comp.setData(qml.encode(),QUrl())
 assert comp.isReady(),comp.errors()
 root=comp.create();assert root
 root.setProperty('mode',mode)
 QCoreApplication.sendPostedEvents(None,QEvent.DeferredDelete)
 app.processEvents()
 result=root.property('pauses')
 root.deleteLater();QCoreApplication.sendPostedEvents(None,QEvent.DeferredDelete)
 return result
cases=[
 ('compact/Minimal before active flag, Back-to-PiP off',2,False,True,1,1,0),
 ('Win7 native ordinary Minimal',2,True,False,1,1,0),
 ('normal Minimal, keep-playing preference on',2,True,True,1,0,0),
 ('intentional Back with Back-to-PiP disabled',3,False,True,1,1,1),
 ('intentional Back with supported PiP',3,True,True,1,0,0),
 ('explicitly paused before Minimal',2,False,True,2,0,0),
]
for label, mode, back, support, playing, _before, after in cases:
    observed = run(source, mode, back, support, playing)
    assert observed == after, (label, observed, after)
print("PASS Qt Quick Loader transitions preserve deliberate pause behavior")
