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
#include <stdio.h>
int main(void) { return fopen("C:\\started", "w") == NULL; }
STUB
$CC "$scratch/stub.c" -o "$stage/terrikon.exe"
cp "$stage/terrikon.exe" "$stage/vlc-preparser.exe"
# Without a plugin cache the player only starts more slowly.
echo 'int main(void) { return 3; }' >"$scratch/stub.c"
$CC "$scratch/stub.c" -o "$stage/vlc-cache-gen.exe"
# Keep a file open like a scanner or a hung process, or answer a message box.
cat >"$scratch/helper.c" <<'HELPER'
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
static BOOL CALLBACK print_text(HWND window, LPARAM unused)
{
    char text[1024];
    (void)unused;
    if (SendMessageA(window, WM_GETTEXT, sizeof(text), (LPARAM)text) > 0)
        puts(text);
    return TRUE;
}
/* Go through the pages: pick an entry of a list, choose an option, press the
 * default button (in the uninstaller the one given) until setup has ended. */
static const char *option;
static int list_entry, button;
static BOOL CALLBACK choose(HWND window, LPARAM unused)
{
    char text[256] = "", name[32];
    (void)unused;
    GetClassNameA(window, name, sizeof(name));
    GetWindowTextA(GetParent(window), text, sizeof(text));
    if (!strcmp(name, "ComboBox") && !strcmp(text, "Terrikon"))
        SendMessageA(window, CB_SETCURSEL, list_entry, 0);
    text[0] = 0;
    SendMessageA(window, WM_GETTEXT, sizeof(text), (LPARAM)text);
    if (!strcmp(name, "Button") && IsWindowVisible(window) && !strcmp(text, option))
        SendMessageA(window, BM_CLICK, 0, 0);
    return TRUE;
}
static BOOL CALLBACK go_on(HWND window, LPARAM unused)
{
    char name[32], title[64] = "";
    (void)unused;
    GetClassNameA(window, name, sizeof(name));
    GetWindowTextA(window, title, sizeof(title));
    HWND next = GetDlgItem(window, strstr(title, "Uninstall") ? button : 1);
    if (!next && GetDlgItem(window, IDRETRY)) /* a message box: stop */
        next = GetDlgItem(window, IDCANCEL);
    if (!strcmp(name, "#32770") && IsWindowVisible(window) && next && IsWindowEnabled(next))
    {
        printf("%s\n", title);
        Sleep(300); /* the page may still be in the making */
        EnumChildWindows(window, choose, 0);
        EnumChildWindows(window, print_text, 0);
        fflush(stdout);
        PostMessageA(next, BM_CLICK, 0, 0);
    }
    return TRUE;
}
int main(int argc, char **argv)
{
    if (strstr(argv[0], "explorer.exe"))
    {
        FILE *opened = fopen("C:\\opened.txt", "a");
        fprintf(opened, "%s\n", argc > 1 ? argv[1] : "");
        return fclose(opened);
    }
    if (argc == 5 && !strcmp(argv[1], "pages"))
    {
        option = argv[2];
        list_entry = atoi(argv[3]);
        button = atoi(argv[4]);
        for (;; Sleep(700))
            EnumWindows(go_on, 0);
    }
    if (argc == 4 && !strcmp(argv[1], "hold"))
    {
        HANDLE file = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (file == INVALID_HANDLE_VALUE)
            return 1;
        puts("held");
        fflush(stdout);
        while (GetFileAttributesA(argv[3]) == INVALID_FILE_ATTRIBUTES)
            Sleep(50);
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "lock")) /* reading it fails after a few lines */
    {
        HANDLE file = CreateFileA(argv[2], GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        if (file == INVALID_HANDLE_VALUE || !LockFile(file, 60, 0, 0x10000, 0))
            return 1;
        puts("held");
        fflush(stdout);
        while (GetFileAttributesA(argv[3]) == INVALID_FILE_ATTRIBUTES)
            Sleep(50);
        return 0;
    }
    for (int i = 0; i < 1200; ++i, Sleep(50))
    {
        HWND box = FindWindowA("#32770", "Terrikon Setup");
        if (box && GetDlgItem(box, atoi(argv[1])))
        {
            EnumChildWindows(box, print_text, 0);
            PostMessageA(box, WM_COMMAND, atoi(argv[1]), 0);
            return 0;
        }
    }
    return 1;
}
HELPER
$CC "$scratch/helper.c" -o "$scratch/helper.exe"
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
run() { status=0; timeout 120 wine "$@" </dev/null >"$scratch/run.log" 2>&1 || status=$?; }
hold() # file
{
    rm -f "$WINEPREFIX/drive_c/release" "$scratch/held"
    wine "$scratch/helper.exe" hold "$1" 'C:\release' >"$scratch/held" 2>/dev/null &
    until grep -q held "$scratch/held"; do sleep 0.1; done
}
release() { touch "$WINEPREFIX/drive_c/release"; }
answer() # button
{
    timeout 120 wine "$scratch/helper.exe" "$1" >"$scratch/box" 2>/dev/null || fail 'no message box'
}

