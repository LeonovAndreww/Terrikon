/*****************************************************************************
 * ntservice.c: Windows NT/2K/XP service interface
 *****************************************************************************
 * Copyright (C) 2001-2004, 2010 VLC authors and VideoLAN
 *
 * Authors: Samuel Hocevar <sam@zoy.org>
 *          Gildas Bazin <gbazin@videolan.org>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#define VLC_MODULE_LICENSE VLC_LICENSE_GPL_2_PLUS
#include <vlc_common.h>
#include <vlc_plugin.h>
#include <vlc_interface.h>
#include <vlc_playlist.h>
#include <vlc_input_item.h>

#include <windows.h>
#include "../../src/win32/terrikon_ipc.h"

struct intf_sys_t
{
    HWND window;
    HANDLE ready;
    vlc_thread_t thread;
};

/* Brings the player's main window to the front: the biggest visible window
 * of this process that no other owns (the picture in picture one when it
 * is all that is shown). */
struct front_search
{
    HWND best;
    LONG area;
};

static BOOL CALLBACK FindFrontWindow(HWND hwnd, LPARAM data)
{
    struct front_search *search = (struct front_search *)data;
    DWORD pid;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId() || GetWindow(hwnd, GW_OWNER) != NULL
     || !IsWindowVisible(hwnd))
        return TRUE;
    RECT rect;
    if (!GetWindowRect(hwnd, &rect))
        return TRUE;
    LONG area = (rect.right - rect.left) * (rect.bottom - rect.top);
    if (area > search->area)
    {
        search->best = hwnd;
        search->area = area;
    }
    return TRUE;
}

static void BringToFront(void)
{
    struct front_search search = { NULL, 0 };
    EnumWindows(FindFrontWindow, (LPARAM)&search);
    if (search.best == NULL)
        return;
    /* asynchronous: the window is the interface thread's */
    if (IsIconic(search.best))
        ShowWindowAsync(search.best, SW_RESTORE);
    SetForegroundWindow(search.best);
}

static bool OpenFiles(intf_thread_t *intf, const COPYDATASTRUCT *message)
{
    if (message == NULL || message->dwData != IPC_MESSAGE ||
        message->lpData == NULL || message->cbData < sizeof(vlc_ipc_data_t) ||
        message->cbData > IPC_MAX_BYTES)
        return false;

    const vlc_ipc_data_t *data = message->lpData;
    const size_t bytes = message->cbData - sizeof(*data);
    if (GetTickCount64() >= data->deadline)
        return false;
    if (data->argc == 0)
        return bytes == 0;
    if (data->argc < 0 || (size_t)data->argc > bytes / (sizeof(size_t) + 1))
        return false;

    const char **args = vlc_alloc(data->argc, sizeof(*args));
    input_item_t **items = vlc_alloc(data->argc, sizeof(*items));
    size_t count = 0;
    bool accepted = false;
    if (args == NULL || items == NULL)
        goto out;

    size_t pos = 0;
    for (int i = 0; i < data->argc; ++i)
    {
        size_t length;
        if (bytes - pos < sizeof(length))
            goto out;
        memcpy(&length, &data->data[pos], sizeof(length));
        pos += sizeof(length);
        if (length <= 1 || length > bytes - pos ||
            memchr(&data->data[pos], '\0', length) != &data->data[pos + length - 1])
            goto out;
        args[i] = &data->data[pos];
        pos += length;
    }
    if (pos != bytes)
        goto out;

    for (int i = 0; i < data->argc;)
    {
        if (args[i][0] == ':' || strstr(args[i], "://") == NULL)
            goto out;
        input_item_t *item = input_item_New(args[i++], NULL);
        if (item == NULL)
            goto out;
        items[count++] = item;
        const int first = i;
        while (i < data->argc && args[i][0] == ':')
            ++i;
        // Options received from another process are not trusted, even
        // when it reports the same executable.
        input_item_AddOptions(item, i - first, args + first, 0);
    }

    vlc_playlist_t *playlist = vlc_intf_GetMainPlaylist(intf);
    vlc_playlist_Lock(playlist);
    if (GetTickCount64() < data->deadline &&
        vlc_playlist_Append(playlist, items, count) == VLC_SUCCESS)
    {
        accepted = true;
        if (!data->enqueue)
            vlc_playlist_Start(playlist);
    }
    vlc_playlist_Unlock(playlist);
out:
    while (count > 0)
        input_item_Release(items[--count]);
    free(items);
    free(args);
    return accepted;
}

