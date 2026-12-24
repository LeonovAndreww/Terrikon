/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The real start of the Windows player up to the core, which is not there.
 * Prints which crash handlers were registered, whether the log was told that
 * the switch could not be read, and the options left for the core. */
#include <stdio.h>
#include <windows.h>

static LPTOP_LEVEL_EXCEPTION_FILTER WINAPI
TestSetFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter);
#define SetUnhandledExceptionFilter TestSetFilter
#define HAVE_BREAKPAD 1
#include "../../bin/winvlc.c"

static bool own, breakpad, warned;

static LPTOP_LEVEL_EXCEPTION_FILTER WINAPI
TestSetFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter)
{
    own = filter != NULL;
    return NULL;
}

void CheckCrashDump(const wchar_t *path) { (void)path; }
void *InstallCrashHandler(const wchar_t *path)
{
    (void)path;
    breakpad = true;
    return &breakpad;
}
void ReleaseCrashHandler(void *handler) { (void)handler; }

static libvlc_instance_t instance;
static char leftover[1024];

libvlc_instance_t *libvlc_new(int argc, const char *const *argv)
{
    for (int i = 0; i < argc; ++i)
        if (strstr(argv[i], "crash") || strstr(argv[i], "film"))
        {
            strcat(leftover, " ");
            strcat(leftover, argv[i]);
        }
    return &instance;
}

void vlc_object_Log(vlc_object_t *obj, int prio, const char *module,
                    const char *file, unsigned line, const char *func,
                    const char *format, ...)
{
    (void)obj; (void)module; (void)file; (void)line; (void)func;
    warned |= prio == VLC_MSG_WARN && strstr(format, "crashdump-disabled");
}

int libvlc_InternalAddIntf(libvlc_int_t *vlc, const char *name)
{
    (void)vlc; (void)name;
    printf("own=%d breakpad=%d warned=%d%s\n", own, breakpad, warned, leftover);
    fflush(stdout);
    ExitProcess(0);
}

void libvlc_SetExitHandler(libvlc_int_t *vlc, void (*cb)(void *), void *data)
{ (void)vlc; (void)cb; (void)data; }
void libvlc_set_app_id(libvlc_instance_t *vlc, const char *a, const char *b, const char *c)
{ (void)vlc; (void)a; (void)b; (void)c; }
void libvlc_set_user_agent(libvlc_instance_t *vlc, const char *a, const char *b)
{ (void)vlc; (void)a; (void)b; }
void libvlc_InternalPlay(libvlc_int_t *vlc) { (void)vlc; }
void libvlc_release(libvlc_instance_t *vlc) { (void)vlc; }
