# RPM recipe for Terrikon: Fedora first, notes for RED OS and ALT below.
#
# A starting point: it has not been built on any of these systems yet. Lines
# marked TO VERIFY name packages or macros to look up in the repositories of
# the target. Build natively for each distribution, do not reuse an RPM: the
# interface uses private Qt headers, so it also has to be rebuilt for each Qt
# update.
#
# Nothing is downloaded here. Source0 is made beforehand from a bootstrapped
# tree ("make dist"), so the build needs neither git nor ./bootstrap.
#
# RED OS 8: TO VERIFY that Qt is 6.8 or later and which FFmpeg is offered.
#   RED OS 7 is expected to be too old for the compiler and Qt.
# ALT p11: use "%%configure" and "%%make_build" of rpm-build as here; the
#   filters of automatic dependencies differ, see "ALT" below. TO VERIFY the
#   -devel names, ALT prefers libfoo-devel.
# Fedora: the FFmpeg of the base repository lacks some codecs; nothing to do
#   here, users replace it.

%global upstream_version 4.0.0-dev

Name:           terrikon
Version:        4.0.0
# Release tags are v4.0.0-terrikon.N: 0.N keeps them below a final 4.0.0
Release:        0.7.terrikon%{?dist}
Summary:        Media player based on VLC
License:        GPL-2.0-or-later AND LGPL-2.1-or-later
URL:            https://github.com/LeonovAndreww/Terrikon
Source0:        vlc-%{upstream_version}.tar.xz

BuildRequires:  gcc
BuildRequires:  gcc-c++
BuildRequires:  make
BuildRequires:  bison
BuildRequires:  flex
BuildRequires:  gettext
BuildRequires:  desktop-file-utils
BuildRequires:  libappstream-glib
BuildRequires:  pkgconfig(dbus-1) >= 1.6.0
BuildRequires:  pkgconfig(gnutls) >= 3.7.0
# Interface. TO VERIFY: the package with the private headers and the QML and
# shader tools (Fedora: qt6-qtbase-private-devel, qt6-qtshadertools-devel).
BuildRequires:  pkgconfig(Qt6Core) >= 6.8
BuildRequires:  pkgconfig(Qt6Widgets) >= 6.8
BuildRequires:  pkgconfig(Qt6Svg) >= 6.8
BuildRequires:  pkgconfig(Qt6Network) >= 6.8
BuildRequires:  pkgconfig(Qt6Quick) >= 6.8
BuildRequires:  pkgconfig(Qt6QuickControls2) >= 6.8
BuildRequires:  qt6-qtbase-private-devel
BuildRequires:  qt6-qtdeclarative-devel
BuildRequires:  qt6-qtshadertools-devel
# Media library. TO VERIFY: distributions may not have 0.15.x yet; without it
# the home page and the library are missing.
BuildRequires:  pkgconfig(medialibrary) >= 0.15
# Playback. TO VERIFY the FFmpeg flavour (ffmpeg-free-devel in Fedora).
BuildRequires:  pkgconfig(libavcodec) >= 58.134.100
BuildRequires:  pkgconfig(libavformat) >= 58.76.100
BuildRequires:  pkgconfig(libswscale)
BuildRequires:  pkgconfig(libplacebo) >= 4.192
BuildRequires:  pkgconfig(freetype2)
BuildRequires:  pkgconfig(fribidi)
BuildRequires:  pkgconfig(harfbuzz)
BuildRequires:  pkgconfig(fontconfig)
BuildRequires:  pkgconfig(libass)
BuildRequires:  pkgconfig(taglib)
BuildRequires:  pkgconfig(alsa)
BuildRequires:  pkgconfig(libpulse)
BuildRequires:  pkgconfig(libpipewire-0.3)
BuildRequires:  pkgconfig(xcb) >= 1.8
BuildRequires:  pkgconfig(wayland-client) >= 1.19.91
BuildRequires:  pkgconfig(wayland-protocols)
BuildRequires:  pkgconfig(libva)
# Scripts. TO VERIFY that luac has the version of the library.
BuildRequires:  pkgconfig(lua) >= 5.1
BuildRequires:  lua

Requires:       hicolor-icon-theme
# QML modules are loaded at run time and are not found automatically.
# TO VERIFY the package names.
Requires:       qt6-qtdeclarative
Requires:       qt6-qtsvg
# Clips and downloads use the programs of the system when they are installed.
Recommends:     ffmpeg
Recommends:     yt-dlp

# The private libraries have the sonames of VLC: they must not satisfy the
# dependencies of other packages, nor bring in VLC for ours.
%global __provides_exclude_from ^%{_libdir}/terrikon/.*$
%global __requires_exclude ^libvlc.*\\.so.*$
# ALT, instead of the two lines above (TO VERIFY):
#   %%add_findprov_skiplist %%_libdir/terrikon/*
#   %%filter_from_requires /^libvlc.*\.so/d

%description
Terrikon is a personal fork of VLC 4 with a new interface: a home page, a
media library, a music player and clips. It has its own directories, settings
and desktop entry and can be installed beside VLC.

%prep
%autosetup -n vlc-%{upstream_version}

%build
# Libraries go to %%{_libdir}/terrikon, data to %%{_datadir}/terrikon.
# The package manager updates the player: no update check.
%configure \
    --disable-static \
    --disable-update-check \
    --disable-rust \
    --enable-qt \
    --enable-dbus \
    --with-kde-solid=%{_datadir}/solid/actions
%make_build

%install
%make_install
# Not a development package, and VLC's documentation is not needed here
rm -rf %{buildroot}%{_includedir}/terrikon \
       %{buildroot}%{_libdir}/terrikon/pkgconfig \
       %{buildroot}%{_docdir}/terrikon
find %{buildroot} \( -name '*.la' -o -name '*.a' \) -delete
find %{buildroot}%{_libdir}/terrikon -maxdepth 1 -name 'libvlc*.so' -type l -delete
# Stripping changes the plugins after the cache was made: see posttrans
rm -f %{buildroot}%{_libdir}/terrikon/vlc/plugins/plugins.dat
touch %{buildroot}%{_libdir}/terrikon/vlc/plugins/plugins.dat

%check
sh test/terrikon/check_unix_install.sh %{buildroot}
desktop-file-validate %{buildroot}%{_datadir}/applications/terrikon.desktop
appstream-util validate-relax --nonet \
    %{buildroot}%{_metainfodir}/io.github.leonovandreww.terrikon.metainfo.xml

%posttrans
%{_libexecdir}/terrikon/vlc/vlc-cache-gen %{_libdir}/terrikon/vlc/plugins >/dev/null 2>&1 || :

%files
%license COPYING COPYING.LIB
%doc AUTHORS THANKS README.md
%{_bindir}/terrikon
%{_bindir}/?terrikon
%{_bindir}/terrikon-wrapper
%{_libdir}/terrikon/
%ghost %{_libdir}/terrikon/vlc/plugins/plugins.dat
%{_libexecdir}/terrikon/
%{_datadir}/terrikon/
%{_datadir}/applications/terrikon*.desktop
%{_datadir}/icons/hicolor/*/apps/terrikon.*
%{_datadir}/solid/actions/terrikon-*.desktop
%{_metainfodir}/io.github.leonovandreww.terrikon.metainfo.xml
%{_mandir}/man1/terrikon*.1*

%changelog
* Thu Dec 24 2026 LeonovAndreww <LeonovAndreww@users.noreply.github.com> - 4.0.0-0.7.terrikon
- First packaging draft
