#!/bin/sh
# build.sh stops before the long build when the compilers do not fit the
# architecture asked for, and configure.sh forces nothing that only x86 has.
set -eu
repo=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
src=${WINDOWS_ARCH_REPO:-$repo}
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT HUP INT TERM

# A source tree where the first real step only tells that it was reached
mkdir -p "$scratch/extras/package/win32" "$scratch/extras/tools" "$scratch/bin" "$scratch/i686"
cp "$src/extras/package/win32/build.sh" "$src/extras/package/win32/configure.sh" \
    "$scratch/extras/package/win32/"
printf '#!/bin/sh\necho REACHED\nexit 3\n' >"$scratch/extras/tools/bootstrap"
printf '#!/bin/sh\necho "$@"\n' >"$scratch/configure"
printf '#!/bin/sh\n' >"$scratch/bin/zip"
printf '#!/bin/sh\n' >"$scratch/i686/i686-w64-mingw32-gcc"
for arch in x86_64 i386 aarch64; do
    printf '#!/bin/sh\nexec %s -undef -D__%s__ "$@"\n' "${CC:-cc}" "$arch" >"$scratch/bin/cc-$arch"
done
chmod +x "$scratch"/*/*-* "$scratch/bin/zip" "$scratch/configure" "$scratch/extras/tools/bootstrap"
unset CC

# run LABEL reached|refused COMPILER [OPTIONS]
run()
{
    label=$1 want=$2 cc=$3
    shift 3
    mkdir "$scratch/build"
    (cd "$scratch/build" && CC=$cc PATH=$scratch/bin:$PATH \
        sh "$scratch/extras/package/win32/build.sh" "$@") >"$scratch/log" 2>&1 || :
    got=refused
    ! grep -qx REACHED "$scratch/log" || got=reached
    rm -rf "$scratch/build"
    if [ "$got" != "$want" ]; then
        echo "FAILED: $label: $got"
        tail -n 5 "$scratch/log"
        exit 1
    fi
    echo "ok: $label"
}
run "x86_64" reached cc-x86_64
run "i686" reached cc-i386 -a i686
run "ARM64" reached cc-aarch64 -a aarch64
run "ARM64 with an x86_64 compiler" refused cc-x86_64 -a aarch64
run "x86_64 with an ARM64 compiler" refused cc-aarch64 -a x86_64
run "ARM64 without a compiler" refused cc-missing -a aarch64
run "the Windows 7 package for ARM64" refused cc-aarch64 -a aarch64 -7
if ! command -v i686-w64-mingw32-gcc >/dev/null; then
    run "ARM64 setup without an x86 compiler" refused cc-aarch64 -a aarch64 -i r
    run "ARM64 contribs without an x86 compiler" reached cc-aarch64 -a aarch64 -i r -B
fi
PATH=$scratch/i686:$PATH
run "ARM64 setup" reached cc-aarch64 -a aarch64 -i r

if sh "$scratch/extras/package/win32/configure.sh" --host=aarch64-w64-mingw32 \
        | grep -E -- '-(sse|avx)'; then
    echo "FAILED: configure.sh forces x86 options"
    exit 1
fi
echo "PASS: Windows architectures"
