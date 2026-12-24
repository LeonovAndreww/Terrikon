#!/bin/sh
# Validate the archive itself, independently of the Windows build toolchain.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
pack="$repo/extras/package/win32/package-portable.sh"
stage="$scratch/setup stage"
mkdir -p "$stage/plugins/access" "$stage/plugins/gui" "$stage/portable" "$stage/NSIS"
touch "$stage/terrikon.exe" "$stage/spad-setup.exe" "$stage/vlc-cache-gen.exe" \
    "$stage/plugins/access/file.dll" "$stage/plugins/gui/libqt_plugin.dll" "$stage/NSIS/helper.dll"
printf 'not a portable distributable profile\n' >"$stage/portable/vlcrc"
printf 'old cache\n' >"$stage/plugins/plugins.dat"

wrapper="$scratch/cache wrapper"
cat >"$wrapper" <<'WRAPPER'
#!/bin/sh
set -eu
test "$1" = ./vlc-cache-gen.exe && test "$2" = plugins
test -f plugins/access/file.dll
test ! -e plugins/plugins.dat
test ! -e spad-setup.exe
printf 'fresh cache for gui/libqt_plugin.dll\n' >plugins/plugins.dat
stat -c %Y plugins/access/file.dll plugins/gui/libqt_plugin.dll >"$CACHED_TIMES"
WRAPPER
chmod +x "$wrapper"
export CACHED_TIMES="$scratch/times"
touch -d '2026-01-02 03:04:05' "$stage/plugins/access/file.dll"

for profile in normal legacy; do
    output="$scratch/Terrikon-4.0.0-terrikon.8-win64-$profile-portable.zip"
    VLC_EXE_WRAPPER="$wrapper" TERRIKON_PORTABLE_CACHE=required \
        sh "$pack" "$stage" "$output" 4.0.0-terrikon.8 cross
    python3 - "$output" "$CACHED_TIMES" <<'PY'
from sys import argv
from zipfile import ZipFile

root = "Terrikon-4.0.0-terrikon.8/"
with ZipFile(argv[1]) as archive:
    entries = set(archive.namelist())
    assert all(n.startswith(root) for n in entries)
    assert root + "terrikon.exe" in entries
    assert root + "portable/" in entries
    assert not any(n.startswith(root + "portable/") and n != root + "portable/" for n in entries)
    assert root + "spad-setup.exe" not in entries
    assert root + "NSIS/" not in entries
    assert archive.read(root + "plugins/plugins.dat") == b"fresh cache for gui/libqt_plugin.dll\n"
    # The cache was made for one time that a ZIP can hold, and the stamp names it.
    stamp = archive.read(root + "plugins/plugins.stamp").decode()
    assert open(argv[2]).read() == stamp * 2 and int(stamp) % 2 == 0
    assert archive.getinfo(root + "plugins/access/file.dll").date_time \
        == archive.getinfo(root + "plugins/gui/libqt_plugin.dll").date_time
PY
done

# A generator that reports success but didn't produce a cache is not enough.
printf '#!/bin/sh\nexit 0\n' >"$wrapper"
cp "$output" "$scratch/original.zip"
if VLC_EXE_WRAPPER="$wrapper" TERRIKON_PORTABLE_CACHE=required \
    sh "$pack" "$stage" "$output" 4.0.0-terrikon.8 cross; then
    echo "A required cache was missing but packaging succeeded" >&2
    exit 1
fi
cmp "$output" "$scratch/original.zip"

VLC_EXE_WRAPPER="$wrapper" TERRIKON_PORTABLE_CACHE=auto \
    sh "$pack" "$stage" "$output" 4.0.0-terrikon.8 cross
python3 - "$output" <<'PY'
from sys import argv
from zipfile import ZipFile

with ZipFile(argv[1]) as archive:
    assert not any(n.endswith(("/plugins.dat", "/plugins.stamp")) for n in archive.namelist())
PY

test -f "$stage/spad-setup.exe" && test -f "$stage/portable/vlcrc"
test "$(cat "$stage/plugins/plugins.dat")" = 'old cache'

# The package version must match the release number the updater compares.
release=$(sed -n 's/^#define TERRIKON_RELEASE //p' "$repo/modules/gui/qt/terrikon/release.h")
build="$repo/extras/package/win32/build.sh"
build_error() # version; no such architecture, so an accepted version stops there
{
    TERRIKON_PACKAGE_VERSION=$1 sh "$build" -a none 2>&1 >/dev/null || :
}
for version in "4.0.0-terrikon.$((release + 1))" 4.0.0-terrikon.x; do
    build_error "$version" | grep -q 'TERRIKON_RELEASE is'
done
for version in "4.0.0-terrikon.$release" "4.0.0-terrikon.$release-rc1" 4.0.0-dev; do
    if build_error "$version" | grep 'TERRIKON_RELEASE is'; then exit 1; fi
done
