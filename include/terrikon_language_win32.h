/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_LANGUAGE_WIN32_H
#define TERRIKON_LANGUAGE_WIN32_H

#include "terrikon_language_policy.h"
#include "terrikon_portable_win32.h"

#include <windows.h>

#define TERRIKON_LOCALE_PATH_CAPACITY TERRIKON_PORTABLE_PATH_CAPACITY

struct terrikon_language_location {
    bool installed;
    bool portable;
    wchar_t file[TERRIKON_LOCALE_PATH_CAPACITY];
};

static inline bool terrikon_language_append(wchar_t *path, const wchar_t *tail)
{
    if (wcslen(path) + wcslen(tail) >= TERRIKON_LOCALE_PATH_CAPACITY)
        return false;
    wcscat(path, tail);
    return true;
}

static inline bool terrikon_language_same_executable(const wchar_t *first, const wchar_t *second)
{
    const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE a = CreateFileW(first, FILE_READ_ATTRIBUTES, share, NULL, OPEN_EXISTING, 0, NULL);
    HANDLE b = CreateFileW(second, FILE_READ_ATTRIBUTES, share, NULL, OPEN_EXISTING, 0, NULL);
    wchar_t ai[TERRIKON_LOCALE_PATH_CAPACITY], bi[TERRIKON_LOCALE_PATH_CAPACITY];
    const DWORD na = a == INVALID_HANDLE_VALUE ? 0
                   : GetFinalPathNameByHandleW(a, ai, TERRIKON_LOCALE_PATH_CAPACITY, FILE_NAME_NORMALIZED);
    const DWORD nb = b == INVALID_HANDLE_VALUE ? 0
                   : GetFinalPathNameByHandleW(b, bi, TERRIKON_LOCALE_PATH_CAPACITY, FILE_NAME_NORMALIZED);
    const bool same = na > 0 && na < TERRIKON_LOCALE_PATH_CAPACITY
                   && nb > 0 && nb < TERRIKON_LOCALE_PATH_CAPACITY && _wcsicmp(ai, bi) == 0;
    if (a != INVALID_HANDLE_VALUE)
        CloseHandle(a);
    if (b != INVALID_HANDLE_VALUE)
        CloseHandle(b);
    return same;
}

static inline void terrikon_locate_language(struct terrikon_language_location *location)
{
    location->installed = false;
    location->portable = false;
    location->file[0] = L'\0';
    switch (terrikon_PortableProfilePath(location->file, TERRIKON_LOCALE_PATH_CAPACITY))
    {
        case TerrikonPortableReady:
            location->portable = true;
            if (!terrikon_language_append(location->file, L"\\language"))
                location->file[0] = L'\0';
            return;
        case TerrikonPortableUnavailable:
            location->file[0] = L'\0';
            return;
        case TerrikonPortableAbsent:
            break;
    }
    location->file[0] = L'\0';
    wchar_t exe[TERRIKON_LOCALE_PATH_CAPACITY], registered[TERRIKON_LOCALE_PATH_CAPACITY];
    DWORD len = GetModuleFileNameW(NULL, exe, TERRIKON_LOCALE_PATH_CAPACITY);
    if (!len || len >= TERRIKON_LOCALE_PATH_CAPACITY)
        return;
    wcscpy(location->file, exe);
    wchar_t *name = wcsrchr(location->file, L'\\');
    if (!name)
    {
        location->file[0] = L'\0';
        return;
    }
    *name = L'\0';
    // Match the actual executable written by NSIS, not another installed
    // copy or a manually unpacked ZIP. A portable directory always wins.
    DWORD bytes = sizeof(registered);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"Software\\Terrikon", NULL,
                     RRF_RT_REG_SZ, NULL, registered, &bytes) == ERROR_SUCCESS
        && terrikon_language_same_executable(exe, registered))
    {
        location->installed = true;
        location->file[0] = L'\0';
    }
    else if (!terrikon_language_append(location->file, L"\\terrikon-language"))
        location->file[0] = L'\0';
}

