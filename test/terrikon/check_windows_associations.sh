#!/bin/sh
# Verify the Preferences/installer contract without changing shell defaults.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${ASSOCIATIONS_REPO:-$repo}
prefs="$src/modules/gui/qt/dialogs/preferences/simple_preferences.cpp"
installer="$src/extras/package/win32/NSIS/vlc.win32.nsi.in"
extensions="$src/extras/package/win32/NSIS/helpers/extensions.nsh"
# Preference control must not manage ProgIDs or write the registry itself.
python3 - "$prefs" "$installer" "$extensions" <<'PY'
from pathlib import Path
import re
import sys
prefs, installer, extensions = [Path(p).read_text() for p in sys.argv[1:]]
registration = re.search(r'WriteRegStr HKLM "Software\\RegisteredApplications" "([^"]+)" "([^"]+)"', installer)
assert registration and registration.groups() == ("Terrikon", r"Software\Clients\Media\Terrikon\Capabilities")
old_ids = re.findall(r'LaunchAdvancedAssociationUI\(L"([^"]+)"', prefs)
assert not old_ids, f"Preferences boots the wrong registered application: {old_ids}"
assert "LaunchAdvancedAssociationUI" in prefs and "registeredCopy(" in prefs
assert "HKEY_CLASSES_ROOT" not in prefs and "VLC.backup" not in prefs
unregister = extensions.split("Function un.RegisterExtension", 1)[1].split("FunctionEnd", 1)[0]
assert 'DeleteRegKey HKCR "$R0"' not in unregister
assert 'DeleteRegValue HKCR "$R0" ""' in unregister
assert '"Terrikon.backup"' in unregister
PY
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
${CXX:-c++} -std=c++17 -fPIC -I"$src/modules/gui/qt" \
    ${QT_CFLAGS:-$(pkg-config --cflags Qt6Core)} "$repo/test/terrikon/windows_associations.cpp" \
    ${QT_LIBS:-$(pkg-config --libs Qt6Core)} -o "$scratch/check"
"$scratch/check"
