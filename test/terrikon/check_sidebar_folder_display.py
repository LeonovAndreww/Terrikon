#!/usr/bin/env python3
"""Apply the actual sidebar label/tooltip expressions to Qt's display role."""
import os
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("QT_QUICK_BACKEND", "software")
from PySide6.QtCore import QDir, QUrl
from PySide6.QtGui import QGuiApplication
from PySide6.QtQml import QQmlComponent, QQmlEngine

root = Path(__file__).resolve().parents[2]
src = (root / "modules/gui/qt/maininterface/qml/SideNavigationPane.qml").read_text()
start = src.index("readonly property string _name:")
end = src.index("\n\n", start)
name = src[start:end]
start = src.index("T.ToolTip.text:", end)
tip = src[start:src.index("\n", start)]

app = QGuiApplication([])
engine = QQmlEngine()
component = QQmlComponent(engine)
component.setData(f'''
import QtQuick
import QtQuick.Templates as T
Item {{
    required property var display_url
    {name}
    {tip}
    readonly property string actualTooltip: T.ToolTip.text
}}
'''.encode(), QUrl())
assert component.isReady(), component.errors()

# Same Qt URL conversion and display flags as MLFoldersBaseModel::data()
# and urlToDisplayString(), not an already-decoded synthetic URI.
flags = QUrl.ComponentFormattingOption(
    (QUrl.RemovePassword | QUrl.PreferLocalFile | QUrl.NormalizePathSegments).value
)
def display_role(mrl):
    url = QUrl.fromUserInput(mrl)
    assert url.isValid()
    result = url.toDisplayString(flags)
    return QDir.toNativeSeparators(result) if url.isLocalFile() else result

cases = []
for leaf in ["ordinary folder", "literal 100%", "literal%20", "literal%2F", "Русский #100%"]:
    path = "/tmp/" + leaf
    role = display_role(QUrl.fromLocalFile(path).toString(QUrl.FullyEncoded))
    cases.append((role, leaf, path))

# Remote namespace may intentionally retain encoded reserved characters.
for encoded, expected in [("folder%20name", "folder name"),
                          ("literal%2520", "literal%2520"),
                          ("percent%25", "percent%25"),
                          ("path%2Fname", "path%2Fname")]:
    role = display_role("smb://server/share/" + encoded)
    cases.append((role, expected, "smb://server/share/" + expected))

# QDir's Windows native separators and trailing separator handling.
win = r"C:\Videos\folder%20" + "\\"
cases.append((win, "folder%20", win))

failures = []
for role, expected_name, expected_tip in cases:
    item = component.createWithInitialProperties({"display_url": role})
    assert item, component.errors()
    actual = (item.property("_name"), item.property("actualTooltip"))
    expected = (expected_name, expected_tip)
    if actual != expected:
        failures.append(f"{role!r}: {actual!r} != {expected!r}")
    item.deleteLater()
assert not failures, "\n".join(failures)
print("Sidebar display names and tooltips preserve the model's display role")
