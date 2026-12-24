#!/usr/bin/env python3
"""Exercise actual lyrics delegates in Qt Quick Software, with local LRC."""
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
from tempfile import TemporaryDirectory

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")
from PySide6.QtCore import QPoint, QUrl, Qt
from PySide6.QtGui import QGuiApplication
from PySide6.QtQml import QQmlComponent
from PySide6.QtQuick import QQuickView
from PySide6.QtTest import QTest


def parse(repo, work):
    source = (repo / "modules/gui/qt/terrikon/lyrics_finder.cpp").read_text()
    parser = re.search(r"(?ms)^QByteArray LyricsFinder::fromLrc.*?^}", source)[0]
    cpp = work / "parser.cpp"
    cpp.write_text("""
#include "terrikon/lyrics_lrc.hpp"
#include <QString>
#include <QStringList>
#include <QByteArray>
#include <QRegularExpression>
#include <map>
#include <cmath>
#include <algorithm>
#include <cstdio>
struct LyricsFinder { static QByteArray fromLrc(const QString&); };
using terrikon::parseLrc;
""" + parser + """
int main() {
    for (const auto &line : {QStringLiteral("Plain one\\nPlain two"), QStringLiteral("[00:00.00]Timed one\\n[00:12.34]Timed two")})
        puts(LyricsFinder::fromLrc(line).toHex().constData());
}
""")
    exe = work / "parser"
    flags = os.getenv("QT_CFLAGS") or subprocess.check_output(["pkg-config", "--cflags", "Qt6Core"], text=True)
    libs = os.getenv("QT_LIBS") or subprocess.check_output(["pkg-config", "--libs", "Qt6Core"], text=True)
    subprocess.run([os.getenv("CXX", "c++"), "-std=c++17", "-fPIC", *shlex.split(flags),
                    "-I" + str(repo / "modules/gui/qt"), str(cpp),
                    *shlex.split(libs), "-o", str(exe)], check=True)
    return [[(int(entry.split(b"\x1f")[0]), entry.split(b"\x1f")[1].decode())
             for entry in bytes.fromhex(line).split(b"\x1e") if entry]
            for line in subprocess.check_output([str(exe)], text=True).splitlines()]


def run_delegate(delegate, name, rows):
    model = "[" + ",".join("{text: " + json.dumps(text) +
                            ",time:{ms:" + str(ms) + ",valid:function(){return this.ms>=0}}}"
                            for ms, text in rows) + "]"
    qml = """
import QtQuick
Item {
    id: root; width: 320; height: 200
    property var rows: """ + model + """
    property int calls:0
    property real last:-1
    property alias seekable: player.seekable
    QtObject {
        id: player
        property bool seekable:true
        property int currentLyricIndex:-1
        function setTime(t) { ++root.calls; root.last=t.ms }
    }
    QtObject { id: fixtureStyle; property int fontSize_xlarge:16; property int fontSize_large:16
               property int duration_long:0; property int margin_small:2 }
    QtObject { id: centerTheme; property var fg: ({primary:"white"}) }
    QtObject { id: lyricsLine; property int lineHeight:60 }
    QtObject { id: lyricsFlickable; property int height:60
               property var colorContext:({fg:{primary:"white"}})
               property bool animationsEnabled:false
               function playerPositionChangeRequested(t) { player.setTime(t) } }
    Column {
        id: lyricsLines; width:320
        Repeater { id: lyricsRepeater; model:root.rows
""" + delegate + """
        }
    }
}
"""
    qml = re.sub(r"\bPlayer\b", "player", qml)
    qml = re.sub(r"\bVLCStyle\b", "fixtureStyle", qml)
    qml = qml.replace("required property timedText modelData", "required property var modelData")
    view = QQuickView()
    component = QQmlComponent(view.engine())
    component.setData(qml.encode(), QUrl())
    root = component.create()
    assert root is not None, component.errors()
    view.setContent(QUrl(), component, root)
    view.show()
    assert QTest.qWaitForWindowExposed(view)
    QTest.qWait(50)
    def walk(item):
        yield item
        for child in item.childItems():
            yield from walk(child)
    texts = [i for i in walk(root) if i.property("text") == rows[0][1]]
    assert len(texts) == 1
    item = texts[0]
    point = item.mapToScene(QPoint(int(item.width()/2), int(item.height()/2))).toPoint()

    def click():
        QTest.mouseClick(view, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier, point)
        QTest.qWait(30)

    click()
    if rows[0][1] == "Plain one":
        assert root.property("calls") == 0, f"{name}: untimed lyrics seeked to {root.property('last')}"
    else:
        assert root.property("calls") == 1 and root.property("last") == 0
        root.setProperty("seekable", False)
        click()
        assert root.property("calls") == 1
    view.close()


if __name__ == "__main__":
    app = QGuiApplication(sys.argv[:1])
    repo = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
    qml = repo / "modules/gui/qt/player/qml"
    source = (qml / "PlayerView.qml").read_text().split("id: lyricsLines", 1)[1]
    inline = re.search(r"(?ms)^                                delegate: Text \{.*?^                                }", source)[0]
    expanded = re.search(r"(?ms)^            delegate: Text \{.*?^            }", (qml / "LyricsFlickable.qml").read_text())[0]
    with TemporaryDirectory() as tmp:
        plain, timed = parse(repo, Path(tmp))
        for name, delegate in (("inline", inline), ("expanded", expanded)):
            if len(sys.argv) > 2 and sys.argv[2] != name:
                continue
            run_delegate(delegate, name, plain)
            run_delegate(delegate, name, timed)
        assert plain == [(-1, "Plain one"), (-1, "Plain two")]
        assert timed == [(0, "Timed one"), (12340, "Timed two")]
        # VLC's invalid tick is 0; a genuine timestamp of zero must be
        # converted using VLC_TICK_0 rather than mistaken for missing.
        decoder = (repo / "modules/gui/qt/player/player_controller.cpp").read_text()
        assert "VLCTime( VLC_TICK_0 + VLC_TICK_FROM_MS( ms ) )" in decoder
