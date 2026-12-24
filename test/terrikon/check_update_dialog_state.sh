#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${UPDATE_DIALOG_REPO:-$repo}
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
python3 - "$src/modules/gui/qt/dialogs/help/help.cpp" "$scratch" <<'PY'
from pathlib import Path
import sys
source = Path(sys.argv[1]).read_text()
out = Path(sys.argv[2])
def extract(function, target):
    begin = source.index("    switch (m_model->updateStatus())", source.index("void UpdateDialog::" + function))
    depth = 0
    for end in range(source.index("{", begin), len(source)):
        depth += (source[end] == "{") - (source[end] == "}")
        if depth == 0:
            break
    (out / target).write_text(source[begin:end + 1] + "\n")
extract("updateUI", "update_ui.inc")
extract("checkOrDownload", "update_action.inc")
PY
${CXX:-c++} -fPIC -std=c++17 -Wall -Wextra -Werror -I"$scratch" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets)} \
    "$repo/test/terrikon/update_dialog_state.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Widgets)} -o "$scratch/check"
QT_QPA_PLATFORM=offscreen "$scratch/check"
