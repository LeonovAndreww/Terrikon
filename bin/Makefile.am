# Building vlc
#
if BUILD_VLC
if HAVE_OSX
bin_PROGRAMS = vlc-osx
noinst_PROGRAMS = vlc-osx-static
else
bin_PROGRAMS = terrikon
noinst_PROGRAMS = terrikon-static
endif
endif
EXTRA_DIST = vlc_win32_rc.rc.in
CLEANFILES = vlc_win32_rc.rc

SUFFIXES = .rc.in .rc

AM_CPPFLAGS = $(CPPFLAGS_vlc)
AM_CFLAGS = $(CFLAGS_vlc)
noinst_LTLIBRARIES =
if HAVE_DBUS
AM_CPPFLAGS += -DHAVE_DBUS
endif
if HAVE_EMSCRIPTEN
AM_CFLAGS += -sMAIN_MODULE=1
endif

#
# Main Terrikon executable
#
terrikon_LDADD = ../lib/libvlc.la ../src/libvlccore.la
terrikon_CPPFLAGS = $(AM_CPPFLAGS)
if !HAVE_WIN32
terrikon_SOURCES = vlc.c override.c terrikon_media_helper.h
terrikon_LDADD += $(LIBDL)
else
terrikon_SOURCES = winvlc.c terrikon_portable_import.c terrikon_portable_import.h \
	terrikon_portable_cache.h terrikon_crashdump.h terrikon_media_helper.h
EXTRA_terrikon_DEPENDENCIES = vlc_win32_rc.$(OBJEXT)
terrikon_LDFLAGS = -mwindows -Wc,-static
terrikon_LDADD += -lole32 vlc_win32_rc.$(OBJEXT)
libbreakpad_wrapper_la_SOURCES = breakpad.cpp
libbreakpad_wrapper_la_LIBADD = $(BREAKPAD_LIBS)
libbreakpad_wrapper_la_LDFLAGS = -static
libbreakpad_wrapper_la_CXXFLAGS = $(AM_CXXFLAGS) $(BREAKPAD_CFLAGS) -DBREAKPAD_URL=\"@BREAKPAD_URL@\"
if HAVE_BREAKPAD
noinst_LTLIBRARIES += libbreakpad_wrapper.la
terrikon_LDADD += libbreakpad_wrapper.la -lstdc++ -lwininet
EXTRA_terrikon_DEPENDENCIES += libbreakpad_wrapper.la
terrikon_CPPFLAGS += -DHAVE_BREAKPAD
endif
endif

vlc_osx_SOURCES = darwinvlc.m
vlc_osx_CPPFLAGS = $(AM_CPPFLAGS)
vlc_osx_LDFLAGS = $(LDFLAGS_vlc) -Wl,-framework,CoreFoundation,-framework,Cocoa
vlc_osx_LDFLAGS += -Xlinker -rpath -Xlinker "$(libdir)"
if HAVE_BREAKPAD
vlc_osx_LDFLAGS += -Wl,-framework,Breakpad
vlc_osx_OBJCFLAGS = -F$(CONTRIB_DIR)/Frameworks
vlc_osx_CPPFLAGS += -DHAVE_BREAKPAD
endif
vlc_osx_LDADD = ../lib/libvlc.la

vlc_osx_static_SOURCES = $(vlc_osx_SOURCES)
vlc_osx_static_CPPFLAGS = $(vlc_osx_CPPFLAGS)
vlc_osx_static_OBJCFLAGS = $(AM_OBJCFLAGS) \
	-DTOP_BUILDDIR=\"$(abs_top_builddir)\" \
	-DTOP_SRCDIR=\"$(abs_top_srcdir)\" \
	$(NULL)
