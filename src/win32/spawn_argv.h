/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef VLC_WIN32_SPAWN_ARGV_H
#define VLC_WIN32_SPAWN_ARGV_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Preserve argv boundaries through the Windows CRT parser. UTF-8 can be
 * escaped before conversion to UTF-16 because all syntax bytes are ASCII. */
static inline char *vlc_win32_spawn_command(const char *const *argv)
{
    size_t capacity = 1;
    for (size_t i = 0; argv[i]; ++i) {
        size_t len = strlen(argv[i]);
        if (capacity > SIZE_MAX - 3 || len > (SIZE_MAX - capacity - 3) / 2)
            return NULL;
        capacity += len * 2 + 3;
    }
    char *command = malloc(capacity);
    if (!command)
        return NULL;
    char *out = command;
    for (size_t i = 0; argv[i]; ++i) {
        if (i)
            *out++ = ' ';
        *out++ = '"';
        size_t slashes = 0;
        for (const char *p = argv[i]; ; ++p) {
            if (*p == '\\') {
                ++slashes;
                continue;
            }
            size_t copies = (*p == '"' || !*p) ? 2 * slashes : slashes;
            while (copies--)
                *out++ = '\\';
            slashes = 0;
            if (!*p)
                break;
            if (*p == '"')
                *out++ = '\\';
            *out++ = *p;
        }
        *out++ = '"';
    }
    *out = '\0';
    return command;
}
#endif
