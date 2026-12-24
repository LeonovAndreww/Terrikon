#!/bin/sh

set -e
set -x

info()
{
    local green="\033[1;32m"
    local normal="\033[0m"
    echo "[${green}build${normal}] $1"
}

usage()
{
cat << EOF
usage: $0 [options]

Build vlc in the current directory

OPTIONS:
   -h            Show some help
   -r            Release mode (default is debug)
   -a <arch>     Use the specified arch (default: x86_64, possible i686, aarch64, armv7)
   -C <path>     Build and install contribs under this directory (default: CONTRIB_PATH or ./contrib)
   -p            Use a Prebuilt contrib package (speeds up compilation)
   -c            Create a Prebuilt contrib package (rarely used)
   -B            Build and check contribs only, without building VLC
   -l            Enable translations (can be slow)
   -i <n|r|u|m>  Create an Installer (n: nightly, r: release, u: unsigned release archive, m: msi only)
   -W <wix_path> Set the path to the WIX binaries
   -s            Interactive shell (get correct environment variables for build)
   -b <url>      Enable breakpad support and send crash reports to this URL
   -d            Create PDB files during the build
   -D <win_path> Create PDB files during the build, map the VLC sources to <win_path>
                 e.g.: -D c:/sources/vlc
   -t            Link Time Optimization (LTO)
   -x            Add extra checks when compiling
   -S <sdkver>   Use maximum Windows API version (0x06010000 Windows 7 by default)
   -7            Build a Windows 7 desktop package without rav1e or Vulkan output
   -u            Use the Universal C Runtime (instead of msvcrt)
   -w            Restrict to Windows Store APIs
   -z            Build without GUI (libvlc only)
   -o <path>     Install the built binaries in the absolute path
   -m            Build with Meson rather than autotools
   -g <g|l|a>    Select the license of contribs
                     g: GPLv3 (default)
                     l: LGPLv3 + ad-clauses
                     a: LGPLv2 + ad-clauses

ENVIRONMENT:
   TERRIKON_PACKAGE_VERSION     Version for the Windows setup and portable ZIP
   TERRIKON_PORTABLE_CACHE      auto|required|off (x64 releases require a cache)
EOF
}

ARCH="x86_64"
while getopts "hra:C:pcBli:W:sb:dD:txS:7uwzo:mg:" OPTION
do
     case $OPTION in
         r)
             RELEASE="yes"
             INSTALLER="r"
         ;;
         a)
             ARCH=$OPTARG
         ;;
         C)
             CONTRIB_PATH=$OPTARG
         ;;
         p)
             PREBUILT="yes"
         ;;
         c)
             PACKAGE="yes"
         ;;
         B)
             CONTRIB_ONLY="yes"
         ;;
         l)
             I18N="yes"
         ;;
         i)
             INSTALLER=$OPTARG
         ;;
         W)
             WIXPATH="$OPTARG"
         ;;
         s)
             INTERACTIVE="yes"
         ;;
         b)
             BREAKPAD=$OPTARG
         ;;
         d)
             WITH_PDB="yes"
         ;;
         D)
             WITH_PDB="yes"
             PDB_MAP=$OPTARG
         ;;
         t)
             WITH_LTO="yes"
         ;;
         x)
             EXTRA_CHECKS="yes"
         ;;
         S)
             NTDDI=$OPTARG
         ;;
         7)
             WIN7_PACKAGE="yes"
         ;;
         u)
             BUILD_UCRT="yes"
         ;;
         w)
             WINSTORE="yes"
         ;;
         z)
             DISABLEGUI="yes"
         ;;
         o)
             INSTALL_PATH=$OPTARG
         ;;
         m)
             BUILD_MESON="yes"
         ;;
         g)
             LICENSE=$OPTARG
         ;;
         h|*)
             usage
             exit 1
         ;;
     esac
done
shift $(($OPTIND - 1))

if [ "x$1" != "x" ]; then
    usage
    exit 1
fi

case "${TERRIKON_PACKAGE_VERSION:-}" in
    .*|*.|*[!A-Za-z0-9._+-]*) echo "Invalid TERRIKON_PACKAGE_VERSION" >&2; exit 1 ;;
    *-terrikon.*)
        # An older number would offer the installed release to itself as an update.
        RELEASE=$(sed -n 's/^#define TERRIKON_RELEASE \([0-9]*\).*/\1/p' \
            "$(dirname "$0")/../../../modules/gui/qt/terrikon/release.h")
        PACKAGE_RELEASE=${TERRIKON_PACKAGE_VERSION##*-terrikon.}
        if [ "${PACKAGE_RELEASE%%[!0-9]*}" != "$RELEASE" ]; then
            echo "TERRIKON_PACKAGE_VERSION is $TERRIKON_PACKAGE_VERSION, but TERRIKON_RELEASE is ${RELEASE:-missing}" >&2
            exit 1
        fi
        ;;
esac

if [ "$WIN7_PACKAGE" = "yes" ]; then
    case "$ARCH" in
        x86_64|i686) ;;
        *) echo "The Windows 7 package requires x86_64 or i686." >&2; exit 1 ;;
    esac
    if [ -n "$WINSTORE" ] || { [ -n "$NTDDI" ] && [ "$NTDDI" != 0x06010000 ]; }; then
        echo "The Windows 7 package requires the Windows 7 desktop SDK target." >&2
        exit 1
    fi
