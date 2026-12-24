#!/bin/sh
# Build the setup around a small stand-in payload and run it in a disposable
# Wine prefix. Needs makensis, Wine and the MinGW-w64 x64 compiler.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
nsis="$repo/extras/package/win32/NSIS"
scratch=$(mktemp -d)
export WINEPREFIX="$scratch/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml="
trap 'wineserver -k 2>/dev/null || :; rm -rf "$scratch"' EXIT
trap 'exit 1' HUP INT TERM
CC=${CC:-x86_64-w64-mingw32-gcc}

fail() { echo "FAIL: $*" >&2; exit 1; }

# A payload of a few files is enough: the script around it is the real one.
stage="$scratch/stage"
mkdir -p "$stage/NSIS" "$stage/plugins/codec" "$stage/plugins/video_output" \
    "$stage/locale/ru/LC_MESSAGES" "$stage/hrtfs" "$stage/lua/playlist" "$stage/skins"
cp -r "$nsis/languages" "$nsis/helpers" "$stage/"
cp "$nsis/nsProcess.nsh" "$nsis/vlc_branding.bmp" "$stage/NSIS/"
cp "$repo/share/icons/vlc.ico" "$stage/"
$CC "$nsis/nsProcess/nsProcess.c" "$nsis/nsProcess/nsis/pluginapi.c" -shared \
    -o "$stage/NSIS/nsProcess.dll" -static-libgcc -D_WIN32_IE=0x0601 -D_UNICODE=1 -DUNICODE=1
cat >"$scratch/stub.c" <<'STUB'
int main(void) { return 0; }
STUB
$CC "$scratch/stub.c" -o "$stage/terrikon.exe"
cp "$stage/terrikon.exe" "$stage/vlc-preparser.exe"
cp "$stage/terrikon.exe" "$stage/vlc-cache-gen.exe"
for file in COPYING.txt README.txt libvlc.dll plugins/codec/libavcodec_plugin.dll \
    plugins/video_output/libdirect3d11_plugin.dll \
    plugins/video_output/libvk_win32_plugin.dll locale/ru/LC_MESSAGES/vlc.mo \
    hrtfs/a.sofa lua/playlist/cue.luac skins/default.vlt; do
    echo "new $file" >"$stage/$file"
done
echo symbols >"$stage/plugins/codec/libavcodec_plugin.pdb"

build() # variant version
{
    sed -e "s/@TERRIKON_PACKAGE_VARIANT@/$1/g" -e 's/@PROGRAMFILES@/PROGRAMFILES64/g' \
        -e 's/@VERSION@/0/g' -e 's/@VERSION_M[A-Z]*@/0/g' \
        -e 's/@HAVE_WIN64_FALSE@/;/g' -e 's/@HAVE_ARM64_TRUE@/;/g' \
        -e 's/@[A-Z0-9_]*_TRUE@//g' -e 's/@HAVE_ARM64_FALSE@//g' \
        "$nsis/vlc.win32.nsi.in" >"$stage/vlc.win32.nsi"
    makensis -V2 "-DTERRIKON_VERSION=$2" "$stage/vlc.win32.nsi" >"$scratch/makensis.log" 2>&1 \
        || { cat "$scratch/makensis.log" >&2; exit 1; }
    mv "$scratch/Terrikon-$2-win64-$1-setup.exe" "$scratch/$1.exe"
}

app="$WINEPREFIX/drive_c/Program Files/Terrikon"
run() { status=0; timeout 120 wine "$@" </dev/null >"$scratch/run.log" 2>&1 || status=$?; wineserver -w; }

# The state left by a terrikon.7 setup: its log names every matching file,
# including the ones the user had added.
old_installation()
{
    rm -rf "$app"
    mkdir -p "$app/plugins/codec" "$app/plugins/video_output" "$app/lua/playlist" "$app/lua/empty"
    : >"$app/uninstall.log"
    for file in terrikon.exe README.txt vlc-help.txt notes.txt 'plugins\codec\librav1e_plugin.dll' \
        'plugins\video_output\libplacebo_plugin.dll' 'lua\playlist\cue.luac' \
        'lua\playlist\mpora.luac' 'lua\playlist\mine.lua'; do
        echo old >"$app/$(printf %s "$file" | tr '\\' /)"
        printf '%s\r\n' "$file" >>"$app/uninstall.log"
    done
    # The name of a user's file outside the ANSI code page
    printf 'lua\\playlist\\????.lua\r\n' >>"$app/uninstall.log"
    echo old >"$app/uninstall.exe"
    echo mine >"$app/lua/playlist/unlogged.lua"
    for value in "InstallDir=C:\\Program Files\\Terrikon" "Version=4.0.0-terrikon.7"; do
        run reg add 'HKLM\Software\Terrikon' /reg:64 /f /v "${value%%=*}" /d "${value#*=}"
        test "$status" = 0 || fail 'cannot write the registry'
    done
}
present() { for file; do test -e "$app/$file" || fail "missing: $file"; done; }
absent() { for file; do test ! -e "$app/$file" || fail "not removed: $file"; done; }
version()
{
    run reg query 'HKLM\Software\Terrikon' /reg:64 /v Version
    grep -q "4.0.0-terrikon.$1" "$scratch/run.log" || fail "registered version is not .$1"
}

run wineboot -i
build normal 4.0.0-terrikon.8
rm "$stage/plugins/video_output/libvk_win32_plugin.dll"
build legacy 4.0.0-terrikon.8

echo 'A manual /S installation over terrikon.7'
old_installation
run "$scratch/normal.exe" /S
test "$status" = 0 || fail "exit code $status"
version 8
absent vlc-help.txt lua/playlist/mpora.luac lua/empty plugins/codec/librav1e_plugin.dll \
    plugins/video_output/libplacebo_plugin.dll plugins/codec/libavcodec_plugin.pdb
present notes.txt lua/playlist/mine.lua lua/playlist/unlogged.lua Documentation.url \
    plugins/video_output/libdirect3d11_plugin.dll \
    plugins/video_output/libvk_win32_plugin.dll locale/ru/LC_MESSAGES/vlc.mo hrtfs/a.sofa skins/default.vlt
grep -q '^new' "$app/README.txt" || fail 'README.txt was not replaced'
! grep -q 'mine\|notes' "$app/uninstall.log" || fail "the user's files are recorded"
cp "$app/uninstall.log" "$scratch/first.log"

echo 'The other variant of the same version'
echo mine >"$app/plugins/codec/libmine_plugin.dll"
echo mine >"$app/more.txt"
run "$scratch/legacy.exe" /S
test "$status" = 0 || fail "exit code $status"
absent plugins/video_output/libvk_win32_plugin.dll
present plugins/codec/libavcodec_plugin.dll plugins/codec/libmine_plugin.dll more.txt
grep -v libvk_win32 "$scratch/first.log" | cmp - "$app/uninstall.log"

echo 'Uninstallation'
run "$app/uninstall.exe" /S '_?=C:\Program Files\Terrikon'
test "$status" = 0 || fail "exit code $status"
rm -f "$app/uninstall.exe" # cannot remove itself when run in place
(cd "$app" && find . -type f | LC_ALL=C sort) >"$scratch/kept"
printf '%s\n' ./lua/playlist/mine.lua ./lua/playlist/unlogged.lua ./more.txt ./notes.txt \
    ./plugins/codec/libmine_plugin.dll | cmp - "$scratch/kept" || { cat "$scratch/kept"; exit 1; }

#MORE
echo 'Windows setup passed'
