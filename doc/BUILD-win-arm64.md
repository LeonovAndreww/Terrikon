# Building Terrikon for Windows on ARM64

**Nobody has built or run Terrikon for Windows on ARM64 yet.** The build
scripts, the packages and the updater know the architecture; the recipe below
is put together from them and from the CI of VLC, which builds the same target.
Expect to fix things on the way. General steps are in
[BUILD-win32.md](BUILD-win32.md).

Start with Clang. GCC is described for later.

| | Clang (llvm-mingw) | GCC |
| --- | --- | --- |
| Used by the CI of VLC for this target | yes | no |
| Prebuilt | yes | none known; build it yourself |
| C++ exceptions, TLS | work | incomplete, see below |
| Control Flow Guard (`-mguard=cf`) | added by `build.sh` | no |

## What has to be downloaded

Sizes are of the download. "Measured" was read from the server or from a
downloaded file in December 2026; everything else is a guess.

### Either the image of the VLC CI (easiest)

| What | Size |
| --- | --- |
| `registry.videolan.org/vlc-debian-llvm-ucrt:20261214112038`, the image of the job `win64-arm-llvm` in `extras/ci/gitlab-ci.yml` | 3.1 GB, measured; about 12 GB unpacked (guess: the GCC image has 2.6 GB and 10.6 GB) |

Take the tag from `gitlab-ci.yml` if it changed there. What the image has
installed besides the toolchain was not checked: `makensis`, `zip` and a Rust
target for ARM64 may be missing.

### Or the toolchain on an own Linux or WSL system

| What | Size |
| --- | --- |
| [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) 20261215 (LLVM 23.1.8), `llvm-mingw-20261215-ucrt-ubuntu-22.04-x86_64.tar.xz` | 84 MB, measured; 0.5–1 GB unpacked (guess) |
| Distribution packages listed in BUILD-win32.md, with `nsis`, `zip`, `wine`, without the mingw-w64 GCC | 0.5–1 GB (guess) |
| Optional: Rust 1.79 or newer with the target `aarch64-pc-windows-gnullvm`, for rav1e | 0.3 GB (guess) |

One llvm-mingw contains the compilers for all architectures. Two others are
needed besides `aarch64-w64-mingw32-*`:

- `i686-w64-mingw32-gcc` (Clang under that name) for the plugin of the setup
  program, which is a 32-bit x86 program also on ARM64;
- `x86_64-w64-mingw32-g++` for `fxc2`, the shader compiler that runs under
  Wine during the build.

LLVM 23 is newer than what the VLC CI is known to use. If a contrib does not
compile with it, take the version of the image.

### For both: tools and contribs

`build.sh` fetches these by itself. Versions and checksums are in
`contrib/src/*/rules.mak` and `SHA512SUMS`.

| What | Version | Size |
| --- | --- | --- |
| Qt: base | 6.12.1 | 50 MB, about |
| Qt: declarative, shadertools, svg | 6.12.1 | 45 MB (guess) |
| FFmpeg | 9.1 | 12 MB (guess) |
| medialibrary, sqlite, taglib, libxml2 | 0.15.0, 3530400, 2.3.2, 2.15.3 | 15 MB (guess) |
| dav1d, aom, vpx, x264, x265 | 1.5.5, 3.15.3, 1.17.0, 3a21e97b, 4.1 | 20 MB (guess) |
| libplacebo, Vulkan headers and loader, glslang | 5.264.1, 1.4.355, 12.3.1 | 20 MB (guess) |
| ass, freetype2, harfbuzz, fribidi, fontconfig | 0.17.5, 2.15.0, 14.2.1, 1.0.18, 2.18.2 | 30 MB (guess) |
| gnutls, nettle, gmp, gcrypt, gpg-error | 3.8, 3.10.2, 6.3.0, 1.12.2, 1.61 | 20 MB (guess) |
| mingw64 (only what the toolchain lacks) | 14.0.0 | 20 MB (guess) |
| all other contribs, about 60 | | 100–200 MB (guess) |
| Missing or too old build tools (`extras/tools`): libtool 2.6.2 always with Clang, CMake 4.1.2, Meson 1.12.0, Ninja 1.13.2, NASM 2.16.03 ... | | up to 50 MB (guess) |

Together: 0.4–0.6 GB of downloads (guess). The contribs for x64 take 3.3 GB
once installed (measured); with build directories plan 30–40 GB of free
disk (guess) and several hours.

Some contribs are left out or slower on this target: no vpl and no
projectM, gnutls without its assembly, opus without runtime detection.

Do not count on prebuilt contribs of VideoLAN (`-p`): Terrikon needs a Qt with
Network and Schannel, and `build.sh` refuses one without.

## Clang

