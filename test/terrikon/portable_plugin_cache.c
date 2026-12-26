/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Run by check_portable_startup.sh in a writable, empty directory. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <windows.h>

/* Check the actual sharing mode while the repair writes a timestamp. A
 * second launch must not enter the same repair during this interval. */
static bool check_shift_lock;
static bool observed_shift;
static BOOL WINAPI check_set_time(HANDLE, const FILETIME *, const FILETIME *, const FILETIME *);
#define SetFileTime check_set_time
#include "terrikon_portable_cache.h"
#undef SetFileTime

static BOOL WINAPI check_set_time(HANDLE file, const FILETIME *creation,
                                  const FILETIME *access, const FILETIME *written)
{
    if (check_shift_lock)
    {
        FILE *second = _wfopen(L"plugins\\plugins.stamp", L"r+");
        assert(second == NULL);
        observed_shift = true;
    }
    return SetFileTime(file, creation, access, written);
}

static void put(const wchar_t *path, const char *text)
{
    FILE *file = _wfopen(path, L"w");
    assert(file != NULL && fputs(text, file) >= 0 && fclose(file) == 0);
}

static void set_time(const wchar_t *path, long long time)
{
    const ULONGLONG ticks = (time + 11644473600LL) * 10000000;
    const FILETIME ft = { (DWORD)ticks, (DWORD)(ticks >> 32) };
    HANDLE file = CreateFileW(path, FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
    assert(file != INVALID_HANDLE_VALUE && SetFileTime(file, NULL, NULL, &ft));
    CloseHandle(file);
}

static long long get_time(const wchar_t *path)
{
    struct _stati64 st;
    assert(_wstati64(path, &st) == 0);
    return st.st_mtime;
}

int main(void)
{
    const wchar_t *profile = L".\\portable\\terrikon";
    const wchar_t *plugin = L"plugins\\gui\\libqt_plugin.dll";
    const wchar_t *stamp = L"plugins\\plugins.stamp", *data = L"plugins\\plugins.dat";
    struct terrikon_portable_cache cache;
    struct _stati64 st;
    char text[32];

    assert(CreateDirectoryW(L"plugins", NULL) && CreateDirectoryW(L"plugins\\gui", NULL));
    put(plugin, "plugin");
    set_time(plugin, 1700000000);
    assert(!terrikon_CacheIsStale(&cache, profile)); /* packaged without a cache */
    assert(_wstati64(plugin, &st) == 0);
    _i64toa(st.st_mtime, text, 10);
    put(stamp, text);
    put(data, "packaged");
    assert(!terrikon_CacheIsStale(&cache, profile));

    /* Extracted in another time zone, in a folder that cannot be changed */
    set_time(plugin, 1700000000 + 3 * 3600);
    assert(SetFileAttributesW(stamp, FILE_ATTRIBUTE_READONLY));
    assert(!terrikon_CacheIsStale(&cache, profile));
    assert(SetFileAttributesW(stamp, FILE_ATTRIBUTE_NORMAL));

    /* Extracted in another time zone: the times are restored, no rebuild */
    const wchar_t *codec = L"plugins\\codec\\libcodec_plugin.dll";
    const wchar_t *changed = L"plugins\\codec\\libchanged_plugin.dll";
    const long long packaged = strtoll(text, NULL, 10);
    assert(CreateDirectoryW(L"plugins\\codec", NULL));
    put(codec, "codec");
    put(changed, "changed");
    check_shift_lock = true;
    for (int hours = -11; hours <= 14; hours += 5)
    {
        set_time(plugin, 1700000000 + hours * 3600);
        set_time(codec, 1700000000 + hours * 3600);
        set_time(changed, 1600000000);
        const long long other = get_time(changed);
        assert(SetFileAttributesW(codec, FILE_ATTRIBUTE_READONLY));
        assert(!terrikon_CacheIsStale(&cache, profile));
        assert(cache.path == NULL);
        assert(get_time(plugin) == packaged && get_time(codec) == packaged);
        assert(get_time(changed) == other); /* the loader has to notice it */
        assert(SetFileAttributesW(codec, FILE_ATTRIBUTE_NORMAL));
    }

    check_shift_lock = false;
    assert(observed_shift);

    /* Interrupted halfway: some files are done, the Qt plugin is not */
    set_time(plugin, 1700000000 + 3600);
    assert(!terrikon_CacheIsStale(&cache, profile));
    assert(get_time(plugin) == packaged && get_time(codec) == packaged);

    /* A DLL linked to a different file must not change that file's time. */
    const wchar_t *outside = L"outside.dll";
    const wchar_t *linked = L"plugins\\codec\\liblinked_plugin.dll";
    put(outside, "not a packaged plugin");
    set_time(outside, 1700000000 + 3600);
    const long long original = get_time(outside);
    if (CreateHardLinkW(linked, outside, NULL))
    {
        set_time(plugin, 1700000000 + 3600);
        assert(terrikon_CacheIsStale(&cache, profile));
        terrikon_CacheClose(&cache);
        assert(get_time(outside) == original);
        assert(DeleteFileW(linked));
    }
    else
        puts("Hard-link check skipped (filesystem does not support hard links)");
    assert(DeleteFileW(outside));

    /* A distant time is not a time-zone shift. Do not rewrite plugins. */
    set_time(plugin, 1600000000);
    set_time(codec, 1600000000);
    const long long distant = get_time(codec);
    assert(terrikon_CacheIsStale(&cache, profile));
    terrikon_CacheClose(&cache);
    assert(get_time(codec) == distant);

    /* No cache to keep, and it could not be written: try again next time */
    set_time(plugin, 1700000000 + 3 * 3600);
    assert(DeleteFileW(data));
    assert(terrikon_CacheIsStale(&cache, profile));
    terrikon_CacheRebuilt(&cache);
    assert(cache.path == NULL);

    assert(terrikon_CacheIsStale(&cache, profile));
    put(data, "rebuilt");
    terrikon_CacheRebuilt(&cache);
    assert(!terrikon_CacheIsStale(&cache, profile));
    puts("Portable plugin cache passed");
}