# The state left by a terrikon.7 setup: its log names every matching file,
# including the ones the user had added.
old_installation()
{
    rm -rf "$app"
    mkdir -p "$app/plugins/codec" "$app/plugins/video_output" "$app/lua/playlist" "$app/lua/empty"
    : >"$app/uninstall.log"
    for file in terrikon.exe README.txt 'plugins\codec\libavcodec_plugin.dll' \
        vlc-help.txt notes.txt 'plugins\codec\librav1e_plugin.dll' \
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
# Message boxes without a display
run reg add 'HKCU\Software\Wine\Drivers' /f /v Graphics /d null
build normal 4.0.0-terrikon.8
rm "$stage/plugins/video_output/libvk_win32_plugin.dll"
build legacy 4.0.0-terrikon.8

echo 'A manual /S installation over terrikon.7'
old_installation
run "$scratch/normal.exe" /S
test "$status" = 0 || fail "exit code $status"
version 8
absent vlc-help.txt lua/playlist/mpora.luac plugins/codec/librav1e_plugin.dll \
    plugins/video_output/libplacebo_plugin.dll plugins/codec/libavcodec_plugin.pdb
present notes.txt lua/playlist/mine.lua lua/playlist/unlogged.lua lua/empty Documentation.url \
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
# Neither a changed log nor a linked folder leads outside the installation.
echo mine >"$WINEPREFIX/drive_c/outside.txt"
sed "s/^;end/..\\\\..\\\\outside.txt\r\n*.txt\r\n&/" "$app/uninstall.log" >"$scratch/log"
cat "$scratch/log" >"$app/uninstall.log"
grep -q '^\.\.\\\.\.\\outside.txt' "$app/uninstall.log" || fail 'the log was not changed'
mv "$app/locale" "$WINEPREFIX/drive_c/elsewhere"
ln -s "$WINEPREFIX/drive_c/elsewhere" "$app/locale" # Wine shows it as a junction
run "$app/uninstall.exe" /S
test "$status" = 0 || fail "exit code $status"
wineserver -w # it goes on in a copy of itself
present lua/empty locale/ru/LC_MESSAGES
absent locale/ru/LC_MESSAGES/vlc.mo hrtfs skins
test -e "$WINEPREFIX/drive_c/outside.txt" || fail 'a file outside the folder was deleted'
rm "$app/locale"
(cd "$app" && find . -type f | LC_ALL=C sort) >"$scratch/kept"
printf '%s\n' ./lua/playlist/mine.lua ./lua/playlist/unlogged.lua ./more.txt ./notes.txt \
    ./plugins/codec/libmine_plugin.dll | cmp - "$scratch/kept" || { cat "$scratch/kept"; exit 1; }

checksums() { (cd "$app" && find . -type f -exec md5sum {} + | sort -k2); }

echo 'An installation is not touched while one of its files is in use'
old_installation
checksums >"$scratch/before"
hold 'C:\Program Files\Terrikon\plugins\codec\libavcodec_plugin.dll'
run "$scratch/normal.exe" /S
test "$status" = 2 || fail "exit code $status"
checksums | cmp - "$scratch/before"
answer 2 & answering=$!
run "$scratch/normal.exe" /update
test "$status" = 2 || fail "exit code $status"
wait "$answering"
grep -q libavcodec_plugin "$scratch/box" || fail 'the message does not name the file'
checksums | cmp - "$scratch/before"
version 7

echo 'The in-app update goes on once the file is free'
chmod a-w "$app/README.txt"
(sleep 6; release; answer 4) & answering=$!
run "$scratch/normal.exe" /update
wait "$answering" || fail 'the update did not ask'
test "$status" = 0 || fail "exit code $status"
version 8
absent vlc-help.txt plugins/codec/librav1e_plugin.dll
present notes.txt lua/playlist/mine.lua
grep -q '^new' "$app/README.txt" || fail 'README.txt was not replaced'
for i in 1 2 3 4 5 6 7 8 9 10; do test -e "$WINEPREFIX/drive_c/started" || sleep 1; done
test -e "$WINEPREFIX/drive_c/started" || fail 'the player was not opened after the update'
test "$(wc -c <"$app/uninstall.exe")" -gt 1000 || fail 'the uninstaller was not replaced'

echo 'A second Terrikon window does not stop the update silently'
mkdir "$scratch/other"
cp "$scratch/helper.exe" "$scratch/other/terrikon.exe"
old_installation
rm "$WINEPREFIX/drive_c/release"
wine "$scratch/other/terrikon.exe" hold 'C:\Program Files\Terrikon\notes.txt' 'C:\release' >/dev/null 2>&1 &
run "$scratch/normal.exe" /S
test "$status" = 2 || fail "exit code $status"
version 7
(sleep 40; release; answer 4) & answering=$!
run "$scratch/normal.exe" /update
wait "$answering" || fail 'the update did not ask'
test "$status" = 0 || fail "exit code $status"
version 8

echo 'The folder of another program is refused'
other="$WINEPREFIX/drive_c/Other"
mkdir "$other"
install_other() # as a first installation, into the folder given with /D
{
    run reg delete 'HKLM\Software\Terrikon' /reg:64 /f
    run "$scratch/normal.exe" /S '/D=C:\Other'
}
echo vlc >"$other/libvlc.dll"
echo vlc >"$other/uninstall.exe"
install_other
test "$status" = 2 || fail "exit code $status"
test "$(cat "$other/libvlc.dll" "$other/uninstall.exe" | uniq)" = vlc || fail 'its files were replaced'
test "$(ls "$other" | wc -l)" = 2 || fail 'files were added'
# Terrikon itself can be repaired without its registration, also when only
# the log of an interrupted installation is there.
for file in terrikon.exe uninstall.log; do
    rm -rf "$other"
    mkdir "$other"
    printf ';Terrikon setup files\r\n' >"$other/$file"
    echo old >"$other/libvlc.dll"
    install_other
    test "$status" = 0 || fail "exit code $status"
    grep -q '^new' "$other/libvlc.dll" || fail 'the folder was not repaired'
done
# Nor is it a strange folder when the uninstaller could not delete a file.
hold 'C:\Other\libvlc.dll'
run "$other/uninstall.exe" /S
i=0
while test -e "$other/README.txt" -o -e "$other/uninstall.exe" && test $i -lt 40; do sleep 0.5; i=$((i + 1)); done
test -e "$other/libvlc.dll" && test -e "$other/uninstall.log" || fail 'the log was not kept'
release
wait
install_other
test "$status" = 0 || fail "exit code $status"
run reg delete 'HKLM\Software\Terrikon' /reg:64 /f

echo 'The folder given with /D is used for a first installation only'
rm -rf "$other" "$app"
install_other
test "$status" = 0 || fail "exit code $status"
test -e "$other/uninstall.exe" && test ! -e "$app" || fail 'the folder was not used'
run reg query 'HKLM\Software\Terrikon' /reg:64 /v InstallDir
grep -q 'C:\\Other' "$scratch/run.log" || fail 'the folder was not registered'
echo old >"$other/README.txt"
echo old >"$other/libvlc.dll"
hold 'C:\Other\libvlc.dll'
install_other
test "$status" = 2 || fail "exit code $status"
grep -q '^old' "$other/README.txt" || fail 'files were replaced'
release
wait
install_other
for arguments in /S /update; do
    run reg add 'HKLM\Software\Terrikon' /reg:64 /f /v Version /d 4.0.0-terrikon.7
    run "$scratch/normal.exe" "$arguments" '/D=C:\Third'
    test "$status" = 0 || fail "exit code $status"
    test ! -e "$WINEPREFIX/drive_c/Third" || fail 'a second copy was installed'
    version 8
done
# A registered folder that is gone, also with its drive, is no installation.
for gone in 'C:\Other' 'Q:\Gone'; do
    rm -rf "$other" "$WINEPREFIX/drive_c/Third"
    run reg add 'HKLM\Software\Terrikon' /reg:64 /f /v InstallDir /d "$gone"
    run "$scratch/normal.exe" /S '/D=C:\Third'
    test "$status" = 0 || fail "exit code $status"
    test -e "$WINEPREFIX/drive_c/Third/uninstall.exe" && test ! -e "$other" || fail "/D was ignored for $gone"
done
run "$WINEPREFIX/drive_c/Third/uninstall.exe" /S
wineserver -w

echo 'A refused update is shown, also to clients that pass /S'
old_installation
run reg add 'HKLM\Software\Terrikon' /reg:64 /f /v PackageVariant /d legacy
run "$scratch/normal.exe" /S /update '/D=C:\Terrikon' & refused=$!
answer 1 # OK
grep -q legacy "$scratch/box" || fail 'the message does not name the package'
wait "$refused"
version 7
test -e "$app/vlc-help.txt" || fail 'a refused update changed files'

echo 'Files are checked and removed without a log too'
old_installation
rm "$app/uninstall.log"
checksums >"$scratch/before"
hold 'C:\Program Files\Terrikon\plugins\codec\libavcodec_plugin.dll'
run "$scratch/normal.exe" /S
test "$status" = 2 || fail "exit code $status"
checksums | cmp - "$scratch/before"
release
run "$scratch/normal.exe" /S
test "$status" = 0 || fail "exit code $status"
absent vlc-help.txt plugins/codec/librav1e_plugin.dll
present notes.txt lua/playlist/mine.lua

echo 'Nothing but the own files is left after a removal'
rm -rf "$app"
run reg delete 'HKLM\Software\Terrikon' /reg:64 /f
for i in 1 2 3; do
    mkdir -p "$app"
    echo old >"$app/libvlc.dll" # could not be deleted by an earlier removal
    run "$scratch/normal.exe" /S
    test "$status" = 0 || fail "exit code $status"
    run "$app/uninstall.exe" /S
    wineserver -w
    # Under load Wine can keep the file of an ended process in use.
    test ! -e "$app" || test "$(ls "$app" | tr '\n' ' ')" = 'uninstall.exe uninstall.log ' \
        || { ls "$app"; fail 'files are left'; }
done
run "$scratch/normal.exe" /S
test "$status" = 0 || fail "exit code $status"

echo 'The uninstaller waits for the player to be closed'
hold_player()
{
    rm -f "$WINEPREFIX/drive_c/release"
    wine "$scratch/other/terrikon.exe" hold "C:\\windows\\win.ini" 'C:\release' >/dev/null 2>&1 & player=$!
    sleep 2
}
hold_player
run "$app/uninstall.exe" /S
sleep 5
present terrikon.exe uninstall.exe uninstall.log
version 8
release
wait "$player" || :

pages() # option, list entry, button; the setup to run
{
    timeout 100 wine "$scratch/helper.exe" pages "$1" "$2" "$3" >"$scratch/pages" 2>/dev/null & pressing=$!
    shift 3
    run "$@"
    kill "$pressing" 2>/dev/null || :
    wait "$pressing" 2>/dev/null || :
}

echo 'Uninstall Terrikon, chosen in the setup of the same version'
pages 'Uninstall Terrikon' 0 2 "$scratch/normal.exe" # Cancel in the uninstaller's window
present uninstall.exe terrikon.exe
pages 'Uninstall Terrikon' 0 1 "$scratch/normal.exe"
grep -q '%LOCALAPPDATA%' "$scratch/pages" || fail 'the uninstaller did not start'
test ! -e "$app" || { ls -R "$app"; fail 'Terrikon was not removed'; }

saved_language()
{
    run reg query 'HKCU\Software\Terrikon' /v Lang
    sed -n 's/.*Lang *REG_SZ *//p' "$scratch/run.log" | tr -d '\r'
}

echo 'The language chosen before the first installation is the one of the player'
test -z "$(saved_language)" || fail 'a language is already saved'
pages '' 2 1 "$scratch/normal.exe"
test "$status" = 0 || fail "exit code $status"
version 8
test "$(saved_language)" = ru || fail 'the language was not saved'

echo 'FFmpeg and yt-dlp are chosen separately'
memento='HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\Terrikon'
machine() # value
{
    run reg query 'HKLM\Software\Terrikon' /reg:64 /v "$1"
    sed -n "s/.*$1 *REG_SZ *//p" "$scratch/run.log" | tr -d '\r'
}
silent() # switches
{
    run "$scratch/normal.exe" /S "$@"
    test "$status" = 0 || fail "exit code $status"
}
# Wine may lack the Windows tools that the download needs.
for tool in curl tar; do
    cp "$scratch/helper.exe" "$WINEPREFIX/drive_c/windows/system32/$tool.exe"
done
silent /FFMPEG=1 /YTDLP=1
test "$(machine InstallComponents)" = 1 || fail 'both'
silent /YTDLP=0
test "$(machine InstallComponents)" = ffmpeg || fail 'FFmpeg alone'
silent # keeps the choice
test "$(machine InstallComponents)" = ffmpeg || fail 'the choice was not kept'
silent /FFMPEG=0 /YTDLP=1
test "$(machine InstallComponents)" = yt-dlp || fail 'yt-dlp alone'
# The one box of an earlier setup stands for both.
for old in 0 1; do
    run reg add "$memento" /reg:64 /f /v MementoSection_SEC09 /t REG_DWORD /d $old
    test "$status" = 0 || fail 'cannot write the registry'
    run reg delete "$memento" /reg:64 /f /v MementoSection_SEC10
    test "$status" = 0 || fail 'the choice is not saved under this name'
    silent
    test "$(machine InstallComponents)" = $old || fail "one box, $old"
done

echo 'The update check is a default, written only if somebody was asked'
run "$app/uninstall.exe" /S
wineserver -w
silent
test -z "$(machine UpdateCheck)" || fail 'nobody was asked'
silent /CHECKUPDATES=0
test "$(machine UpdateCheck)" = 0 || fail 'the switch was ignored'
silent
test "$(machine UpdateCheck)" = 0 || fail 'the choice was not kept'
run "$app/uninstall.exe" /S
wineserver -w
pages '' 0 1 "$scratch/normal.exe"
test "$(machine UpdateCheck)" = 1 || fail 'the page with the choice was shown'

echo 'The last page offers to choose the default player in Windows'
cp "$scratch/helper.exe" "$WINEPREFIX/drive_c/windows/explorer.exe"
opened="$WINEPREFIX/drive_c/opened.txt"
first_installation() # option
{
    run "$app/uninstall.exe" /S
    wineserver -w
    rm -f "$opened"
    pages "$1" 0 1 "$scratch/legacy.exe"
    test "$status" = 0 || fail "exit code $status"
    sleep 5
}
choice='Choose the default player in Windows settings'
first_installation ''
! grep -q ms-settings "$opened" || fail 'it is ticked'
first_installation "$choice"
grep -q '^ms-settings:defaultapps' "$opened" || { cat "$scratch/pages" "$opened"; fail 'the settings were not opened'; }
run reg add 'HKCU\Software\Wine' /f /v Version /d win7
wineserver -w
first_installation "$choice"
! grep -q ms-settings "$opened" || fail 'offered on Windows 7'
run reg delete 'HKCU\Software\Wine' /f /v Version
wineserver -w

echo 'The uninstaller says that nothing is removed while the player is open'
hold_player
timeout 100 wine "$scratch/helper.exe" pages '' 0 1 >"$scratch/pages" 2>/dev/null & pressing=$!
run "$app/uninstall.exe"
i=0
until grep -q 'Nothing has been removed yet' "$scratch/pages" || test $i = 60; do sleep 0.5; i=$((i + 1)); done
sleep 2
kill "$pressing" 2>/dev/null || :
wait "$pressing" 2>/dev/null || :
release
wait "$player" || :
grep -q 'Nothing has been removed yet' "$scratch/pages" || { cat "$scratch/pages"; fail 'no message'; }
present terrikon.exe uninstall.exe uninstall.log

echo 'Another program in the default folder is refused as well'
run "$app/uninstall.exe" /S
wineserver -w
for program in vlc.exe player.exe; do
for library in libvlc.dll other.dll; do
    rm -rf "$app"
    mkdir "$app"
    echo theirs >"$app/$program"
    echo theirs >"$app/$library"
    run "$scratch/normal.exe" /S
    test "$status" = 2 || fail "exit code $status with $program"
    test "$(cat "$app"/* | uniq)" = theirs || fail 'its files were replaced'
    test "$(ls "$app" | wc -l)" = 2 || fail 'files were added'
done
done
# Files that an old uninstaller left, and documents of the user
for file in libvlc.dll uninstall.exe vlc-cache-gen.exe notes.txt; do
    rm -rf "$app"
    mkdir -p "$app/papers"
    echo old >"$app/$file"
    run "$scratch/normal.exe" /S
    test "$status" = 0 || fail "exit code $status with $file"
    present terrikon.exe papers
done

echo 'A plugin left by an incomplete removal does not stay in the other variant'
run "$scratch/normal.exe" /S
echo mine >"$app/plugins/codec/libmine_plugin.dll"
hold 'C:\Program Files\Terrikon\plugins\video_output\libvk_win32_plugin.dll'
run "$app/uninstall.exe" /S
i=0
while test -e "$app/uninstall.exe" && test $i -lt 40; do sleep 0.5; i=$((i + 1)); done
sleep 1
present plugins/video_output/libvk_win32_plugin.dll
release
wait
run "$scratch/legacy.exe" /S
test "$status" = 0 || fail "exit code $status"
absent plugins/video_output/libvk_win32_plugin.dll
present plugins/codec/libmine_plugin.dll
rm "$app/plugins/codec/libmine_plugin.dll"

echo 'A log that cannot be read to its end does not leave the program behind'
for damage in lock cut lost; do
    run "$scratch/normal.exe" /S
    test "$status" = 0 || fail "exit code $status"
    case $damage in
        lock)
            rm -f "$WINEPREFIX/drive_c/release" "$scratch/held"
            wine "$scratch/helper.exe" lock 'C:\Program Files\Terrikon\uninstall.log' 'C:\release' >"$scratch/held" 2>/dev/null &
            until grep -q held "$scratch/held"; do sleep 0.1; done ;;
        cut)
            head -c 60 "$app/uninstall.log" >"$scratch/log"
            cat "$scratch/log" >"$app/uninstall.log" ;;
        lost) rm "$app/uninstall.log" ;;
    esac
    run "$app/uninstall.exe" /S
    i=0
    while test -e "$app/uninstall.exe" && test $i -lt 40; do sleep 0.5; i=$((i + 1)); done
    sleep 1
    release
    wait
    absent terrikon.exe README.txt libvlc.dll plugins/video_output/libvk_win32_plugin.dll locale