```sh
export PATH=/opt/llvm-mingw-20261215-ucrt-ubuntu-22.04-x86_64/bin:$PATH
aarch64-w64-mingw32-gcc --version       # must say clang
aarch64-w64-mingw32-gcc -dumpmachine    # aarch64-w64-windows-gnu
i686-w64-mingw32-gcc --version

unset CC CXX                            # build.sh picks aarch64-w64-mingw32-gcc
mkdir build-arm64 && cd build-arm64
../extras/package/win32/build.sh -a aarch64 -B            # contribs first
TERRIKON_PACKAGE_VERSION=4.0.0-terrikon.N \
    ../extras/package/win32/build.sh -a aarch64 -r -l
```

- Do not pass `-u` for the desktop build; like the CI, take the UCRT toolchain
  without it. ARM64 has no Windows older than 10, so there is no `-7` package.
- Add `-m` to build with Meson. Try Autotools first: the Meson build has no
  NEON modules.
- `-D / -t` (PDB files and LTO) as in the nightly CI job can come later.
- The package is `Terrikon-<version>-winarm64-normal-setup.exe`, and the ZIP
  `Terrikon-<version>-winarm64-normal-portable.zip`. The updater of an ARM64
  build asks for exactly that name. Add both to `SHA256SUMS.txt`.
- The portable ZIP has no plugin cache, because `vlc-cache-gen.exe` does not
  run on an x64 build host. The first start is slower. On an ARM64 host, set
  `VLC_EXE_WRAPPER` and `TERRIKON_PORTABLE_CACHE=required`.
- Check the result before use:
  `python3 extras/package/win32/audit-package.py --help`; every program and
  library except the setup and its plugin must be ARM64 (0xaa64).

## GCC

GCC 15 got the target `aarch64-w64-mingw32`. As of the
[status page of Linaro](https://linaro.atlassian.net/wiki/spaces/WOAR/pages/28802842658/MinGW+GNU+Toolchain)
C++ exceptions (SEH) and TLS were not complete in it, and native support was
expected with GCC 17. Terrikon and Qt need both. The
[release notes of GCC 16](https://gcc.gnu.org/gcc-16/changes.html) tell of
native TLS on Windows (`--enable-tls`), but not for which architectures. Check
the state again before trying.

What it takes (all sizes are guesses):

| What | Size |
| --- | --- |
| Sources of GCC 17 or newer, binutils (same year), mingw-w64 14.0.0, gmp, mpfr, mpc, isl; or the scripts of [mingw-woarm64-build](https://github.com/Windows-on-ARM-Experiments/mingw-woarm64-build), which fetch patched ones | 150–250 MB, 10 GB to build |
| GCC for `x86_64-w64-mingw32` and `i686-w64-mingw32` from the distribution | 300 MB |
| Contribs as above, built again: C++ libraries of Clang and GCC do not mix | as above |

Configure GCC with `--target=aarch64-w64-mingw32 --enable-threads=posix`,
and with `--enable-tls` only if Qt passes its tests with it. Before building
any contrib, compile and run on a real ARM64 computer:

1. an exception thrown in a DLL and caught in the program;
2. a `thread_local` object with a destructor, in a DLL, used by a thread that
   ends;
3. a DLL larger than 128 MB (long branches), as `libqt_plugin.dll` can be.

If one fails, stop: the player would crash. Then:

```sh
mkdir build-arm64-gcc && cd build-arm64-gcc
CC=aarch64-w64-mingw32-gcc CXX=aarch64-w64-mingw32-g++ \
    ../extras/package/win32/build.sh -a aarch64 -B
```

- The patches in `contrib/src/qt` for TLS and for the GCC of x64 have not been
  looked at for ARM64.
- Use Autotools. The Meson build cannot make the plugin of the setup with GCC,
  because it links it with `--target=`, which only Clang knows.
- rav1e needs the Rust target `aarch64-pc-windows-gnu`, which Rust does not
  offer as far as known. It is left out without it.

## Known gaps in the source

- `vlc_CPU_raw()` in `src/misc/cpu.c` reports no NEON on Windows, so the NEON
  code of VLC itself is built but not used. FFmpeg and dav1d detect it on
  their own.
- The FFmpeg offered for download is an x64 build. Windows 11 emulates
  it; Windows 10 on ARM64 does not. yt-dlp is offered for ARM64.
- The regular expression JIT of Qt is turned off for all Windows builds because
  of a crash seen with GCC on x64. It may not be needed with Clang.

## To test on a real ARM64 computer

1. The setup installs into `Program Files`, and refuses to run on an x64
   computer.
2. Start, playback of H.264, HEVC and AV1, with and without hardware decoding;
   subtitles; two monitors; fullscreen.
3. Close and start again twenty times: the crashes of threads that end appear
   on exit.
4. Update from one ARM64 package to a newer one; the downloaded file must
   be the `winarm64` one.
5. Export a clip with the downloaded FFmpeg, on Windows 11.