fi

case $ARCH in
    x86_64)
        SHORTARCH="win64"
        MESON_CPU_FAMILY="x86_64"
        ;;
    i686)
        SHORTARCH="win32"
        MESON_CPU_FAMILY="x86"
        ;;
    aarch64)
        SHORTARCH="winarm64"
        MESON_CPU_FAMILY="aarch64"
        ;;
    armv7)
        SHORTARCH="winarm"
        MESON_CPU_FAMILY="arm"
        ;;
    *)
        usage
        exit 1
esac

if [ -n "$DISABLEGUI" ]; then
    INSTALLER=""
    I18N=""
fi

# The setup program is a 32-bit x86 one on all architectures but x86_64, and
# loads a plugin that is built here. Autotools and Meson use this compiler.
if [ "$ARCH" = aarch64 ] && [ -z "$WINSTORE" ] \
        && [ "$CONTRIB_ONLY" != yes ] && [ "$INTERACTIVE" != yes ]; then
    case "$INSTALLER" in
        n|r|u)
            if ! command -v i686-w64-mingw32-gcc >/dev/null 2>&1; then
                echo "Install i686-w64-mingw32-gcc: the setup program for ARM64 needs it." >&2
                exit 1
            fi
            ;;
    esac
fi

# Meson only creates the portable ZIP target when zip is available.
if [ "$BUILD_MESON" = yes ] && [ -z "$WINSTORE" ] \
        && [ "$CONTRIB_ONLY" != yes ] && [ "$INTERACTIVE" != yes ]; then
    case "$INSTALLER" in
        n|r)
            if ! command -v zip >/dev/null 2>&1; then
                echo "Install zip before building a Terrikon Windows package with Meson." >&2
                exit 1
            fi
            ;;
    esac
fi

#####

SCRIPT_PATH="$( cd "$(dirname "$0")" ; pwd -P )"
VLC_ROOT_PATH="$( cd "${SCRIPT_PATH}/../../.." ; pwd -P )"
BUILD_PATH="$(pwd -P)"

: ${JOBS:=$(getconf _NPROCESSORS_ONLN 2>&1)}
TRIPLET=$ARCH-w64-mingw32

CC=${CC:-$TRIPLET-gcc}

# CC may still name the compiler of another architecture
case $ARCH in
    i686) CPU_MACRO=__i386__ ;;
    armv7) CPU_MACRO=__arm__ ;;
    *) CPU_MACRO=__${ARCH}__ ;;
esac
if ! printf "#ifndef $CPU_MACRO\n#error\n#endif" | $CC -E - >/dev/null 2>&1; then
    echo "$CC is missing or does not compile for $ARCH." >&2
    exit 1
fi

# Check if compiling with clang
if ! printf "#ifdef __clang__\n#error CLANG\n#endif" | $CC -E - 1>/dev/null 2>/dev/null; then
    if ! printf "#if __clang_major__ >= 14\n#error CLANG\n#endif" | $CC -E - 1>/dev/null 2>/dev/null; then
        COMPILING_WITH_CLANG14=1
    fi
    if ! printf "#if __clang_major__ >= 16\n#error CLANG\n#endif" | $CC -E - 1>/dev/null 2>/dev/null; then
        COMPILING_WITH_CLANG16=1
    fi
    COMPILING_WITH_CLANG=1
else
    COMPILING_WITH_CLANG=0
fi

# Check if this is a UCRT toolchain
if printf "#include <crtdefs.h>\n#if defined(_UCRT) || (__MSVCRT_VERSION__ >= 0x1400) || (__MSVCRT_VERSION__ >= 0xE00 && __MSVCRT_VERSION__ < 0x1000)\n# error This is a UCRT build\n#endif" | $CC -E - 1>/dev/null 2>/dev/null; then
    COMPILING_WITH_UCRT=0
else
    COMPILING_WITH_UCRT=1
fi

info "Building extra tools"
mkdir -p extras/tools
cd extras/tools
export VLC_TOOLS="$PWD/build"

export PATH="$PWD/build/bin":"$PATH"

FORCED_TOOLS=""
# Force libtool build when compiling with clang
if [ "$COMPILING_WITH_CLANG" -gt 0 ] && [ ! -d "libtool" ]; then
    FORCED_TOOLS="$FORCED_TOOLS libtool"
elif [ -n "$WITH_LTO" ] && [ ! -d "libtool" ]; then
    FORCED_TOOLS="$FORCED_TOOLS libtool"
fi
# bootstrap only if needed in interactive mode
if [ "$INTERACTIVE" != "yes" ] || [ ! -f ./Makefile ]; then
    NEEDED="$FORCED_TOOLS" ${VLC_ROOT_PATH}/extras/tools/bootstrap
fi
make -j$JOBS

# avoid installing wine on WSL
# wine is needed to build Qt with shaders or running vlc-cache-gen
if test -z "$(command -v wine)"; then
    if test -n "$(command -v wsl.exe)"; then
        echo "Using wsl.exe to replace wine"
        echo "#!/bin/sh" > build/bin/wine
        echo "\"\$@\"" >> build/bin/wine
        chmod +x build/bin/wine
        WIN32_PATH_CMD=wslpath
    else
        WIN32_PATH_CMD=cygpath
    fi