done
run "$scratch/normal.exe" /S
head -c 60 "$app/uninstall.log" >"$scratch/log"
cat "$scratch/log" >"$app/uninstall.log"
run "$scratch/legacy.exe" /S
test "$status" = 0 || fail "exit code $status"
absent plugins/video_output/libvk_win32_plugin.dll

echo 'The space of a file is counted once when the log is damaged'
# A setup that also writes down how many KB it expects to be freed
cp "$stage/helpers/install.nsh" "$scratch/install.nsh"
awk '/^  space:/ { print "  FileOpen $9 \"C:\\freed.txt\" w"; print "  FileWrite $9 $R3"; print "  FileClose $9" } { print }' \
    "$scratch/install.nsh" >"$stage/helpers/install.nsh"
mv "$scratch/normal.exe" "$scratch/unchanged.exe"
build normal 4.0.0-terrikon.8
cp "$scratch/install.nsh" "$stage/helpers/install.nsh"
run "$scratch/unchanged.exe" /S
test "$status" = 0 || fail "exit code $status"
head -c 1048576 /dev/zero >"$app/README.txt"
freed()
{
    run "$scratch/normal.exe" /S
    test "$status" = 0 || fail "exit code $status"
    cat "$WINEPREFIX/drive_c/freed.txt"
}
complete=$(freed)
head -c 1048576 /dev/zero >"$app/README.txt"
printf ';Terrikon setup files\r\nREADME.txt\r\n' >"$scratch/log"
cat "$scratch/log" >"$app/uninstall.log"
damaged=$(freed)
test "$complete" -ge 1024 || fail "only $complete KB counted"
test $((damaged - complete)) -lt 500 || fail "$damaged KB counted instead of $complete"
mv "$scratch/unchanged.exe" "$scratch/normal.exe"

echo 'Old plugins do not stay in a folder that is not registered'
# Left by an old uninstaller, or an installation from before Windows was
# installed again, with the log of terrikon.7
for left in plugin installation; do
    run "$app/uninstall.exe" /S
    wineserver -w
    rm -rf "$app"
    old_installation
    run reg delete 'HKLM\Software\Terrikon' /reg:64 /f
    if test $left = plugin; then
        rm "$app/uninstall.log" "$app/terrikon.exe"
    fi
    run "$scratch/legacy.exe" /S
    test "$status" = 0 || fail "exit code $status"
    absent plugins/codec/librav1e_plugin.dll plugins/video_output/libplacebo_plugin.dll
    present notes.txt lua/playlist/mine.lua lua/playlist/unlogged.lua
    ! grep -q 'mine\|notes' "$app/uninstall.log" || fail "the user's files are recorded"
done

echo 'Windows setup passed'
