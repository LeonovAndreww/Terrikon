#!/usr/bin/env python3
"""Render production player surface and popup text bindings (Qt Quick Software).

The media/player and palette provider are not built here. Supply deterministic
Day/Night/High Contrast palette values to the extracted QML bindings.
"""
import os
import re
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ["QT_QUICK_BACKEND"] = "software"
os.environ["QML_DISABLE_DISK_CACHE"] = "1"
from PySide6.QtCore import QUrl
from PySide6.QtGui import QGuiApplication, QColor
from PySide6.QtQuick import QQuickView
from PySide6.QtTest import QTest

repo = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
qml = repo / "modules/gui/qt"
audio = (qml / "player/qml/AudioPopover.qml").read_text()
tracks = (qml / "player/qml/TracksPopover.qml").read_text()
subtitle = (qml / "player/qml/SubtitleStyleSection.qml").read_text()
style = (qml / "style/qml/VLCStyle.qml").read_text()

def binding(src, pattern):
    return re.search(pattern, src, re.S).group(1).replace("VLCStyle.", "skin.")

audio_ink = binding(audio, r'text: qsTr\("Boost"\)\s*color: ([^\n]+)')
track_ink = binding(tracks, r'text: row.text\s*color: ([^\n]+)')
subtitle_ink = binding(subtitle, r'text: qsTr\("Subtitle style"\)\s*color: ([^\n]+)')
new = "playerPopoverPalette" in style
if new:
    luminance = re.search(r"function playerSurfaceLuminance\(.*?\n    }", style, re.S)[0]
    scheme = binding(style, r"readonly property SystemPalette playerPopoverPalette: SystemPalette \{\s*source: (.*?)\s*ctx:")
    scheme = scheme.replace("vlc_style.", "skin.").replace("ColorSchemeModel.", "schemes.")
    primary = binding(style, r"readonly property color playerPopoverPrimaryText: (.*?)\n    readonly")
    secondary = binding(style, r"readonly property color playerPopoverSecondaryText: (.*?)\n\n")
    for source in (audio, tracks):
        assert "palette: VLCStyle.playerPopoverPalette" in source
        assert "forceSolid: VLCStyle.playerPopoverHighContrast" in source
    assert "primaryText: VLCStyle.playerPopoverPrimaryText" in tracks
else:
    luminance = ""
    scheme = "applicationScheme"
    primary = "theme.fg.primary"
    secondary = "theme.fg.secondary"

app = QGuiApplication([])
failures = []
with TemporaryDirectory() as folder:
    for name, bg, ink, app_scheme, hc in (
        ("day-classic", "#171717", "#ffffff", 1, False),
        ("night-inverted", "#f9f9f9", "#111111", 2, False),
        ("high-contrast", "#171717", "#ffffff", 2, True),
    ):
        file = Path(folder) / (name + ".qml")
        surface = """
            forceSolid: skin.playerPopoverHighContrast
            solidFill: theme.bg.primary
            solidOutline: theme.fg.primary
        """ if new else ""
        file.write_text(f'''
import QtQuick
import "{(qml / "style/qml").as_uri()}" as Skin
Rectangle {{
    width: 300; height: 190; color: "{bg}"
    property var schemes: ({{System: 0, Day: 1, Night: 2}})
    property int applicationScheme: {app_scheme}
    property int controlScheme: {scheme}
    property var theme: ({{
        fg: {{
            primary: controlScheme === 0 ? "#ffee00" : controlScheme === 1 ? "#212121" : "#ffffff",
            secondary: controlScheme === 0 ? "#ffee00" : controlScheme === 1 ? "#212121" : "#ffffff"
        }},
        bg: {{ primary: controlScheme === 0 ? "#231344" : controlScheme === 1 ? "#ffffff" : "#171717" }}
    }})
    property var root: ({{colorContext: theme, primaryText: skin.playerPopoverPrimaryText}})
    QtObject {{
        id: skin
        {luminance}
        property bool playerPopoverHighContrast: {str(hc).lower()}
        property var playerSurfaces: actualTokens
        property var playerPopoverContext: theme
        property color playerPopoverPrimaryText: {primary}
        property color playerPopoverSecondaryText: {secondary}
    }}
    Skin.PlayerSurfaceTokens {{
        id: actualTokens
        scale: 1; panelOpacity: 1; overlayOpacity: 1
        style: ({{glass: false, surfaceColor: "{bg}", followsOpacity: false,
                 primaryText: "{ink}", secondaryText: "{ink}", noticeColor: "{bg}",
                 outline: 0, band: 0, displacement: 0, highlight: 0,
                 radius: 0, compactRadius: 0, optionFill: .1, optionHover: .2}})
    }}
    Skin.PlayerSurface {{ anchors.fill: parent; tokens: actualTokens; {surface} }}
    Text {{ x: 15; y: 15; text: "Boost"; font.pixelSize: 30; color: {audio_ink} }}
    Text {{ x: 15; y: 70; text: "Subtitles"; font.pixelSize: 30; color: {track_ink} }}
    Text {{ x: 15; y: 125; text: "Subtitle style"; font.pixelSize: 30; color: {subtitle_ink} }}
}}
''')
        view = QQuickView()
        view.setSource(QUrl.fromLocalFile(str(file)))
        assert view.status() == QQuickView.Ready, view.errors()
        view.show()
        QTest.qWait(160)
        image = view.grabWindow()
        assert not image.isNull()
        expected_bg = QColor("#231344" if hc else bg)
        expected_ink = QColor("#ffee00" if hc else ink)
        pixel = image.pixelColor(280, 175)
        if pixel != expected_bg:
            failures.append(f"{name}: background {pixel.name()} != {expected_bg.name()}")
        for title, y in (("audio", 15), ("tracks", 70), ("subtitle", 125)):
            # A genuinely rendered glyph must contain pixels of the intended
            # ink, not merely expose a property or an invisible Text item.
            matches = sum(image.pixelColor(x, yy) == expected_ink
                          for yy in range(y, y + 40) for x in range(12, 250))
            if matches < 10:
                failures.append(f"{name}: {title} has {matches} pixels of expected ink")
        view.close()
assert not failures, "\n".join(failures)
print("Qt Quick Software: all popup ink and surface cases rendered")
