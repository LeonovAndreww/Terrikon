#!/bin/sh
# Exercise the real package target against a disposable Windows install prefix.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
mkdir -p "$scratch/stage/plugins/gui"
touch "$scratch/stage/terrikon.exe" "$scratch/stage/vlc-cache-gen.exe" "$scratch/stage/plugins/gui/libqt_plugin.dll"
ln -s "$repo/extras/package/win32/package-portable.sh" "$scratch/package-portable.sh"
cat >"$scratch/meson.build" <<'MESON'
project('portable-package-test')
prefix_path = meson.project_source_root() / 'stage'
have_win_store = false
win_package_version = 'test'
winstaller_suffix = 'win64'
win_package_variant = 'normal'
MESON
tr -d "\r" <"$repo/extras/package/win32/meson.build" | sed -n "/^if not have_win_store and find_program('zip'/,/^endif$/p" \
    >>"$scratch/meson.build"
# Force cross mode without needing a Windows compiler.
cat >"$scratch/cross.ini" <<'CROSS'
[host_machine]
system = 'windows'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
CROSS
meson setup --cross-file "$scratch/cross.ini" "$scratch/build" "$scratch"
archive="$scratch/build/Terrikon-test-win64-normal-portable.zip"
meson compile -C "$scratch/build"
test ! -f "$archive"
TERRIKON_PORTABLE_CACHE=off meson compile -C "$scratch/build" package-win32-zip
cp "$archive" "$scratch/original.zip"
if TERRIKON_PORTABLE_CACHE=required VLC_EXE_WRAPPER=/bin/false \
    meson compile -C "$scratch/build" package-win32-zip >"$scratch/failure.log" 2>&1; then
    echo "Required cache failure was skipped by Meson" >&2
    exit 1
fi
grep 'Could not build the portable plugin cache' "$scratch/failure.log"
cmp "$archive" "$scratch/original.zip"
cat >"$scratch/generate" <<'WRAPPER'
#!/bin/sh
set -eu
test "$1" = ./vlc-cache-gen.exe && test "$2" = plugins
printf 'fresh plugins/gui/libqt_plugin.dll\n' >"$2/plugins.dat"
WRAPPER
chmod +x "$scratch/generate"
TERRIKON_PORTABLE_CACHE=required VLC_EXE_WRAPPER="$scratch/generate" \
    meson compile -C "$scratch/build" package-win32-zip
test "$(unzip -p "$archive" Terrikon-test/plugins/plugins.dat)" = 'fresh plugins/gui/libqt_plugin.dll'

# The failed wrapper must not block the build or leave a partial cache.
# Exercise the timeout result without waiting for the real two-minute limit.
mkdir "$scratch/fake-tools"
cat >"$scratch/fake-tools/timeout" <<'TIMEOUT'
#!/bin/sh
set -eu
test "$1" = --kill-after=5s && test "$2" = 120s
shift 2
"$@"
exit 124
TIMEOUT
chmod +x "$scratch/fake-tools/timeout"
cp "$archive" "$scratch/valid.zip"
if PATH="$scratch/fake-tools:$PATH" TERRIKON_PORTABLE_CACHE=required VLC_EXE_WRAPPER="$scratch/generate" \
    meson compile -C "$scratch/build" package-win32-zip >"$scratch/timeout.log" 2>&1; then
    echo "A timed out required cache let packaging succeed" >&2
    exit 1
fi
grep 'cache generator timed out' "$scratch/timeout.log"
cmp "$archive" "$scratch/valid.zip"
PATH="$scratch/fake-tools:$PATH" TERRIKON_PORTABLE_CACHE=auto VLC_EXE_WRAPPER="$scratch/generate" \
    meson compile -C "$scratch/build" package-win32-zip
test -z "$(unzip -Z1 "$archive" | grep 'plugins.dat$' || :)"

if PATH="$scratch/fake-tools" /bin/sh "$repo/extras/package/win32/build.sh" -m -r \
    >"$scratch/no-zip.log" 2>&1; then
    echo "Meson packaging continued without zip" >&2
    exit 1
fi
grep 'Install zip before building' "$scratch/no-zip.log"
