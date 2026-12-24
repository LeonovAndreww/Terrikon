/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Run by check_portable_startup.sh in a writable, empty directory. */
#include "terrikon_portable_cache.h"
#include <assert.h>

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

    /* The cache could not be written: try again on the next start */
    set_time(data, 1700000000);
    assert(terrikon_CacheIsStale(&cache, profile));
    terrikon_CacheRebuilt(&cache);
    assert(cache.path == NULL);

    assert(terrikon_CacheIsStale(&cache, profile));
    put(data, "rebuilt");
    terrikon_CacheRebuilt(&cache);
    assert(!terrikon_CacheIsStale(&cache, profile));
    puts("Portable plugin cache passed");
}