else
    if test -n "$(command -v wsl.exe)"; then
        WIN32_PATH_CMD=wslpath
    else
        WIN32_PATH_CMD=winepath
    fi
fi
HOST="$(cc -dumpmachine)"
HOST_ARCH="${HOST%%-*}"
if [ -z "$VLC_EXE_WRAPPER" ]; then
    if [ "$HOST_ARCH" = "$ARCH" ]; then
        VLC_EXE_WRAPPER="wine"
    elif [ "$HOST_ARCH" = "x86_64" ] && [ "$ARCH" = "i686" ]; then
        VLC_EXE_WRAPPER="wine"
    fi
fi
export VLC_EXE_WRAPPER
if [ "$INSTALLER" = r ] && [ "$ARCH" = x86_64 ] && [ -z "$WINSTORE" ]; then
    : "${TERRIKON_PORTABLE_CACHE:=required}"
    export TERRIKON_PORTABLE_CACHE
fi

cd ../../

CONTRIB_PREFIX=$TRIPLET
if [ -n "$BUILD_UCRT" ]; then

    if [ ! "$COMPILING_WITH_UCRT" -gt 0 ]; then
        echo "UCRT builds need a UCRT toolchain"
        exit 1
    fi

    if [ -n "$WINSTORE" ]; then
        CONTRIBFLAGS="$CONTRIBFLAGS --disable-disc --disable-srt"
        # FIXME enable discs ?
        # modplug uses GlobalAlloc/Free and lstrcpyA/wsprintfA/lstrcpynA
        CONTRIBFLAGS="$CONTRIBFLAGS --disable-modplug"
        # gettext uses sys/socket.h improperly
        CONTRIBFLAGS="$CONTRIBFLAGS --disable-gettext"
        # fontconfig uses GetWindowsDirectory and SHGetFolderPath
        CONTRIBFLAGS="$CONTRIBFLAGS --disable-fontconfig"

        # libdsm is not enabled by default
        CONTRIBFLAGS="$CONTRIBFLAGS --enable-libdsm"

        CONTRIB_PREFIX="${CONTRIB_PREFIX}uwp"
    else
        CONTRIB_PREFIX="${CONTRIB_PREFIX}ucrt"
    fi
fi

if [ -n "$WIXPATH" ]; then
    # the CI didn't provide its own WIX, make sure we use our own
    CONTRIBFLAGS="$CONTRIBFLAGS --enable-wix"
fi

case $LICENSE in
    l)
        # LGPL v3 + ad-clauses
        CONTRIBFLAGS="$CONTRIBFLAGS --disable-gpl --enable-ad-clauses"
        CONFIGFLAGS="$CONFIGFLAGS --enable-live555"
    ;;
    a)
        # LGPL v2.1 + ad-clauses
        CONTRIBFLAGS="$CONTRIBFLAGS --disable-gpl --disable-gnuv3 --enable-ad-clauses"
    ;;
    g|*)
        # GPL v3
        CONFIGFLAGS="$CONFIGFLAGS --enable-live555"
        if [ -z "$WINSTORE" ]; then
            CONFIGFLAGS="$CONFIGFLAGS --enable-dvdread"
            MCONFIGFLAGS="$MCONFIGFLAGS -Ddvdread=enabled"
        fi
    ;;
esac

if [ "$INTERACTIVE" = "yes" ]; then
if [ "x$SHELL" != "x" ]; then
    exec $SHELL
else
    exec /bin/sh
fi
fi

VLC_CFLAGS="$CFLAGS"
unset CFLAGS
VLC_CXXFLAGS="$CXXFLAGS"
unset CXXFLAGS
VLC_CPPFLAGS="$CPPFLAGS"
unset CPPFLAGS
VLC_LDFLAGS="$LDFLAGS"
unset LDFLAGS

