/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_WIN32_IPC_H
#define TERRIKON_WIN32_IPC_H

#include <vlc_common.h>
#include <vlc_url.h>

enum {
    IPC_MESSAGE = 0x544b0201,
    IPC_WAIT_MS = 3000,
    IPC_MAX_BYTES = 1024 * 1024,
};

typedef struct
{
    uint64_t deadline;
    int argc;
    int enqueue;
    char data[];
} vlc_ipc_data_t;

/* Keep media paths relative to the sender, not to the receiver. */
static inline vlc_ipc_data_t *
terrikon_IpcArguments(int argc, const char *const argv[], bool enqueue, size_t *size)
{
    char **args = argc > 0 ? vlc_alloc(argc, sizeof(*args)) : NULL;
    if (argc > 0 && args == NULL)
        return NULL;

    vlc_ipc_data_t *data = NULL;
    size_t bytes = sizeof(*data);
    int count = 0;
    while (count < argc)
    {
        const char *arg = argv[count];
        if (count == 0 && arg[0] == ':')
            goto out;
        char *value = (arg[0] == ':' || strstr(arg, "://") != NULL)
                    ? strdup(arg) : vlc_path2uri(arg, NULL);
        if (value == NULL)
            goto out;
        args[count++] = value;
        size_t len = strlen(value) + 1;
        if (IPC_MAX_BYTES - bytes < sizeof(len) ||
            IPC_MAX_BYTES - bytes - sizeof(len) < len)
            goto out;
        bytes += sizeof(len) + len;
    }

    data = malloc(bytes);
    if (data == NULL)
        goto out;
    data->deadline = 0;
    data->argc = argc;
    data->enqueue = enqueue;
    char *slot = data->data;
    for (int i = 0; i < argc; ++i)
    {
        size_t len = strlen(args[i]) + 1;
        memcpy(slot, &len, sizeof(len));
        slot += sizeof(len);
        memcpy(slot, args[i], len);
        slot += len;
    }
    *size = bytes;
out:
    while (count > 0)
        free(args[--count]);
    free(args);
    return data;
}

#ifdef _WIN32
#include <windows.h>
#include <wctype.h>

/* Use the same process image for the startup lock and the receiver window.
 * Do not use a truncated name as an installation identifier. */
static inline bool terrikon_IpcName(wchar_t *name, size_t size, wchar_t exe[MAX_PATH])
{
    DWORD len = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (len == 0 || len == MAX_PATH)
        return false;
    uint32_t hash = 2166136261u;
    for (DWORD i = 0; i < len; ++i)
    {
        hash ^= (uint32_t)towlower(exe[i]);
        hash *= 16777619u;
    }
    int length = _snwprintf(name, size, L"Terrikon ipc " TEXT(VERSION) L" %08x", hash);
    return length >= 0 && (size_t)length < size;
}
#endif

#endif
