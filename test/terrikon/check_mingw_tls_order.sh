#!/usr/bin/env bash
# Check which toolchains emit the TLS-order constructor. This does not
# execute Windows threads; qt_mingw_thread_exit exercises teardown there.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cxx=${CXX:-x86_64-w64-mingw32-g++-posix}
nm=${NM:-x86_64-w64-mingw32-nm}
expected=${1:-on}
case "$expected" in on|off) ;; *) echo "usage: $0 [on|off]" >&2; exit 2 ;; esac

check() {
    local name=$1 want=$2 prelude=$3
    printf '%s\n#include "terrikon/mingw_tls_order.hpp"\nint main() { return 0; }\n' \
        "$prelude" > "$scratch/$name.cpp"
    "$cxx" -std=c++17 -Wall -Wextra -Werror -I"$repo/modules/gui/qt" \
        -c "$scratch/$name.cpp" -o "$scratch/$name.o"
    local symbols
    symbols=$("$nm" -C "$scratch/$name.o")
    if [[ "$symbols" == *createThreadExitKey* ]]; then
        [[ "$want" == on && "$symbols" == *__cxa_thread_atexit* ]]
    else
        [[ "$want" == off && "$symbols" != *__cxa_thread_atexit* ]]
    fi
    echo "$name: $want"
}

check actual "$expected" ""

# These cases exercise the guard with real MinGW/GCC headers already loaded.
# They change only the feature/version macros, not the actual linked runtime.
headers=$'#include <cstddef>\n#include <bits/gthr.h>\n#include <_mingw.h>\n#include <cxxabi.h>'
old="$headers"$'\n#undef __MINGW64_VERSION_MAJOR\n#define __MINGW64_VERSION_MAJOR 12\n#undef __GNUC__\n#define __GNUC__ 14'
check old on "$old"
check version13 off "$old"$'\n#undef __MINGW64_VERSION_MAJOR\n#define __MINGW64_VERSION_MAJOR 13'
check version14 off "$old"$'\n#undef __MINGW64_VERSION_MAJOR\n#define __MINGW64_VERSION_MAJOR 14'
check unknown off "$old"$'\n#undef __MINGW64_VERSION_MAJOR'
check gcc16 off "$old"$'\n#undef __GNUC__\n#define __GNUC__ 16'
check clang off "$old"$'\n#define __clang__ 1'
check nonposix off "$old"$'\n#undef _GLIBCXX_GCC_GTHR_POSIX_H'
check override_off off "$old"$'\n#define TERRIKON_MINGW_TLS_KEY_ORDER_WORKAROUND 0'
check override_on on "$old"$'\n#undef __MINGW64_VERSION_MAJOR\n#define __MINGW64_VERSION_MAJOR 13\n#define TERRIKON_MINGW_TLS_KEY_ORDER_WORKAROUND 1'

# Also link the actual guard in the DLL layout used by the Qt plugin.
for runtime in shared static; do
    flags=()
    if [[ "$runtime" == static ]]; then
        flags=(-static -static-libgcc -static-libstdc++)
    fi
    "$cxx" -shared "${flags[@]}" "$scratch/actual.o" -o "$scratch/probe-$runtime.dll"
done
