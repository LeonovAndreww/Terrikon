#!/bin/sh
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${COMPONENTS_REPO:-$repo}
: "${VLC_BUILD:?set VLC_BUILD to a local Meson core build directory}"
qt="$src/modules/gui/qt"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${MOC:-moc} "$qt/terrikon/components.hpp" -o "$tmp/moc.cpp"
${CXX:-c++} -std=c++17 -fPIC -pthread -DHAVE_CONFIG_H \
    -I"$VLC_BUILD" -I"$src/include" -I"$qt" ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets)} \
    "$qt/terrikon/components.cpp" "$tmp/moc.cpp" "$repo/test/terrikon/components_offer.cpp" \
    -Wl,-rpath,"$VLC_BUILD/src" -L"$VLC_BUILD/src" -lvlccore \
    ${QT_LIBS:-$(pkg-config --libs Qt6Widgets)} -o "$tmp/check"
mkdir "$tmp/bin"
printf '#!/bin/sh\nexit 23\n' > "$tmp/bin/curl"
chmod +x "$tmp/bin/curl"
export XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data"
export QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-offscreen}
ulimit -c 0
PATH="$tmp/bin:$PATH" "$tmp/check" "$@"