if [ -n "$BUILD_UCRT" ]; then
    VLC_CPPFLAGS="$VLC_CPPFLAGS -D__MSVCRT_VERSION__=0xE00 -D_UCRT"

    if [ -n "$WINSTORE" ]; then
        SHORTARCH="$SHORTARCH-uwp"
        TRIPLET=${TRIPLET}uwp
        VLC_CPPFLAGS="$VLC_CPPFLAGS -DWINAPI_FAMILY=WINAPI_FAMILY_APP -D_UNICODE -DUNICODE"

        if [ -z "$NTDDI" ]; then
            WINVER=0x0A00
        else
            WINVER=$(echo ${NTDDI} |cut -c 1-6)
            if [ "$WINVER" != "0x0A00" ]; then
                echo "Unsupported SDK/NTDDI version ${NTDDI} for Winstore"
            fi
        fi

        if [ "${COMPILING_WITH_CLANG14}" = "1" ]; then
            VLC_LDFLAGS="$VLC_LDFLAGS --start-no-unused-arguments"
            VLC_CFLAGS="$VLC_CFLAGS --start-no-unused-arguments"
            VLC_CXXFLAGS="$VLC_CXXFLAGS --start-no-unused-arguments"
        fi
        VLC_LDFLAGS="$VLC_LDFLAGS -Wl,-lwindowsapp"
        VLC_CFLAGS="$VLC_CFLAGS -Wl,-lwindowsapp"
        VLC_CXXFLAGS="$VLC_CXXFLAGS -Wl,-lwindowsapp"
        if [ "${COMPILING_WITH_CLANG14}" = "1" ]; then
            VLC_LDFLAGS="$VLC_LDFLAGS --end-no-unused-arguments"
            VLC_CFLAGS="$VLC_CFLAGS --end-no-unused-arguments"
            VLC_CXXFLAGS="$VLC_CXXFLAGS --end-no-unused-arguments"
        fi
    else
        SHORTARCH="$SHORTARCH-ucrt"
    fi

    VLC_LDFLAGS="$VLC_LDFLAGS -lucrt"
    if [ ! "$COMPILING_WITH_CLANG" -gt 0 ]; then
        # assume gcc
        NEWSPECFILE="$(pwd)/specfile-$SHORTARCH"
        # tell gcc to replace msvcrt with ucrtbase+ucrt
        $CC -dumpspecs | sed -e "s/-lmsvcrt/-lucrt/" > $NEWSPECFILE
        VLC_CFLAGS="$VLC_CFLAGS -specs=$NEWSPECFILE"
        VLC_CXXFLAGS="$VLC_CXXFLAGS -specs=$NEWSPECFILE"

        if [ -n "$WINSTORE" ]; then
            # trick to provide these libraries instead of -ladvapi32 -lshell32 -luser32 -lkernel32
            sed -i -e "s/-ladvapi32/-lwindowsapp/" $NEWSPECFILE
            sed -i -e "s/-lshell32//" $NEWSPECFILE
            sed -i -e "s/-luser32//" $NEWSPECFILE
            sed -i -e "s/-lkernel32//" $NEWSPECFILE
        fi
    fi
else
    # use the regular msvcrt
    VLC_CPPFLAGS="$VLC_CPPFLAGS -D__MSVCRT_VERSION__=0x700"
fi

if [ -n "$NTDDI" ]; then
    WINVER=$(echo ${NTDDI} |cut -c 1-6)
    VLC_CPPFLAGS="$VLC_CPPFLAGS -DNTDDI_VERSION=$NTDDI"
fi
if [ -z "$WINVER" ]; then
    # The current minimum for VLC is Windows 7
    WINVER=0x0601
fi
VLC_CPPFLAGS="$VLC_CPPFLAGS -D_WIN32_WINNT=${WINVER} -DWINVER=${WINVER}"

VLC_CFLAGS="$VLC_CPPFLAGS $VLC_CFLAGS"
VLC_CXXFLAGS="$VLC_CPPFLAGS $VLC_CXXFLAGS"

info "Building contribs"
echo $PATH

CONTRIB_PATH="${CONTRIB_PATH:-contrib}"
mkdir -p "$CONTRIB_PATH/contrib-$SHORTARCH"
cd "$CONTRIB_PATH"
CONTRIB_DIR="$(pwd -P)/$CONTRIB_PREFIX"
cd "contrib-$SHORTARCH"
CONTRIB_BUILD_DIR="$(pwd -P)"

if [ -n "$WITH_PDB" ]; then
    CONTRIBFLAGS="$CONTRIBFLAGS --enable-pdb"
    if [ "${COMPILING_WITH_CLANG14}" = "1" ]; then
        VLC_CFLAGS="$VLC_CFLAGS --start-no-unused-arguments"
        VLC_CXXFLAGS="$VLC_CXXFLAGS --start-no-unused-arguments"
        VLC_LDFLAGS="$VLC_LDFLAGS --start-no-unused-arguments"
    fi
    VLC_CFLAGS="$VLC_CFLAGS -g -gcodeview"
    VLC_CXXFLAGS="$VLC_CXXFLAGS -g -gcodeview"
    VLC_LDFLAGS="$VLC_LDFLAGS -Wl,-pdb="
    if [ -n "$PDB_MAP" ]; then
        VLC_CFLAGS="$VLC_CFLAGS -fdebug-prefix-map='$VLC_ROOT_PATH'='$PDB_MAP'"
        VLC_CXXFLAGS="$VLC_CXXFLAGS -fdebug-prefix-map='$VLC_ROOT_PATH'='$PDB_MAP'"
    fi
    if [ "${COMPILING_WITH_CLANG14}" = "1" ]; then
        VLC_CFLAGS="$VLC_CFLAGS --end-no-unused-arguments"
        VLC_CXXFLAGS="$VLC_CXXFLAGS --end-no-unused-arguments"
        VLC_LDFLAGS="$VLC_LDFLAGS --end-no-unused-arguments"
    fi
else
    VLC_CFLAGS="$VLC_CFLAGS -g"
    VLC_CXXFLAGS="$VLC_CXXFLAGS -g"
fi
if [ -n "$BREAKPAD" ]; then
     CONTRIBFLAGS="$CONTRIBFLAGS --enable-breakpad"
fi
if [ -n "$DISABLEGUI" ]; then
    CONTRIBFLAGS="$CONTRIBFLAGS --disable-qt --disable-qtsvg --disable-qtdeclarative --disable-qtshadertools"
fi
if [ -n "$WITH_LTO" ]; then
    CONTRIBFLAGS="$CONTRIBFLAGS --enable-lto"
fi

