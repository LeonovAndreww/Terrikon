/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_CRASHDUMP_H
#define TERRIKON_CRASHDUMP_H

#include <stdbool.h>
#include <stdlib.h>
#include <wchar.h>
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>

/* An empty file with this name in the profile switches crash dumps off. The
 * interface creates and deletes it; it is not a setting of the player because
 * the handlers are registered before the settings are read. */
#define TERRIKON_CRASHDUMP_DISABLED L"crashdump-disabled"

enum terrikon_crashdump {
    TerrikonCrashDumpOn,
    TerrikonCrashDumpOff,
    TerrikonCrashDumpUnknown, /* off too: a dump may hold private data */
};

static inline bool terrikon_PathAbsent(const wchar_t *path, DWORD *attrs)
{
    *attrs = GetFileAttributesW(path);
    if (*attrs != INVALID_FILE_ATTRIBUTES)
        return false;
    const DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

/* profile: "...\\terrikon" */
static inline enum terrikon_crashdump
terrikon_CrashDumpInProfile(const wchar_t *profile)
{
    const size_t capacity = wcslen(profile)
                          + wcslen(L"\\" TERRIKON_CRASHDUMP_DISABLED) + 1;
    wchar_t *path = malloc(capacity * sizeof(*path));
    if (!path)
        return TerrikonCrashDumpUnknown;
    wcscpy(path, profile);
    wcscat(path, L"\\" TERRIKON_CRASHDUMP_DISABLED);

    DWORD attrs;
    enum terrikon_crashdump state = TerrikonCrashDumpUnknown;
    if (terrikon_PathAbsent(path, &attrs))
    {
        /* "Path not found" may also be a path that is too long */
        if (GetLastError() == ERROR_FILE_NOT_FOUND
         || terrikon_PathAbsent(profile, &attrs))
            state = TerrikonCrashDumpOn;
    }
    else if (attrs != INVALID_FILE_ATTRIBUTES
          && !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT
                      | FILE_ATTRIBUTE_DEVICE)))
        state = TerrikonCrashDumpOff;
    free(path);
    return state;
}

/* portable: the profile of a portable copy, or NULL for an installed one */
static inline enum terrikon_crashdump
terrikon_CrashDumpState(const wchar_t *portable)
{
    if (portable)
        return terrikon_CrashDumpInProfile(portable);

    enum terrikon_crashdump state = TerrikonCrashDumpUnknown;
    PWSTR roaming = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_RoamingAppData, 0, NULL, &roaming)))
    {
        const size_t capacity = wcslen(roaming) + wcslen(L"\\terrikon") + 1;
        wchar_t *profile = malloc(capacity * sizeof(*profile));
        if (profile)
        {
            wcscpy(profile, roaming);
            wcscat(profile, L"\\terrikon");
            state = terrikon_CrashDumpInProfile(profile);
            free(profile);
        }
    }
    CoTaskMemFree(roaming);
    return state;
}

#endif