static LRESULT CALLBACK WMCOPYWNDPROC(HWND hwnd, UINT uMsg,
                                      WPARAM wParam, LPARAM lParam)
{
    if (uMsg == WM_DESTROY)
        PostQuitMessage(0);
    else if (uMsg == WM_COPYDATA)
    {
        intf_thread_t *intf = (void *)(uintptr_t)GetWindowLongPtr(hwnd, GWLP_USERDATA);
        if (intf == NULL || !OpenFiles(intf, (const COPYDATASTRUCT *)lParam))
            return FALSE;
        // Media and options are now owned by the playlist, not the message.
        if (InSendMessage())
            ReplyMessage(TRUE);
        BringToFront();
        return TRUE;
    }
    return DefWindowProc(hwnd, uMsg, wParam, lParam);
}

static void *HelperThread(void *data)
{
    intf_thread_t *intf = data;
    intf_sys_t *sys = intf->p_sys;

    vlc_thread_set_name("vlc-ctrl-win");

    wchar_t name[64], exe[MAX_PATH];
    HWND ipcwindow = NULL;
    if (terrikon_IpcName(name, ARRAY_SIZE(name), exe))
        ipcwindow = CreateWindow(L"STATIC",                      /* name of window class */
                  name,                              /* window title bar text */
                  0,                                         /* window style */
                  0,                                 /* default X coordinate */
                  0,                                 /* default Y coordinate */
                  0,                                         /* window width */
                  0,                                        /* window height */
                  NULL,                                  /* no parent window */
                  NULL,                            /* no menu in this window */
                  GetModuleHandle(NULL),  /* handle of this program instance */
                  NULL) ;                               /* sent to WM_CREATE */

    if (ipcwindow != NULL)
    {
        SetWindowLongPtr(ipcwindow, GWLP_WNDPROC, (LONG_PTR)WMCOPYWNDPROC);
        SetWindowLongPtr(ipcwindow, GWLP_USERDATA, (LONG_PTR)data);
    }

    sys->window = ipcwindow;
    /* Signal the creation of the thread and events queue */
    SetEvent(sys->ready);

    MSG message;
    while (ipcwindow != NULL && GetMessage(&message, NULL, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessage(&message);
    }

    return NULL;
}

static int Open(vlc_object_t *obj)
{
    intf_thread_t *intf = (intf_thread_t *)obj;
    intf_sys_t *sys = malloc(sizeof (*sys));
    if (unlikely(sys == NULL))
        return VLC_ENOMEM;

    intf->p_sys = sys;

    /* Run the helper thread */
    sys->ready = CreateEvent(NULL, FALSE, FALSE, NULL);

    if (sys->ready == NULL || vlc_clone(&sys->thread, HelperThread, intf))
    {
        if (sys->ready != NULL)
            CloseHandle(sys->ready);
        free(sys);
        msg_Err(intf, "one instance mode DISABLED "
                 "(IPC helper thread couldn't be created)");
        return VLC_ENOMEM;
    }

    WaitForSingleObject(sys->ready, INFINITE);
    CloseHandle(sys->ready);
    if (sys->window == NULL)
    {
        vlc_join(sys->thread, NULL);
        free(sys);
        return VLC_EGENERIC;
    }
    return VLC_SUCCESS;
}

static void Close(vlc_object_t *obj)
{
    intf_thread_t *intf = (intf_thread_t *)obj;
    intf_sys_t *sys = intf->p_sys;

    PostMessage(sys->window, WM_CLOSE, 0, 0);
    vlc_join(sys->thread, NULL);
    free(sys);
}

vlc_module_begin()
    set_shortname(N_("WinMsg"))
    set_description(N_("Windows messages interface"))
    set_subcategory(SUBCAT_INTERFACE_CONTROL)
    set_capability("interface", 0)
    set_callbacks(Open, Close)
vlc_module_end()
