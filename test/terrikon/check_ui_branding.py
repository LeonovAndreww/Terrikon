#!/usr/bin/env python3
"""Check product-facing labels, without renaming VLC's protocol identity."""

import ast
import re
import sys
from pathlib import Path


root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
qt = "modules/gui/qt/"
labels = {
    "bin/winvlc.c": ["Terrikon could not start.", 'TEXT("Terrikon"),'],
    "src/config/help.c": ["Terrikon version %s (%s)", 'TEXT("Terrikon version ")'],
    qt + "dialogs/systray/systray.cpp": ["&Hide Terrikon in the taskbar", "Sho&w Terrikon"],
    qt + "dialogs/preferences/preferences.cpp": [
        "Terrikon needs to be restarted", "reset your Terrikon preferences?",
    ],
    qt + "dialogs/firstrun/firstrunwizard.cpp": [
        "<i>Terrikon</i>", "<i>Terrikon will automatically use light mode",
        "<i>Terrikon will use a classic layout",
    ],
    qt + "dialogs/firstrun/firstrunwizard.ui": [
        "Terrikon will automatically switch to dark mode", "Terrikon will use a modern layout",
    ],
    qt + "qt.cpp": ["control Terrikon", "Start Terrikon with:", "when Terrikon is minimized or hidden"],
}
for filename, expected in labels.items():
    source = (root / filename).read_text()
    for label in expected:
        assert label in source, (filename, label)
assert "Terrikon is a personal fork of VLC" in (root / "README.md").read_text()
assert 'libvlc_set_user_agent (vlc, "VLC media player", "VLC/"PACKAGE_VERSION)' in (
    root / "bin/winvlc.c"
).read_text()

entries = {}
for raw_id, raw_str in re.findall(
        r'(?m)^msgid ("[^\n]*"\n(?:"[^\n]*"\n)*)msgstr ("[^\n]*"(?:\n"[^\n]*")*)',
        (root / "po/ru.po").read_text()):
    msgid = "".join(ast.literal_eval(line) for line in raw_id.splitlines())
    translation = "".join(ast.literal_eval(line) for line in raw_str.splitlines())
    entries[msgid] = translation
for msgid in (
    "&Hide Terrikon in the taskbar",
    "Sho&w Terrikon",
    "Are you sure you want to reset your Terrikon preferences?",
    "<i>Terrikon will automatically use light mode</i>",
    "Start Terrikon with only a systray icon",
    "Terrikon version %s (%s)\n",
):
    assert entries.get(msgid), msgid
