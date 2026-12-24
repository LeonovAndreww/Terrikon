#!/usr/bin/env python3
"""Every Terrikon text must reach the translators, and Russian must have it."""

import re
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
qt = root / "modules/gui/qt"
subprocess.run([sys.executable, qt / "scripts/gen_marked_strings.py", "--check"], check=True)

listed = {line for line in (root / "po/POTFILES.in").read_text().splitlines() if not line.startswith("#")}
assert "modules/gui/qt/terrikon/marked_strings.h" in listed
for folder in ("terrikon", "style"):
    for path in (qt / folder).rglob("*"):
        if path.suffix in (".cpp", ".hpp", ".qml") and re.search(r'\b(qtr|qsTr|N_)\(\s*"', path.read_text(encoding="utf-8")):
            assert str(path.relative_to(root)) in listed, f"{path} is not in POTFILES.in"

literal = r'"(?:\\.|[^"\\\n])*"'
entries = dict(re.findall(rf"(?m)^msgid ({literal})\nmsgstr ({literal})$", (root / "po/ru.po").read_text(encoding="utf-8")))
for name in ("terrikon/smart_clip.cpp", "style/surface_style.cpp", "style/surface_style_registry.cpp"):
    for text in re.findall(rf"\bqtr\(({literal})\)", (qt / name).read_text(encoding="utf-8")):
        assert entries.get(text, '""') != '""', f"{name}: no Russian text for {text}"
marked = (qt / "terrikon/marked_strings.h").read_text(encoding="utf-8")
for text in re.findall(rf"^N_\(({literal})\)$", marked[marked.index("JSON files"):], re.M):
    assert entries.get(text, '""') != '""', f"no Russian text for {text}"
