#!/bin/sh
# Verify Explorer selection without spawning any process or changing search paths.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${EXPLORER_REPO:-$repo}
python3 - "$src/modules/gui/qt" <<'PY'
from pathlib import Path
import sys
root = Path(sys.argv[1])
expected = {
    "playlist/playlist_controller.cpp": 1,
    "terrikon/media_folders.cpp": 2,
    "terrikon/media_tools.cpp": 1,
}
for file, count in expected.items():
    source = (root / file).read_text()
    assert "explorer.exe" not in source.lower(), file
    assert source.count("startWindowsExplorer(") == count, file
assert "GetWindowsDirectoryW" in (root / "terrikon/windows_explorer.hpp").read_text()
PY
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
${CXX:-c++} -std=c++17 -fPIC -I"$src/modules/gui/qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} "$repo/test/terrikon/windows_explorer.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Core)} -o "$scratch/check"
"$scratch/check"