static inline enum terrikon_language_result terrikon_read_win_language(void *opaque, bool legacy,
                                                                       wchar_t *language)
{
    const struct terrikon_language_location *location = (const struct terrikon_language_location *)opaque;
    if (location->installed)
    {
        const wchar_t *key = legacy ? L"Software\\VideoLAN\\VLC" : L"Software\\Terrikon";
        DWORD bytes = TERRIKON_LANGUAGE_CAPACITY * sizeof(*language);
        LONG result = RegGetValueW(HKEY_CURRENT_USER, key, L"Lang", RRF_RT_REG_SZ, NULL, language, &bytes);
        if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND)
            return TerrikonLanguageMissing;
        if (result == ERROR_MORE_DATA || result == ERROR_UNSUPPORTED_TYPE)
            return TerrikonLanguageInvalid;
        if (result != ERROR_SUCCESS)
            return TerrikonLanguageUnreadable;
    }
    else
    {
        if (legacy || !location->file[0])
            return TerrikonLanguageMissing;
        HANDLE file = CreateFileW(location->file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                  NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file == INVALID_HANDLE_VALUE && location->portable)
        {
            DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
                return TerrikonLanguageUnreadable;
            // Older Terrikon alone wrote this language marker. It is safe
            // to read, but write new choices only in the private profile.
            wchar_t old[TERRIKON_LOCALE_PATH_CAPACITY];
            wcscpy(old, location->file);
            *wcsrchr(old, L'\\') = L'\0';
            *wcsrchr(old, L'\\') = L'\0';
            terrikon_language_append(old, L"\\language");
            const DWORD attrs = GetFileAttributesW(old);
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
                file = CreateFileW(old, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                   NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        }
        if (file == INVALID_HANDLE_VALUE)
            return TerrikonLanguageMissing;
        char bytes[TERRIKON_LANGUAGE_CAPACITY];
        DWORD count = 0;
        const bool read = ReadFile(file, bytes, sizeof(bytes), &count, NULL) != 0;
        CloseHandle(file);
        if (!read || count >= TERRIKON_LANGUAGE_CAPACITY)
            return TerrikonLanguageUnreadable;
        for (DWORD i = 0; i < count; ++i)
        {
            if (bytes[i] <= 0 || (unsigned char)bytes[i] > 0x7f)
                return TerrikonLanguageUnreadable;
            language[i] = bytes[i];
        }
        language[count] = L'\0';
    }
    return terrikon_valid_language(language) ? TerrikonLanguageValid : TerrikonLanguageInvalid;
}

static inline bool terrikon_write_win_language(void *opaque, const wchar_t *language, bool onlyMissing)
{
    const struct terrikon_language_location *location = (const struct terrikon_language_location *)opaque;
    if (!location->installed || !terrikon_valid_language(language))
        return false;
    // Serialize the migration with explicit language changes, including
    // if another Terrikon window saves while this instance starts.
    HANDLE mutex = CreateMutexW(NULL, FALSE, L"Local\\Terrikon language settings");
    if (!mutex)
        return false;
    const DWORD wait = WaitForSingleObject(mutex, 2000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
    {
        CloseHandle(mutex);
        return false;
    }
    bool ok = false;
    wchar_t existing[TERRIKON_LANGUAGE_CAPACITY];
    if (onlyMissing && terrikon_read_win_language(opaque, false, existing) != TerrikonLanguageMissing)
        ok = true;
    else
    {
        HKEY key;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Terrikon", 0, NULL, 0,
                            KEY_SET_VALUE, NULL, &key, NULL) == ERROR_SUCCESS)
        {
            const DWORD bytes = (DWORD)((wcslen(language) + 1) * sizeof(*language));
            ok = RegSetValueExW(key, L"Lang", 0, REG_SZ, (const BYTE *)language, bytes) == ERROR_SUCCESS;
            RegCloseKey(key);
        }
    }
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return ok;
}

static inline bool terrikon_migrate_win_language(void *opaque, const wchar_t *language)
{
    return terrikon_write_win_language(opaque, language, true);
}

static inline void terrikon_load_win_language(wchar_t *language)
{
    struct terrikon_language_location location;
    terrikon_locate_language(&location);
    terrikon_choose_language(location.installed, terrikon_read_win_language,
                             terrikon_migrate_win_language, &location, language);
}

#endif
