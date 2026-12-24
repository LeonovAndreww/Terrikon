#!/bin/sh
# make-relocatable.sh --bundle copies the private libraries, leaves those of
# the system alone and knows the helper libraries of the plugins.
# Needs a native compiler, not patchelf.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
script=${RELOCATABLE_SCRIPT:-$repo/extras/package/linux/make-relocatable.sh}
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
cd "$scratch"

library() # PATH [LINK OPTIONS]
{
    path=$1
    shift
    echo "int f_$(basename "$path" | tr -c 'a-z0-9\n' _)(void) { return 0; }" >lib.c
    ${CC:-cc} -shared -fPIC -Wl,-soname,"${path##*/}" -Wl,--no-as-needed \
        lib.c "$@" -o "$path"
}
top=stage/usr/lib/terrikon
mkdir -p bin system $top/vlc/plugins/codec stage/usr/bin \
    stage/usr/share/applications stage/usr/share/icons/hicolor/256x256/apps
printf '#!/bin/sh\n' >bin/patchelf # only the choice of files matters here
chmod +x bin/patchelf
echo 'int main(void) { return 0; }' >main.c
${CC:-cc} main.c -o stage/usr/bin/terrikon
touch stage/usr/share/applications/terrikon.desktop \
    stage/usr/share/icons/hicolor/256x256/apps/terrikon.png
library $top/libvlccore.so

private='libx264.so.164 libx265.so.199 libxml2.so.2 libavcodec.so.61'
host='libxcb.so.1 libxcb-shm.so.0 libxkbcommon.so.0 libX11.so.6 libva-drm.so.2'
for name in $private $host; do library system/$name; done
library $top/vlc/libvlc_helper.so
library $top/vlc/plugins/codec/libtest_plugin.so system/*.so.* \
    $top/vlc/libvlc_helper.so -Wl,-rpath,"$scratch/system"

PATH=$scratch/bin:$PATH sh "$script" stage 1 --bundle >/dev/null
out=$(echo terrikon-1-linux-*/lib/terrikon)
for name in $private; do
    [ -e "$out/$name" ] || { echo "FAILED: $name is not in the bundle"; exit 1; }
done
for name in $host libvlc_helper.so; do
    [ ! -e "$out/$name" ] || { echo "FAILED: $name was copied"; exit 1; }
done
[ -e "$out/vlc/libvlc_helper.so" ]
echo "PASS: relocatable bundle"
