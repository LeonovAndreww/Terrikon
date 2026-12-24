#!/usr/bin/env python3
"""Render the actual bookmark delegates and selected-color tokens using Qt Quick."""
import os
import re
from pathlib import Path
from tempfile import TemporaryDirectory

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ["QT_QUICK_BACKEND"] = "software"
os.environ["QML_DISABLE_DISK_CACHE"] = "1"
from PySide6.QtCore import QUrl
from PySide6.QtGui import QGuiApplication, QColor
from PySide6.QtQuick import QQuickView
from PySide6.QtTest import QTest

root = Path(__file__).resolve().parents[2] / "modules/gui/qt"
src = (root / "player/qml/controlbarcontrols/BookmarkButton.qml").read_text()
components = src[src.index("        component Section:"):src.index("        contentItem: Flickable")]
components = components.replace("VLCStyle.", "skin.")
background = re.search(r"background: PlayerSurface \{(.*?)\n        }", src, re.S)[1]
background = background.replace("VLCStyle.", "skin.")

app = QGuiApplication([])
failures = []
def require(ok, detail):
    if not ok:
        failures.append(str(detail))

with TemporaryDirectory() as tmp:
    for case, bg, ink, secondary, hc, selected_ink in (
        ("dark", "#171717", "#ffffff", "#dddddd", False, "#111111"),
        ("light", "#f9f9f9", "#111111", "#333333", False, "#ffffff"),
        ("medium selected", "#ffffff", "#737373", "#333333", False, "#ffffff"),
        ("medium black", "#ffffff", "#767676", "#333333", False, "#000000"),
        ("HC", "#f9f9f9", "#111111", "#333333", True, "#231344"),
    ):
        path = Path(tmp) / (case.replace(" ", "-") + ".qml")
        path.write_text(f'''
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import "{(root / "style/qml").as_uri()}" as Skin
Rectangle {{
    width: 420; height: 170; color: "{bg}"
    Skin.PlayerSurfaceTokens {{
        id: tokens
        scale: 1; panelOpacity: 1; overlayOpacity: 1
        style: ({{glass: false, surfaceColor: "{bg}", followsOpacity: false,
                 primaryText: "{ink}", secondaryText: "{secondary}", noticeColor: "{bg}",
                 outline: 0, band: 0, displacement: 0, highlight: 0,
                 radius: 0, compactRadius: 0, optionFill: .1, optionHover: .2}})
    }}
    QtObject {{
        id: skin
        property var playerSurfaces: tokens
        property var playerBackdrop: null
        property bool playerPopoverHighContrast: {str(hc).lower()}
        property var playerPopoverContext: ({{fg: {{primary: "#ffee00"}}, bg: {{primary: "#231344"}}}})
        property color playerPopoverPrimaryText: playerPopoverHighContrast ? "#ffee00" : tokens.overlayText
        property color playerPopoverSecondaryText: playerPopoverHighContrast ? "#ffee00" : tokens.overlaySecondaryText
        property real margin_small: 8
        property real margin_xsmall: 3
        property real margin_xxsmall: 2
        property real fontSize_small: 24
        property real fontSize_normal: 24
        property real scale: 1
        property int pointerCursor: Qt.PointingHandCursor
        function dp(v, s) {{ return v*s }}
    }}
    {components}
    Skin.PlayerSurface {{
        anchors.fill: parent
        {background}
    }}
    ColumnLayout {{
        width: parent.width
        spacing: 0
        Section {{ text: "Chapters" }}
        Row {{ text: "Chapter one"; value: "00:30" }}
        Row {{ text: "Chapter two"; value: "01:20"; current: true }}
        Rectangle {{
            Layout.fillWidth: true; height: 40
            color: tokens.optionSelectedFill
            Text {{ anchors.centerIn: parent; text: "Selected chip"; font.pixelSize: 24; color: tokens.optionSelectedText }}
        }}
    }}
}}
''')
        view = QQuickView()
        view.setSource(QUrl.fromLocalFile(str(path)))
        assert view.status() == QQuickView.Ready, view.errors()
        view.show()
        QTest.qWait(120)
        image = view.grabWindow()
        assert not image.isNull()
        expected_bg = QColor("#231344" if hc else bg)
        expected_text = QColor("#ffee00" if hc else ink)
        expected_secondary = QColor("#ffee00" if hc else secondary)
        def count(color, x1, x2, y1, y2):
            return sum(image.pixelColor(x, y) == color
                       for x in range(x1, x2) for y in range(y1, y2))
        require(image.pixelColor(410, 165) == expected_bg, (case, "surface", image.pixelColor(410, 165).name(), expected_bg.name()))
        require(count(expected_secondary, 0, 200, 0, 30) >= 10, (case, "heading"))
        require(count(expected_text, 0, 250, 30, 65) >= 10, (case, "chapter name"))
        require(count(expected_secondary, 250, 415, 30, 65) >= 10, (case, "time"))
        require(count(QColor(selected_ink), 0, 250, 65, 100) >= 10, (case, "selected chapter"))
        require(count(QColor(selected_ink), 250, 415, 65, 100) >= 10, (case, "selected time"))
        chip_ink = QColor("#ffffff" if hc else selected_ink)
        require(count(chip_ink, 100, 310, 100, 145) >= 10, (case, "selected chip"))
        view.close()
assert not failures, "\n".join(failures)
print("Qt Quick Software bookmark and selected chip pixels passed")
