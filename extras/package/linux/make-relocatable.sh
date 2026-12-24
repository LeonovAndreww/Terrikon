#!/bin/sh
# Turn an installed tree into a directory that runs from anywhere, and a
# tarball of it. Nothing is downloaded or built.
#
#   LDFLAGS="-Wl,-rpath,'\$\$ORIGIN/../lib/terrikon:\$\$ORIGIN/../../../lib/terrikon:\$\$ORIGIN'" \
#     ./configure --prefix=/usr --libdir=/usr/lib --libexecdir=/usr/libexec ...
#   make && make install DESTDIR=/tmp/stage
#   make-relocatable.sh /tmp/stage 4.0.0-terrikon.N [--bundle] [--qt DIR]
#
# --bundle   copy the libraries the programs need, except those which belong
#            to the system (libc, graphics drivers, X11, Wayland, sound).
#            Needs patchelf. Build on the oldest system to be supported: the
#            libc is the one of the user.
# --qt DIR   with --bundle: copy DIR/plugins and DIR/qml, which Qt loads by
#            itself (e.g. /usr/lib/x86_64-linux-gnu/qt6)
#
# The result is also an AppDir: "appimagetool --runtime-file RUNTIME DIR"
# makes an AppImage without network when both files are at hand.
set -eu
usage() { sed -n '2,/^set -eu/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 1; }
[ $# -ge 2 ] || usage
stage=$1 version=$2
shift 2
bundle= qt=
while [ $# -gt 0 ]; do
    case $1 in
        --bundle) bundle=yes ;;
        --qt) [ $# -ge 2 ] || usage; qt=$2; shift ;;
        *) usage ;;
    esac
    shift
done
[ -z "$qt" ] || [ -n "$bundle" ] || usage
fail() { echo "$0: $*" >&2; exit 1; }

[ -x "$stage/usr/bin/terrikon" ] || fail "no usr/bin/terrikon in $stage"
[ -e "$stage/usr/lib/terrikon/libvlccore.so" ] \
    || fail "no usr/lib/terrikon in $stage: configure with --libdir=/usr/lib"
[ -z "$bundle" ] || command -v patchelf >/dev/null || fail "--bundle needs patchelf"

out=terrikon-$version-linux-$(uname -m)
[ ! -e "$out" ] || fail "$out exists already"
mkdir "$out"
cp -a "$stage/usr/." "$out/"

# Neither development files nor scripts with the absolute path of /usr/bin
rm -rf "$out/include" "$out/lib/terrikon/pkgconfig" "$out/share/doc" "$out/share/kde4"
find "$out" \( -name '*.la' -o -name '*.a' \) -exec rm -f {} +
find "$out/bin" -type f ! -name terrikon -exec rm -f {} +
# Paths and times differ after unpacking
rm -f "$out/lib/terrikon/vlc/plugins/plugins.dat"
for entry in "$out"/share/applications/*.desktop; do
    sed -i 's,/usr/bin/,,' "$entry"
done

is_elf() { [ "$(head -c 4 "$1" | od -An -c | tr -d ' \n')" = '177ELF' ]; }
elfs() { find "$out" -type f | while read -r file; do ! is_elf "$file" || echo "$file"; done; }

if [ -n "$bundle" ]; then
    if [ -n "$qt" ]; then
        mkdir -p "$out/lib/terrikon/qt"
        cp -a "$qt/plugins" "$qt/qml" "$out/lib/terrikon/qt/"
        printf '[Paths]\nPrefix = ../lib/terrikon/qt\nPlugins = plugins\nQmlImports = qml\n' \
            >"$out/bin/qt.conf"
    fi
    # Drivers, display server, sound server and libc come from the system.
    # TO VERIFY on a clean system of each kind.
    system='^(ld-linux.*|lib(c|m|dl|rt|pthread|resolv|util|nsl|gcc_s|stdc\+\+|GL|GLX|EGL|OpenGL|GLdispatch|GLESv2|gbm|drm.*|vulkan|va(-.*)?|vdpau|X.*|xcb.*|xkbcommon.*|xshmfence|wayland-.*|dbus-1|systemd|udev|asound|pulse.*|pipewire.*|fontconfig|freetype|z|glib-2\.0|gobject-2\.0|gio-2\.0))\.so'
    here=$(cd "$out" && pwd -P)
    for file in $(elfs); do
        LD_LIBRARY_PATH="$out/lib/terrikon:$out/lib/terrikon/vlc" ldd "$file" 2>/dev/null || :
    done | sort -u | awk '/not found/ { print "missing: " $1 } $2 == "=>" && $3 ~ /^\// { print $3 }' \
        | sort -u | while read -r lib; do
            case $lib in
                missing:*) echo "$lib" >&2; exit 1 ;;
                "$here"/*) continue ;;
            esac
            name=${lib##*/}
            if [ ! -e "$out/lib/terrikon/$name" ] && ! echo "$name" | grep -qE "$system"; then
                cp -L "$lib" "$out/lib/terrikon/"
            fi
        done
fi

# Every program and library finds the private libraries relative to itself
elfs >"$out.elf"
while read -r file; do
    dir=${file%/*}
    up=$(echo "${dir#"$out"/}" | sed 's,[^/][^/]*,..,g')
    case $dir in
        "$out/lib/terrikon") want="\$ORIGIN" ;;
        "$out"/lib/terrikon/vlc/plugins/*) # some have helper libraries in vlc
            want="\$ORIGIN/$up/lib/terrikon:\$ORIGIN/$up/lib/terrikon/vlc" ;;
        *) want="\$ORIGIN/$up/lib/terrikon" ;;
    esac
    if command -v patchelf >/dev/null; then
        patchelf --set-rpath "$want" "$file"
        continue
    fi
    # Plugins find libvlccore already loaded: only programs and libvlc matter
    case $file in "$out"/lib/terrikon/vlc/*) continue ;; esac
    readelf -d "$file" | grep -q 'NEEDED.*libvlc' || continue
    case $dir in
        "$out/bin") want="\$ORIGIN/../lib/terrikon" ;;
    esac
    readelf -d "$file" | grep -E '\((RPATH|RUNPATH)\)' | tr '[]' '::' | grep -qF ":$want:" \
        || fail "$file has no run path $want: use the LDFLAGS above or install patchelf"
done <"$out.elf"
rm -f "$out.elf"

# AppDir
ln -s bin/terrikon "$out/AppRun"
ln -s share/applications/terrikon.desktop "$out/terrikon.desktop"
cp "$out/share/icons/hicolor/256x256/apps/terrikon.png" "$out/terrikon.png"

tar --owner=root --group=root --sort=name -cJf "$out.tar.xz" "$out"
echo "$out.tar.xz"