CONTRIBFLAGS="$CONTRIBFLAGS --enable-sections"
if [ "$WIN7_PACKAGE" = "yes" ]; then
    # The usual Rust target imports Win8 synchronization APIs. Avoid
    # pulling a Vulkan loader through libplacebo on this package, too.
    CONTRIBFLAGS="$CONTRIBFLAGS --disable-rav1e --disable-vulkan-loader --disable-libplacebo"
fi

if [ "$COMPILING_WITH_CLANG" -gt 0 ]; then
    # avoid using gcc-ar with the clang toolchain, if both are installed
    VLC_AR="$TRIPLET-ar"
    # avoid using gcc-ranlib with the clang toolchain, if both are installed
    VLC_RANLIB="$TRIPLET-ranlib"
    # force linking with the static C++ runtime of LLVM
    if [ "${COMPILING_WITH_CLANG14}" = "1" ]; then
        VLC_CXXFLAGS="$VLC_CXXFLAGS --start-no-unused-arguments"
        VLC_LDFLAGS="$VLC_LDFLAGS --start-no-unused-arguments"
    fi
    VLC_LDFLAGS="$VLC_LDFLAGS -Wl,-l:libunwind.a -Wl,-l:libpthread.a -static-libstdc++"
    VLC_CXXFLAGS="$VLC_CXXFLAGS -Wl,-l:libunwind.a"
    if [ "${COMPILING_WITH_CLANG14}" = "1" ]; then
        VLC_CXXFLAGS="$VLC_CXXFLAGS --end-no-unused-arguments"
        VLC_LDFLAGS="$VLC_LDFLAGS --end-no-unused-arguments"
    fi
    if [ "${COMPILING_WITH_CLANG16}" = "1" ]; then
        VLC_CFLAGS="$VLC_CFLAGS -mguard=cf"
        VLC_CXXFLAGS="$VLC_CXXFLAGS -mguard=cf"
        VLC_LDFLAGS="$VLC_LDFLAGS -mguard=cf"
    fi
fi

if [ -z "$PKG_CONFIG" ]; then
    if [ "$(unset PKG_CONFIG_LIBDIR; $TRIPLET-pkg-config --version 1>/dev/null 2>/dev/null || echo FAIL)" = "FAIL" ]; then
        # $TRIPLET-pkg-config DOESNT WORK
        # on Debian it pretends it works to autoconf
        VLC_PKG_CONFIG="pkg-config"
        if [ -z "$PKG_CONFIG_LIBDIR" ]; then
            VLC_PKG_CONFIG_LIBDIR="/usr/$TRIPLET/lib/pkgconfig:/usr/lib/$TRIPLET/pkgconfig"
        else
            VLC_PKG_CONFIG_LIBDIR="$PKG_CONFIG_LIBDIR:/usr/$TRIPLET/lib/pkgconfig:/usr/lib/$TRIPLET/pkgconfig"
        fi
    else
        VLC_PKG_CONFIG="$TRIPLET-pkg-config"
    fi
else
    VLC_PKG_CONFIG="$PKG_CONFIG"
fi

# generate the config.mak for contribs
test -e config.mak && unlink config.mak
exec 3>config.mak || return $?

printf '# This file was automatically generated!\n\n' >&3
if [ -n "$VLC_CPPFLAGS" ]; then
    printf '%s := %s\n' "CPPFLAGS" "${VLC_CPPFLAGS}" >&3
fi
if [ -n "$VLC_CFLAGS" ]; then
    printf '%s := %s\n' "CFLAGS" "${VLC_CFLAGS}" >&3
fi
if [ -n "$VLC_CXXFLAGS" ]; then
    printf '%s := %s\n' "CXXFLAGS" "${VLC_CXXFLAGS}" >&3
fi
if [ -n "$VLC_LDFLAGS" ]; then
    printf '%s := %s\n' "LDFLAGS" "${VLC_LDFLAGS}" >&3
fi
if [ -n "$VLC_AR" ]; then
    printf '%s := %s\n' "AR" "${VLC_AR}" >&3
fi
if [ -n "$VLC_RANLIB" ]; then
    printf '%s := %s\n' "RANLIB" "${VLC_RANLIB}" >&3
fi
if [ -n "$VLC_PKG_CONFIG" ]; then
    printf '%s := %s\n' "PKG_CONFIG" "${VLC_PKG_CONFIG}" >&3
fi
if [ -n "$VLC_PKG_CONFIG_LIBDIR" ]; then
    printf '%s := %s\n' "PKG_CONFIG_LIBDIR" "${VLC_PKG_CONFIG_LIBDIR}" >&3
fi


${VLC_ROOT_PATH}/contrib/bootstrap --host=$TRIPLET --prefix=../$CONTRIB_PREFIX $CONTRIBFLAGS

# Rebuild the contribs or use the prebuilt ones
if [ "$PREBUILT" = "yes" ]; then
    if [ -n "$VLC_PREBUILT_CONTRIBS_URL" ]; then
        make prebuilt PREBUILT_URL="$VLC_PREBUILT_CONTRIBS_URL" || PREBUILT_FAILED=yes
    else
        make prebuilt || PREBUILT_FAILED=yes
    fi
else
    PREBUILT_FAILED=yes
fi
make list
if [ -n "$PREBUILT_FAILED" ]; then
    make -j$JOBS fetch
    make -j$JOBS -k || make -j1
