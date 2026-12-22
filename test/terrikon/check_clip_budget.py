#!/usr/bin/env python3
"""Exercise the clip panel's budget bindings with a real Qt Quick SpinBox."""

import os
from pathlib import Path
import re
import sys
from tempfile import TemporaryDirectory

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ["QT_QUICK_BACKEND"] = "software"

from PySide6.QtCore import QPoint, Qt, QUrl
from PySide6.QtGui import QGuiApplication
from PySide6.QtQuick import QQuickItem, QQuickView
from PySide6.QtTest import QTest


def check(path):
    panel = path.read_text()
    preferred = re.search(r"(?m)^    property int targetMB:[^\n]+", panel)[0]
    effective = re.search(r"(?m)^    readonly property int _effectiveTargetMB:[^\n]+", panel)
    old_clamp = re.search(r"(?ms)^    on_OriginalMBChanged: {.*?^    }$", panel)
    export_bytes = re.search(r"(?m)^.*p\.targetBytes = ([^\n]+)$", panel)[1]
    spin = re.search(r"(?ms)^( +)Widgets\.SpinBoxExt:?[ ]*{(.*?)^\1}$", panel)[2]
    window = QQuickView()
    with TemporaryDirectory() as directory:
        fixture = Path(directory) / "Budget.qml"
        fixture.write_text(f"""
            import QtQuick
            import QtQuick.Templates as T
            Item {{
                id: root
                width: 180; height: 80
                property int _originalMB: 100
                property bool fitSize: false
                {preferred}
                {effective[0] if effective else ''}
                {old_clamp[0] if old_clamp else ''}
                readonly property real bytes: {export_bytes}

                T.SpinBox {{
                    objectName: "budget"
                    width: 100; height: 36
                    focusPolicy: Qt.StrongFocus
                    down.indicator: Rectangle {{ x: 60; width: 40; height: 36 }}
                    {spin}
                }}
            }}
        """)
        window.setSource(QUrl.fromLocalFile(str(fixture)))
        assert window.status() == QQuickView.Status.Ready, window.errors()

    window.show()
    assert QTest.qWaitForWindowExposed(window)
    root = window.rootObject()
    spinbox = root.findChild(QQuickItem, "budget")
    mib = 1024 * 1024
    assert spinbox.property("value") == 25 and root.property("bytes") == 25 * mib

    root.setProperty("_originalMB", 3)
    assert spinbox.property("value") == 3 and root.property("bytes") == 3 * mib
    root.setProperty("_originalMB", 100)
    assert spinbox.property("value") == 25 and root.property("bytes") == 25 * mib, "Short clip erased the selected limit"

    root.setProperty("_originalMB", 3)
    QTest.mouseClick(window, Qt.MouseButton.LeftButton, pos=QPoint(75, 15))
    assert root.property("fitSize"), "Editing the limit should select the Size preset"
    assert spinbox.property("value") == 2 and root.property("bytes") == 2 * mib
    root.setProperty("_originalMB", 100)
    assert spinbox.property("value") == 2 and root.property("bytes") == 2 * mib
    window.close()


if __name__ == "__main__":
    app = QGuiApplication([])
    panel = Path(__file__).resolve().parents[2] / "modules/gui/qt/player/qml/ClipPanel.qml"
    check(Path(sys.argv[1]) if len(sys.argv) > 1 else panel)
    print("PASS: short range temporarily caps the size; edits retain the selected limit")
