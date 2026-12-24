/*****************************************************************************
 * specific.c: Win32 specific initialization
 *****************************************************************************
 * Copyright (C) 2001-2004, 2010 VLC authors and VideoLAN
 *
 * Authors: Samuel Hocevar <sam@zoy.org>
 *          Gildas Bazin <gbazin@videolan.org>
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#ifndef UNICODE
# define UNICODE
#endif
#include <vlc_common.h>
#include "../libvlc.h"
#include "../lib/libvlc_internal.h"

#include <winsock2.h>
#include "terrikon_ipc.h"

static int system_InitWSA(int hi, int lo)
{
    WSADATA data;

    if (WSAStartup(MAKEWORD(hi, lo), &data) == 0)
    {
        if (LOBYTE(data.wVersion) == 2 && HIBYTE(data.wVersion) == 2)
            return 0;
        /* Winsock DLL is not usable */
        WSACleanup( );
    }
    return -1;
}

/**
 * Initializes Winsock.
 */
void system_Init(void)
{
    if (system_InitWSA(2, 2) && system_InitWSA(1, 1))
        fputs("Error: cannot initialize Winsocks\n", stderr);
}

/*****************************************************************************
 * system_Configure: check for system specific configuration options.
 *****************************************************************************/

#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
static bool same_installation(HWND window, const wchar_t *exe, DWORD *pid)
{
    if (!GetWindowThreadProcessId(window, pid))
        return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, *pid);
    if (process == NULL)
        return false;
    wchar_t path[MAX_PATH];
    DWORD length = ARRAY_SIZE(path);
    bool matches = QueryFullProcessImageNameW(process, 0, path, &length)
        && CompareStringOrdinal(exe, -1, path, -1, TRUE) == CSTR_EQUAL;
    CloseHandle(process);
    return matches;
}
#endif

void system_Configure( libvlc_int_t *p_this, int i_argc, const char *const ppsz_argv[] )
{
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    /* Every instance takes the files of the next ones: a player started on
     * its own, then a file opened from the explorer, gave two players, the
     * second without its media library (its base is the first's). Files
     * are passed as before, when asked to; a start without any is always
     * passed: it brings the player that runs to the front instead of
     * opening a second one, unless this was turned off. */
    const bool pass_files = var_InheritBool( p_this, "one-instance" )
     || ( var_InheritBool( p_this, "one-instance-when-started-from-file" )
       && var_InheritBool( p_this, "started-from-file" ) );
    /* Only the player: the preparser runs several processes on libvlc, and
     * each after the first, taken for a second start, went away (folders
     * could no longer be read: the media library dropped them) */
    if( !var_InheritBool( p_this, "terrikon-player" ) && !pass_files )
        return;
    wchar_t name[64], exe[MAX_PATH];
    if (!terrikon_IpcName(name, ARRAY_SIZE(name), exe))
        return;

    // The mutex serializes receiver startup; the receiver window, not a
    // leaked handle, identifies a running instance.
    HANDLE mutex = CreateMutex(NULL, FALSE, name);
    if (mutex == NULL)
        return;
    DWORD wait = WaitForSingleObject(mutex, IPC_WAIT_MS);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
    {
        CloseHandle(mutex);
        msg_Warn(p_this, "The Terrikon receiver is not ready; opening here");
        return;
    }
    HWND window = FindWindowW(L"Static", name);
    if (window == NULL)
        libvlc_InternalAddIntf(p_this, "win_msg,none");
    ReleaseMutex(mutex);
    CloseHandle(mutex);

    if (window == NULL || (!pass_files && (i_argc > 0
         || !var_InheritBool(p_this, "terrikon-raise-running"))))
        return;

    DWORD pid;
    if (!same_installation(window, exe, &pid) || pid == GetCurrentProcessId())
        return;
    AllowSetForegroundWindow(pid);

    size_t size;
    vlc_ipc_data_t *data = terrikon_IpcArguments(i_argc, ppsz_argv,
        var_InheritBool(p_this, "playlist-enqueue"), &size);
    if (data == NULL)
        return;
    data->deadline = GetTickCount64() + IPC_WAIT_MS;
    COPYDATASTRUCT message = { IPC_MESSAGE, (DWORD)size, data };
    DWORD_PTR accepted = FALSE;
    LRESULT delivered = SendMessageTimeoutW(window, WM_COPYDATA, 0, (LPARAM)&message,
                                             SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT,
                                             IPC_WAIT_MS, &accepted);
    free(data);

    if (!delivered || !accepted)
    {
        msg_Warn(p_this, "The Terrikon receiver did not accept the request; opening here");
        return;
    }
    system_End();
    exit(0);
#endif
}

/**
 * Cleans up after system_Init() and system_Configure().
 */
void system_End(void)
{
    /* XXX: In theory, we should not call this if WSAStartup() failed. */
    WSACleanup();
}