else
    make -j$JOBS tools
fi
cd "$BUILD_PATH"

# qmake must check the target SDK, not the Qt installation running the tools.
# A prebuilt SDK can predate Terrikon's Qt Network and Schannel requirements.
if [ -z "$DISABLEGUI" ]; then
    qt_bin="$CONTRIB_DIR/bin"
    if ! python3 "$VLC_ROOT_PATH/modules/gui/qt/scripts/static_dirs.py" \
        --qmake "$qt_bin/qmake6" --qtconf "$qt_bin/target_qt.conf" \
        --pro "$VLC_ROOT_PATH/modules/gui/qt/qt6.pro" \
        --builddir "$CONTRIB_BUILD_DIR/qt-sdk-check" --libs >/dev/null; then
        echo "The Windows target Qt SDK must provide Widgets Fusion, Qt Network and Schannel." >&2
        echo "Use a compatible contrib archive or rebuild contribs in a clean build directory without -p." >&2
        exit 1
    fi
fi

if [ "$PACKAGE" = "yes" ] && [ -n "$PREBUILT_FAILED" ]; then
    make -C "$CONTRIB_BUILD_DIR" package
fi

if [ "$CONTRIB_ONLY" = "yes" ]; then
    info "Contrib SDK ready: $CONTRIB_DIR"
    exit 0
fi

# configuration matching configure.sh (goom is called goom2, theora is theoradec+theoraenc)
MCONFIGFLAGS="-Dlua=enabled -Dflac=enabled -Dtheoradec=enabled -Dtheoraenc=enabled \
    -Davcodec=enabled -Dmerge-ffmpeg=true \
    -Dlibass=enabled -Dshout=enabled -Dgoom2=enabled \
    -Dvpx=enabled -Dzvbi=enabled -Dtelx=disabled $MCONFIGFLAGS"

MCONFIGFLAGS="$MCONFIGFLAGS --prefer-static"
PACKAGE_VARIANT=normal
if [ "$WIN7_PACKAGE" = "yes" ]; then
    PACKAGE_VARIANT=legacy
fi
CONFIGFLAGS="$CONFIGFLAGS --with-terrikon-package-variant=$PACKAGE_VARIANT"
MCONFIGFLAGS="$MCONFIGFLAGS -Dterrikon-package-variant=$PACKAGE_VARIANT"
if [ "$WIN7_PACKAGE" = "yes" ]; then
    # Also gate the VLC modules: prebuilt contribs can still expose them.
    CONFIGFLAGS="$CONFIGFLAGS --disable-rav1e --disable-vulkan --disable-libplacebo"
    MCONFIGFLAGS="$MCONFIGFLAGS -Drav1e=disabled -Dvulkan=disabled -Dlibplacebo=disabled"
fi
if [ "$RELEASE" != "yes" ]; then
     CONFIGFLAGS="$CONFIGFLAGS --enable-debug"
     MCONFIGFLAGS="$MCONFIGFLAGS --buildtype debugoptimized -Doptimization=g"
else
    if [ -z "$WITH_LTO" ]; then
        info "Warning: Link Time Optimization not used in Release mode (missing --enable-lto)"
    fi
     CONFIGFLAGS="$CONFIGFLAGS --disable-debug"
     MCONFIGFLAGS="$MCONFIGFLAGS --buildtype release -Doptimization=3"
fi
if [ "$I18N" != "yes" ]; then
     CONFIGFLAGS="$CONFIGFLAGS --disable-nls"
     MCONFIGFLAGS="$MCONFIGFLAGS -Dnls=disabled"
else
     CONFIGFLAGS="$CONFIGFLAGS --enable-nls"
     MCONFIGFLAGS="$MCONFIGFLAGS -Dnls=enabled"
fi
if [ -n "$BREAKPAD" ]; then
     CONFIGFLAGS="$CONFIGFLAGS --with-breakpad=$BREAKPAD"
fi
if [ -n "$WITH_PDB" ]; then
    CONFIGFLAGS="$CONFIGFLAGS --enable-pdb"
fi
if [ -n "$EXTRA_CHECKS" ]; then
    CONFIGFLAGS="$CONFIGFLAGS --enable-extra-checks"
    MCONFIGFLAGS="$MCONFIGFLAGS -Dextra_checks=true"
fi
if [ -n "$WITH_LTO" ]; then
    VLC_CFLAGS="$VLC_CFLAGS -flto"
    VLC_CXXFLAGS="$VLC_CXXFLAGS -flto"
    MCONFIGFLAGS="$MCONFIGFLAGS -Db_lto=true"
fi
if [ -n "$DISABLEGUI" ]; then
    CONFIGFLAGS="$CONFIGFLAGS --disable-qt --disable-skins2"
    MCONFIGFLAGS="$MCONFIGFLAGS -Dqt=disabled -Dskins2=disabled"
else
    CONFIGFLAGS="$CONFIGFLAGS --enable-qt --enable-skins2 --enable-update-check"
    MCONFIGFLAGS="$MCONFIGFLAGS -Dqt=enabled -Dskins2=enabled -Dupdate-check=enabled"
