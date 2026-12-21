/* Shared configuration and per-instance state keys for Terrikon policy.
 * These are internal implementation details, not libvlc APIs. */
#ifndef VLC_TERRIKON_COMPAT_H
#define VLC_TERRIKON_COMPAT_H

#define TERRIKON_COMPAT_VBOX_ID "win7-vboxgl-gdi"
#define TERRIKON_COMPAT_VBOX_OPT "terrikon-compat-vboxgl-gdi"
#define TERRIKON_COMPAT_VBOX_ACTIVE "terrikon-compat-active-win7-vboxgl-gdi"
#define TERRIKON_COMPAT_CHILD_ID "win7-native-video-child"
#define TERRIKON_COMPAT_CHILD_OPT "qt-win7-child-video"
#define TERRIKON_COMPAT_RASTER_ID "win7-no-dwm-qt-raster"
#define TERRIKON_COMPAT_RASTER_OPT "terrikon-compat-win7-raster"
#define TERRIKON_COMPAT_JIT_ID "mingw-qt-regexp-no-jit"
#define TERRIKON_COMPAT_JIT_OPT "terrikon-compat-regexp-no-jit"
#define TERRIKON_COMPAT_EGL_ID "x11-qt-egl-overlay"
#define TERRIKON_COMPAT_EGL_OPT "terrikon-compat-x11-egl"
#define TERRIKON_COMPAT_WINE_DUMP_ID "wine-no-hang-dump"
#define TERRIKON_COMPAT_WINE_DUMP_OPT "terrikon-compat-wine-no-hang-dump"

static inline int terrikon_compat_choose(int applicable, int enabled, int explicit_choice)
{
    return applicable && enabled && !explicit_choice;
}

static inline int terrikon_implicit_vout(const char *module)
{
    return module == 0 || *module == '\0';
}
#endif
