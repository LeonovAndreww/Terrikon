#include <assert.h>
#include <stdio.h>
#include <vlc_common.h>
#include <vlc_modules.h>
#include <vlc_terrikon_compat.h>

#include "modules/modules.h"
#include "video_output/win7_display_policy.h"

static const char *gl_shortcuts[] = { "glwin32" };
static const char *gdi_shortcuts[] = { "wingdi" };
static module_t gl = { .i_score = 200, .i_shortcuts = 1, .pp_shortcuts = gl_shortcuts };
static module_t gdi = { .i_score = 110, .i_shortcuts = 1, .pp_shortcuts = gdi_shortcuts };
static module_t *available[] = { &gl, &gdi };
static size_t count = 2;

size_t module_list_cap(module_t *const **restrict entries, const char *capability)
{
    assert(!strcmp(capability, "vout display"));
    *entries = available;
    return count;
}

int main(void)
{
    for (int applicable = 0; applicable <= 1; ++applicable)
        for (int enabled = 0; enabled <= 1; ++enabled)
            for (int explicit = 0; explicit <= 1; ++explicit)
                assert(terrikon_compat_choose(applicable, enabled, explicit) ==
                       (applicable && enabled && !explicit));
    assert(vout_requests_gl("D3D9,ANY"));
    assert(vout_requests_gl("glwin32,none"));
    assert(!vout_requests_gl("wingdi,none"));
    assert(!vout_requests_gl(NULL));
    assert(terrikon_implicit_vout(NULL));
    assert(terrikon_implicit_vout(""));
    assert(!terrikon_implicit_vout("any"));
    assert(!terrikon_implicit_vout("glwin32"));
    assert(vout_is_automatic(NULL));
    assert(vout_is_automatic(""));
    assert(vout_is_automatic("any"));
    assert(vout_is_automatic("ANY"));
    assert(!vout_is_automatic("a"));
    assert(!vout_is_automatic("glwin32"));
    assert(!vout_is_automatic("glwin32,any"));
    assert(!vout_is_automatic("wingdi,none"));
    assert(!vout_is_automatic("none"));

    assert(vout_is_vbox_gl(L"VBoxGL", false));
    assert(vout_is_vbox_gl(L"C:\\Windows\\System32\\VBOXGL.DLL", false));
    assert(vout_is_vbox_gl(L"system32/vBoxGL.dLl", false));
    assert(!vout_is_vbox_gl(L"", false));
    assert(!vout_is_vbox_gl(L"opengl32.dll", false));
    assert(!vout_is_vbox_gl(L"C:\\VBoxGL\\opengl32.dll", false));
    assert(!vout_is_vbox_gl(L"VBoxGL.dll.bak", false));
    assert(!vout_is_vbox_gl(L"OtherVBoxGL.dll", false));
    assert(!vout_is_vbox_gl(L"VBoxDX.dll", false));
    assert(vout_classify_registered_icd(L"VBoxGL", 7, false, false) == VOUT_ICD_VBOXGL);
    assert(vout_classify_registered_icd(L"VBoxGL\0", 8, true, false) == VOUT_ICD_VBOXGL);
    assert(vout_classify_registered_icd(L"VBoxGL\0Unknown", 15, true, false) == VOUT_ICD_UNKNOWN);
    assert(vout_classify_registered_icd(L"VBoxGL", 7, true, false) == VOUT_ICD_UNKNOWN);
    assert(vout_classify_registered_icd(L"VBoxGL", 6, false, false) == VOUT_ICD_UNKNOWN);

    assert(vout_classify_registered_icd(L"MicrosoftICD", 13, false, false) == VOUT_ICD_OTHER);
    assert(vout_is_vbox_gl(L"VBoxGL-x86.dll", true));
    assert(!vout_is_vbox_gl(L"VBoxGL-x86.dll", false));
    assert(!vout_is_vbox_gl(L"VBoxGL-x86.dll.old", true));

    module_t **matches;
    size_t strict;
    assert(vlc_module_match("vout display", "glwin32", true, &matches, &strict) == 1);
    assert(strict == 1 && matches[0] == &gl);
    free(matches);
    assert(vlc_module_match("vout display", "any", true, &matches, &strict) == 2);
    assert(strict == 0 && matches[0] == &gl);
    free(matches);
    assert(vlc_module_match("vout display", "wingdi,none", true, &matches, &strict) == 1);
    assert(matches[0] == &gdi);
    free(matches);
    count = 1; // Windows GDI plug-in absent; do not fall through to OpenGL.
    assert(vlc_module_match("vout display", "wingdi,none", true, &matches, &strict) == 0);
    free(matches);
    puts("Win7 vout policy and VLC module matching passed");
}
