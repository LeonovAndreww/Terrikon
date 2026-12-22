/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_PORTABLE_WIN32_H
#define TERRIKON_PORTABLE_WIN32_H

#include <stdbool.h>
#include <windows.h>
#include <wchar.h>

#define TERRIKON_PORTABLE_PATH_CAPACITY 32768

enum terrikon_portable_path {
    TerrikonPortableAbsent,
    TerrikonPortableReady,
    TerrikonPortableUnavailable,
};

static inline bool terrikon_portable_append(wchar_t *path, DWORD capacity, const wchar_t *tail)
{
    if (wcslen(path) + wcslen(tail) >= capacity)
        return false;
    wcscat(path, tail);
    return true;
}

static inline enum terrikon_portable_path
terrikon_PortableProfilePath(wchar_t *path, DWORD capacity)
{
    DWORD length = GetModuleFileNameW(NULL, path, capacity);
    if (!length || length >= capacity)
        return TerrikonPortableUnavailable;
    wchar_t *last = wcsrchr(path, L'\\');
    if (!last)
        return TerrikonPortableUnavailable;
    *last = L'\0';
    if (!terrikon_portable_append(path, capacity, L"\\portable"))
        return TerrikonPortableUnavailable;

    DWORD attrs = GetFileAttributesW(path);
    if (attrs == INVALID_FILE_ATTRIBUTES)
    {
        DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
             ? TerrikonPortableAbsent : TerrikonPortableUnavailable;
    }
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY))
        return TerrikonPortableAbsent;
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT)
     || !terrikon_portable_append(path, capacity, L"\\terrikon"))
        return TerrikonPortableUnavailable;

    attrs = GetFileAttributesW(path);
    if (attrs == INVALID_FILE_ATTRIBUTES)
    {
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
            return TerrikonPortableUnavailable;
        if (!CreateDirectoryW(path, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
            return TerrikonPortableUnavailable;
        attrs = GetFileAttributesW(path);
    }
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)
        && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT)
         ? TerrikonPortableReady : TerrikonPortableUnavailable;
}

#endif
