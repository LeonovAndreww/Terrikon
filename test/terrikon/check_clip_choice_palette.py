#!/usr/bin/env python3
"""Render the exact ClipPanel choice underline in Qt Quick Software."""
import os
from pathlib import Path
from tempfile import TemporaryDirectory

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ["QT_QUICK_BACKEND"] = "software"
os.environ["QML_DISABLE_DISK_CACHE"] = "1"
from PySide6.QtCore import QUrl
from PySide6.QtGui import QColor, QGuiApplication
from PySide6.QtQuick import QQuickView
from PySide6.QtTest import QTest

root = Path(__file__).resolve().parents[2] / "modules/gui/qt"
source = (root / "player/qml/ClipPanel.qml").read_text()
choice = source[source.index("    component Choice:"):source.index("\n    PlayerSurface {")]
choice = choice.replace("Widgets.TextToolButton", "TestToolButton").replace("VLCStyle.", "skin.")

app = QGuiApplication([])
failures = []
with TemporaryDirectory() as tmp:
    for name, bg, ink in (
        ("light", "#f5f5f5", "#181818"),
        ("dark", "#212121", "#ffffff"),
        ("high-contrast", "#231344", "#ffee00"),
    ):
        path = Path(tmp) / (name + ".qml")
        path.write_text(f'''
import QtQuick
import QtQuick.Templates as T
import "{(root / "style/qml").as_uri()}" as Skin
Rectangle {{
    width: 240; height: 80; color: "{bg}"
    QtObject {{
        id: skin
        property real scale: 1
        function dp(v, s) {{ return v*s }}
    }}
    component TestToolButton: T.ToolButton {{
        readonly property var colorContext: ({{fg: {{primary: "{ink}"}}}})
        padding: 8
        contentItem: Text {{ text: parent.text; color: parent.colorContext.fg.primary }}
    }}
    {choice}
    Skin.PlayerSurfaceTokens {{
        id: tokens
        scale: 1; panelOpacity: 1; overlayOpacity: 1
        transparency: 0
        style: ({{glass: false, surfaceColor: "{bg}", followsOpacity: false,
                 primaryText: "{ink}", secondaryText: "{ink}", noticeColor: "{bg}",
                 neutralSheets: false, radius: 0, compactRadius: 0,
                 outline: 0, band: 0, displacement: 0, highlight: 0,
                 optionFill: 0.1, optionHover: 0.2}})
    }}
    Skin.PlayerSurface {{
        anchors.fill: parent
        tokens: tokens
        role: Skin.PlayerSurface.EditingSheet
        sheetBase: "{bg}"
    }}
    Choice {{ x: 10; y: 10; width: 100; height: 40; text: "Original"; current: true }}
    Choice {{ x: 130; y: 10; width: 100; height: 40; text: "Re-encode"; current: false }}
}}
''')
        view = QQuickView()
        view.setSource(QUrl.fromLocalFile(str(path)))
        assert view.status() == QQuickView.Ready, view.errors()
        view.show()
        QTest.qWait(90)
        pixels = view.grabWindow()
        assert not pixels.isNull()
        chosen, unchosen = pixels.pixelColor(60, 49), pixels.pixelColor(180, 49)
        if chosen != QColor(ink):
            failures.append(f"{name}: selected underline {chosen.name()} != {ink}")
        if unchosen != QColor(bg):
            failures.append(f"{name}: unselected underline was visible")
        view.close()

assert not failures, "\n".join(failures)
print("Clip choice underline: day, night and High Contrast pixels passed")
