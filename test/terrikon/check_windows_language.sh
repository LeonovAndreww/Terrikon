#!/bin/sh
# Check launcher and Qt wiring, and exercise migration with isolated stores.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${LANGUAGE_REPO:-$repo}
prefs="$src/modules/gui/qt/dialogs/preferences/simple_preferences.cpp"
launcher="$src/bin/winvlc.c"
if grep -F 'Software\\VideoLAN\\VLC' "$prefs" "$launcher"; then
    echo "Launcher or Preferences still uses the legacy language store directly" >&2
    exit 1
fi
grep -Fq 'terrikon_load_win_language' "$prefs"
grep -Fq 'terrikon_load_win_language' "$launcher"
grep -Fq 'saveWindowsLanguage(QStringLiteral("auto"))' "$src/modules/gui/qt/dialogs/preferences/preferences.cpp"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
${CC:-cc} -std=c11 -Wall -Wextra -Werror -I"$src/include" \
    "$repo/test/terrikon/windows_language.c" -o "$scratch/check"
"$scratch/check"
