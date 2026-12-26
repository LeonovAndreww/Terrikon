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
 * matches, give the plugins that time again. Only if this fails, let the player
 * rebuild the cache once: loading every plugin can take minutes. */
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

/* Moves the time of the plugins from one value to another in a folder and its
 * subfolders. Files with a different time were changed by somebody and stay as
 * they are, so that the plugin loader notices them. The Qt plugin, by which a
 * shift is recognized, is left out: it must be the last one. path has the
 * capacity TERRIKON_PORTABLE_PATH_CAPACITY and is restored. */
static inline bool terrikon_CacheShiftFile(const wchar_t *path, long long from,
                                           long long to)
{
    struct _stati64 st;
    if (_wstati64(path, &st))
        return false;
    if (st.st_mtime != from)
        return true;
    HANDLE file = CreateFileW(path, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    FILETIME time;
    bool done = GetFileTime(file, NULL, NULL, &time);
    if (done)
    {
        ULARGE_INTEGER ticks = { .LowPart = time.dwLowDateTime,
                                 .HighPart = time.dwHighDateTime };
        ticks.QuadPart += (ULONGLONG)((to - from) * 10000000LL);
        time.dwLowDateTime = ticks.LowPart;
        time.dwHighDateTime = ticks.HighPart;
        done = SetFileTime(file, NULL, NULL, &time);
    }
    CloseHandle(file);
    return done && _wstati64(path, &st) == 0 && st.st_mtime == to;
}

static inline bool terrikon_CacheShiftFolder(wchar_t *path, long long from,
                                             long long to, int depth)
{
    const size_t length = wcslen(path);
    WIN32_FIND_DATAW entry;
    if (!terrikon_portable_append(path, TERRIKON_PORTABLE_PATH_CAPACITY, L"\\*"))
        return false;
    HANDLE find = FindFirstFileW(path, &entry);
    path[length] = L'\0';
    if (find == INVALID_HANDLE_VALUE)
        return false;
    bool done = true;
    do
    {
        const wchar_t *name = entry.cFileName;
        const size_t n = wcslen(name);
        const bool folder = entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
        if (folder ? !wcscmp(name, L".") || !wcscmp(name, L"..") || depth <= 0
                     || (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                   : n < 4 || _wcsicmp(name + n - 4, L".dll")
                     || !_wcsicmp(name, L"libqt_plugin.dll"))
            continue;
        done = terrikon_portable_append(path, TERRIKON_PORTABLE_PATH_CAPACITY, L"\\")
            && terrikon_portable_append(path, TERRIKON_PORTABLE_PATH_CAPACITY, name)
            && (folder ? terrikon_CacheShiftFolder(path, from, to, depth - 1)
                       : terrikon_CacheShiftFile(path, from, to));
        path[length] = L'\0';
    } while (done && FindNextFileW(find, &entry));
    FindClose(find);
    return done;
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
    const long long packaged = strtoll(text, NULL, 10);
    if (!read || _wstati64(terrikon_CachePath(cache, L"\\gui\\libqt_plugin.dll"), &st)
     || packaged == (long long)st.st_mtime)
        goto valid;
    if (packaged > 0
     && GetFileAttributesW(terrikon_CachePath(cache, L"\\plugins.dat")) != INVALID_FILE_ATTRIBUTES
     && *terrikon_CachePath(cache, L"") != L'\0'
     && terrikon_CacheShiftFolder(cache->path, st.st_mtime, packaged, 4)
     && terrikon_CacheShiftFile(terrikon_CachePath(cache, L"\\gui\\libqt_plugin.dll"),
                                st.st_mtime, packaged))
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
