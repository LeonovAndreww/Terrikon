/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_PORTABLE_CACHE_H
#define TERRIKON_PORTABLE_CACHE_H

#include <terrikon_portable_win32.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/stat.h>

/* The plugin cache of the portable ZIP holds the exact time of each plugin.
 * ZIP and FAT keep local times, so extracting or copying the folder can shift
 * all of them, and every start would then load every plugin again. Packaging
 * gives all plugins one time and writes it to plugins.stamp. When it no longer
 * matches, let the player rebuild the cache once. */
struct terrikon_portable_cache {
    wchar_t *path;  /* "...\\plugins" */
    size_t length;
    long long time; /* of the plugins now, if the cache must be rebuilt */
    FILETIME written;
};

static inline const wchar_t *
terrikon_CachePath(struct terrikon_portable_cache *cache, const wchar_t *name)
{
    cache->path[cache->length] = L'\0';
    return terrikon_portable_append(cache->path, TERRIKON_PORTABLE_PATH_CAPACITY, name)
         ? cache->path : L"";
}

static inline FILETIME terrikon_CacheWritten(struct terrikon_portable_cache *cache)
{
    WIN32_FILE_ATTRIBUTE_DATA info = { 0 };
    GetFileAttributesExW(terrikon_CachePath(cache, L"\\plugins.dat"),
                         GetFileExInfoStandard, &info);
    return info.ftLastWriteTime;
}

static inline void terrikon_CacheClose(struct terrikon_portable_cache *cache)
{
    free(cache->path);
    cache->path = NULL;
}

/* profile: "...\\portable\\terrikon". Returns true to rebuild the cache; call
 * terrikon_CacheRebuilt() when the plugins are loaded. */
static inline bool terrikon_CacheIsStale(struct terrikon_portable_cache *cache,
                                         const wchar_t *profile)
{
    const size_t tail = wcslen(L"\\portable\\terrikon");
    cache->length = wcslen(profile);
    cache->path = malloc(TERRIKON_PORTABLE_PATH_CAPACITY * sizeof(*cache->path));
    if (cache->path == NULL || cache->length < tail
     || cache->length >= TERRIKON_PORTABLE_PATH_CAPACITY)
        goto valid;
    wcscpy(cache->path, profile);
    cache->length -= tail;
    if (*terrikon_CachePath(cache, L"\\plugins") == L'\0')
        goto valid;
    cache->length += wcslen(L"\\plugins");

    /* Also skips a read-only folder, where a rebuilt cache could not be kept */
    char text[32] = "";
    FILE *stamp = _wfopen(terrikon_CachePath(cache, L"\\plugins.stamp"), L"r+");
    if (stamp == NULL)
        goto valid;
    const bool read = fgets(text, sizeof(text), stamp) != NULL;
    fclose(stamp);

    /* The function that the plugin loader uses: it can report another time
     * for the same file after a daylight saving change. */
    struct _stati64 st;
    if (!read || _wstati64(terrikon_CachePath(cache, L"\\gui\\libqt_plugin.dll"), &st)
     || strtoll(text, NULL, 10) == (long long)st.st_mtime)
        goto valid;
    cache->time = st.st_mtime;
    cache->written = terrikon_CacheWritten(cache);
    return true;

valid:
    terrikon_CacheClose(cache);
    return false;
}

static inline void terrikon_CacheRebuilt(struct terrikon_portable_cache *cache)
{
    const FILETIME written = terrikon_CacheWritten(cache);
    if (CompareFileTime(&written, &cache->written) != 0)
    {
        FILE *stamp = _wfopen(terrikon_CachePath(cache, L"\\plugins.stamp"), L"w");
        if (stamp != NULL)
        {
            char text[32];
            _i64toa(cache->time, text, 10);
            fprintf(stamp, "%s\n", text);
            fclose(stamp);
        }
    }
    terrikon_CacheClose(cache);
}

#endif