fi
if [ -n "$WINSTORE" ]; then
    CONFIGFLAGS="$CONFIGFLAGS --enable-winstore-app"
    MCONFIGFLAGS="$MCONFIGFLAGS -Dwinstore_app=true"
    # uses CreateFile to access files/drives outside of the app
    CONFIGFLAGS="$CONFIGFLAGS --disable-vcd"
    MCONFIGFLAGS="$MCONFIGFLAGS -Dvcd_module=false"
    # other modules that were disabled in the old UWP builds
    CONFIGFLAGS="$CONFIGFLAGS --disable-dxva2"
    MCONFIGFLAGS="$MCONFIGFLAGS -Ddxva2=disabled"

else
    CONFIGFLAGS="$CONFIGFLAGS --enable-caca"
    MCONFIGFLAGS="$MCONFIGFLAGS -Dcaca=enabled"
fi
if [ -n "$INSTALL_PATH" ]; then
    CONFIGFLAGS="$CONFIGFLAGS --with-packagedir=$INSTALL_PATH"
fi

if [ "$INSTALLER" = "n" ]; then
    COMPILEFLAGS="$COMPILEFLAGS V=1"
    MCOMPILEFLAGS="$MCOMPILEFLAGS --verbose"
fi

if [ -z "$WIXPATH" ]; then
    WIXPATH="$CONTRIB_DIR/bin"
fi

if [ -n "$BUILD_MESON" ]; then
    # disable alarm() calls in tests. The timeout is handled by meson
    VLC_CFLAGS="$VLC_CFLAGS -Dalarm="
    VLC_CXXFLAGS="$VLC_CXXFLAGS -Dalarm="

    mkdir -p $SHORTARCH-meson
    echo "*" > $SHORTARCH-meson/.gitignore
    rm -rf $SHORTARCH-meson/meson-private

    if [ -n "$WITH_PDB" ]; then
        VLC_LDFLAGS="$VLC_LDFLAGS -Wl,-pdb="
    fi

    if [ "$INSTALLER" = "n" ] || [ "$INSTALLER" = "r" ] || [ "$INSTALLER" = "u" ]; then
        MCONFIGFLAGS="$MCONFIGFLAGS -Dnsis=enabled"
    fi

    # generate the crossfile.meson
    test -e $SHORTARCH-meson/crossfile.meson && unlink $SHORTARCH-meson/crossfile.meson
    exec 3>$SHORTARCH-meson/crossfile.meson || return $?

    printf '# This file was automatically generated!\n\n' >&3
    printf '[binaries]\n' >&3
    printf 'c = '"'"'%s'"'"'\n' "$(command -v ${CC})" >&3
    printf 'cpp = '"'"'%s'"'"'\n' "$(command -v ${CXX:-$TRIPLET-g++})" >&3
    if [ -n "$VLC_AR" ]; then
        printf 'ar = '"'"'%s'"'"'\n' "$(command -v ${VLC_AR})" >&3
    fi
    if [ -n "$VLC_RANLIB" ]; then
        printf 'ranlib = '"'"'%s'"'"'\n' "$(command -v ${VLC_RANLIB})" >&3
    fi
    printf 'strip = '"'"'%s'"'"'\n' "$(command -v ${TRIPLET}-strip)" >&3
    if [ -n "$VLC_PKG_CONFIG" ]; then
        printf 'pkg-config = '"'"'%s'"'"'\n' "$(command -v ${VLC_PKG_CONFIG})" >&3
    fi
    printf 'windres = '"'"'%s'"'"'\n' "$(command -v ${TRIPLET}-windres)" >&3
    if [ -n "$VLC_EXE_WRAPPER" ]; then
        printf 'exe_wrapper = '"'"'%s'"'"'\n' "$(command -v "$VLC_EXE_WRAPPER")" >&3
    fi
    printf 'cmake = '"'"'%s'"'"'\n' "$(command -v cmake)" >&3
    if [ -z "$DISABLEGUI" ]; then
        printf 'qmake6 = '"'"'%s'"'"'\n' "$CONTRIB_DIR/bin/qmake6" >&3
    fi
    if [ -x "$(command -v ${CONTRIB_PREFIX}-luac)" ]; then
        printf 'luac = '"'"'%s'"'"'\n' "$(command -v ${CONTRIB_PREFIX}-luac)" >&3
    fi
    if [ -n "$WIN32_PATH_CMD" ]; then
        printf 'cygpath = '"'"'%s'"'"'\n' "$(command -v ${WIN32_PATH_CMD})" >&3
    fi
    if [ -e "${WIXPATH}/candle.exe" ]; then
        printf 'candle.exe = '"'"'%s'"'"'\n' "${WIXPATH}/candle.exe" >&3
    fi
    if [ -e "${WIXPATH}/light.exe" ]; then
        printf 'light.exe = '"'"'%s'"'"'\n' "${WIXPATH}/light.exe" >&3
    fi

    printf '\n[host_machine]\n' >&3
    printf 'system = '"'"'windows'"'"'\n' >&3
    printf 'cpu_family = '"'"'%s'"'"'\n' "${MESON_CPU_FAMILY}" >&3
    printf 'endian = '"'"'little'"'"'\n' >&3
    printf 'cpu = '"'"'%s'"'"'\n' "${ARCH}" >&3

    if [ -n "$INSTALL_PATH" ]; then
        MDESTDIR="$INSTALL_PATH"
    else
        MDESTDIR="${BUILD_PATH}/$SHORTARCH-meson/vlc-$SHORTARCH"
    fi
    # we don't want to install in <destdir>/usr/local, just <destdir>
    MCONFIGFLAGS="$MCONFIGFLAGS --prefix=$MDESTDIR"


    info "Configuring VLC"
    cd ${VLC_ROOT_PATH}
    meson setup ${BUILD_PATH}/$SHORTARCH-meson \
        -Dc_args="${VLC_CFLAGS}" -Dc_link_args="${VLC_LDFLAGS}" -Dcpp_args="${VLC_CXXFLAGS}" -Dcpp_link_args="${VLC_LDFLAGS}" \
        -Dcmake_prefix_path="$CONTRIB_DIR" \
        -Dterrikon-package-version="${TERRIKON_PACKAGE_VERSION:-}" \
        $MCONFIGFLAGS \
        --cross-file ${BUILD_PATH}/$SHORTARCH-meson/crossfile.meson \
        --cross-file "$CONTRIB_DIR/share/meson/cross/contrib.ini"

    info "Compiling"
    meson compile -j $JOBS -C ${BUILD_PATH}/$SHORTARCH-meson ${MCOMPILEFLAGS}

    MINSTALLFLAGS="--strip --no-rebuild $MINSTALLFLAGS"

    if [ "$INSTALLER" = "n" ]; then
        meson install -C ${BUILD_PATH}/$SHORTARCH-meson ${MINSTALLFLAGS}
        ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-win32-7zip

        if [ -z "$WINSTORE" ]; then
            ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-win32-zip
            # generate .exe installer
            ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-win32-exe
            # generate .msi installer
            ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-msi
        fi
    elif [ "$INSTALLER" = "r" ]; then
        meson dist -C ${BUILD_PATH}/$SHORTARCH-meson -j$JOBS --no-tests
        meson install -C ${BUILD_PATH}/$SHORTARCH-meson ${MINSTALLFLAGS}
        ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-win32-7zip

        if [ -z "$WINSTORE" ]; then
            ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-win32-zip
            # generate .exe installer
            ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-win32-exe
            # generate .msi installer
            ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-msi
        fi
    elif [ "$INSTALLER" = "u" ]; then
        meson install -C ${BUILD_PATH}/$SHORTARCH-meson ${MINSTALLFLAGS}
        ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-win32-7zip

        if [ -z "$WINSTORE" ]; then
            # generate .exe installer
            ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-win32-exe
            # generate .msi installer
            ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-msi
            sha512sum vlc-*-*.exe
            sha512sum vlc-*-*.msi
        fi
    elif [ "$INSTALLER" = "m" ]; then
        meson install -C ${BUILD_PATH}/$SHORTARCH-meson ${MINSTALLFLAGS}
        ninja -C ${BUILD_PATH}/$SHORTARCH-meson package-msi
    elif [ -n "$INSTALL_PATH" ]; then
        meson install -C ${BUILD_PATH}/$SHORTARCH-meson ${MINSTALLFLAGS}
    fi
