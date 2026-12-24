#!/bin/sh
# Linux Qt regression: TLS-verified slow downloads and staged cancellation.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${COMPONENTS_REPO:-$repo} # may point at a clean pre-fix tree
: "${VLC_BUILD:?set VLC_BUILD to a local Meson core build directory}"
qt="$src/modules/gui/qt"
scratch=$(mktemp -d)
server=
cleanup() {
    if [ -n "$server" ]; then
        kill "$server" 2>/dev/null || :
        wait "$server" 2>/dev/null || :
    fi
    rm -rf "$scratch"
}
trap cleanup EXIT
trap 'exit 130' HUP INT TERM
${MOC:-moc} "$qt/terrikon/components.hpp" -o "$scratch/moc_components.cpp"
${CXX:-c++} -std=c++17 -fPIC -pthread -DHAVE_CONFIG_H \
    -I"$VLC_BUILD" -I"$src/include" -I"$qt" ${QT_CFLAGS:-$(pkg-config --cflags Qt6Widgets)} \
    "$qt/terrikon/components.cpp" "$qt/terrikon/media_task_limit.cpp" "$scratch/moc_components.cpp" "$repo/test/terrikon/components_download.cpp" \
    -Wl,-rpath,"$VLC_BUILD/src" -L"$VLC_BUILD/src" -lvlccore \
    ${QT_LIBS:-$(pkg-config --libs Qt6Widgets)} -o "$scratch/check"
export TERRIKON_FIXTURE_ROOT="$scratch"
export TERRIKON_REAL_CURL="$(command -v curl)"
export TERRIKON_REAL_TAR="$(command -v tar)"
export XDG_DATA_HOME="$scratch/Профиль 用户/data" XDG_CONFIG_HOME="$scratch/config"
export QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-offscreen}
export NO_PROXY=127.0.0.1 no_proxy=127.0.0.1
mkdir "$scratch/bin"
for tool in curl tar; do
    printf '#!/bin/sh\nexec python3 "%s" "%s" "$@"\n' \
        "$repo/test/terrikon/components_download_fixture.py" "$tool" >"$scratch/bin/$tool"
    chmod +x "$scratch/bin/$tool"
done
# This CA is only passed to the fixture curl processes; host trust stays unchanged.
openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj "/CN=127.0.0.1" \
    -addext "subjectAltName=IP:127.0.0.1" -keyout "$scratch/key" -out "$scratch/cert" 2>/dev/null
python3 "$repo/test/terrikon/components_download_fixture.py" serve &
server=$!
i=0
until test -s "$scratch/port"; do
    i=$((i+1))
    test "$i" -lt 100
    sleep .05
done
ulimit -c 0
PATH="$scratch/bin:$PATH" "$scratch/check" "$scratch" "$XDG_DATA_HOME/terrikon/tools"