vlc_osx_static_LDFLAGS = $(vlc_osx_LDFLAGS) -static
vlc_osx_static_LDFLAGS += -Xlinker -rpath -Xlinker "@executable_path/../lib/.libs/"
vlc_osx_static_LDFLAGS += -Xlinker -rpath -Xlinker "@executable_path/../src/.libs/"
vlc_osx_static_LDFLAGS += -Xlinker -rpath -Xlinker "@executable_path/../Frameworks/"
vlc_osx_static_LDADD = $(vlc_osx_LDADD)
if HAVE_BREAKPAD
vlc_osx_static_LDFLAGS += -Wl,-framework,Breakpad
vlc_osx_static_OBJCFLAGS += -F$(CONTRIB_DIR)/Frameworks
endif


#
# Static (debug) Terrikon executable
#
terrikon_static_SOURCES = $(terrikon_SOURCES)
terrikon_static_CFLAGS = $(AM_CFLAGS) \
	-DTOP_BUILDDIR=\"$(abs_top_builddir)\" \
	-DTOP_SRCDIR=\"$(abs_top_srcdir)\" \
	$(NULL)
terrikon_static_CPPFLAGS = $(terrikon_CPPFLAGS)
EXTRA_terrikon_static_DEPENDENCIES = $(EXTRA_terrikon_DEPENDENCIES)
terrikon_static_LDADD = $(terrikon_LDADD)
terrikon_static_LDFLAGS = $(terrikon_LDFLAGS) -no-install -static

#
# Root wrapper
#
if BUILD_VLC
if !HAVE_WIN32
if !HAVE_OS2
bin_PROGRAMS += terrikon-wrapper
endif
endif
endif
terrikon_wrapper_SOURCES = rootwrap.c
terrikon_wrapper_LDADD = $(SOCKET_LIBS)

vlc_win32_rc.rc: $(top_builddir)/config.status vlc_win32_rc.rc.in
	cd "$(top_builddir)" && \
	$(SHELL) ./config.status --file="bin/$@"

vlc_win32_rc.$(OBJEXT): vlc_win32_rc.rc $(top_builddir)/extras/package/win32/vlc.exe.manifest
	$(WINDRES) --include-dir $(top_srcdir)/share/icons --include-dir $(top_builddir)/extras/package/win32 -i $< -o $@

#
# Plug-ins cache generator
#
if HAVE_DYNAMIC_PLUGINS
pkglibexec_PROGRAMS = vlc-cache-gen
endif
vlc_cache_gen_SOURCES = cachegen.c
vlc_cache_gen_LDADD = \
	$(GNUGETOPT_LIBS) \
	../compat/libcompat.la \
	../lib/libvlc.la
if HAVE_WIN32
vlc_cache_gen_LDADD += vlc_win32_rc.$(OBJEXT)
vlc_cache_gen_LDFLAGS = -Wc,-static
EXTRA_vlc_cache_gen_DEPENDENCIES = vlc_win32_rc.$(OBJEXT)
endif

if HAVE_PARTIAL_LINKING
AM_CPPFLAGS += -DVLC_PARTIAL_LINKING -I $(builddir)/../modules/
if !HAVE_WIN32
terrikon_SOURCES += vlc_static_modules.c
endif
vlc_osx_SOURCES += vlc_static_modules.c
terrikon_LDADD += ../modules/libvlc_static_modules.la
vlc_osx_LDADD += ../modules/libvlc_static_modules.la
endif

#
# Plug-ins cache
#
if HAVE_DYNAMIC_PLUGINS
noinst_DATA = ../modules/plugins.dat
endif
MOSTLYCLEANFILES = $(noinst_DATA)

if HAVE_OSX
if BUILD_VLC
install-data-local:
	cd "$(DESTDIR)$(bindir)"; mv vlc-osx vlc

endif
endif

.PHONY: ../modules/plugins.dat

../modules/plugins.dat: vlc-cache-gen$(EXEEXT)
	$(AM_V_at)rm -f ../modules/plugins.dat
	$(AM_V_GEN)if test "$(build)" = "$(host)"; then \
		./vlc-cache-gen$(EXEEXT) `cd "../modules" ; pwd -P` ; \
	else \
		echo "Cross-compilation: cache generation skipped!" ; \
	fi

include preparser/Makefile.am