else
    info "Bootstrapping"
    ${VLC_ROOT_PATH}/bootstrap

    mkdir -p $SHORTARCH
    echo "*" > $SHORTARCH/.gitignore
    cd $SHORTARCH

    # set environment that will be kept in config.status
    if [ -n "$VLC_CPPFLAGS" ]; then
        export CPPFLAGS="$VLC_CPPFLAGS"
    fi
    if [ -n "$VLC_CFLAGS" ]; then
        export CFLAGS="$VLC_CFLAGS"
    fi
    if [ -n "$VLC_CXXFLAGS" ]; then
        export CXXFLAGS="$VLC_CXXFLAGS"
    fi
    if [ -n "$VLC_LDFLAGS" ]; then
        export LDFLAGS="$VLC_LDFLAGS"
    fi
    if [ -n "$VLC_AR" ]; then
        export AR="$VLC_AR"
    fi
    if [ -n "$VLC_RANLIB" ]; then
        export RANLIB="$VLC_RANLIB"
    fi
    if [ -n "$VLC_PKG_CONFIG" ]; then
        export PKG_CONFIG="$VLC_PKG_CONFIG"
    fi
    if [ -n "$VLC_PKG_CONFIG_LIBDIR" ]; then
        export PKG_CONFIG_LIBDIR="$VLC_PKG_CONFIG_LIBDIR"
    fi

    info "Configuring VLC"
    ${SCRIPT_PATH}/configure.sh --host=$TRIPLET --with-contrib="$CONTRIB_DIR" --with-wix="$WIXPATH" $CONFIGFLAGS LTCFLAGS=-O0

    info "Compiling"
    make -j$JOBS ${COMPILEFLAGS}

    if [ "$INSTALLER" = "n" ]; then
        make package-win32-debug-7zip
        make -j$JOBS package-win32 package-msi
    elif [ "$INSTALLER" = "r" ]; then
        make package-win32
    elif [ "$INSTALLER" = "u" ]; then
        make -j$JOBS package-win32-release package-win32-exe package-msi
        sha512sum vlc-*-release.7z
        sha512sum vlc-*-*.exe
        sha512sum vlc-*-*.msi
    elif [ "$INSTALLER" = "m" ]; then
        make package-msi
    elif [ -n "$INSTALL_PATH" ]; then
        make package-win-common
    fi
fi
