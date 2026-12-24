/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon_portable_import.h"

#include <terrikon_portable_win32.h>
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>

static wchar_t *Join(const wchar_t *dir, const wchar_t *entry)
{
    const size_t n = wcslen(dir), m = wcslen(entry);
    if (n + m + 2 > TERRIKON_PORTABLE_PATH_CAPACITY)
        return NULL;
    wchar_t *path = malloc((n + m + 2) * sizeof(*path));
    if (path)
    {
        memcpy(path, dir, n * sizeof(*path));
        path[n] = L'\\';
        memcpy(path + n + 1, entry, (m + 1) * sizeof(*path));
    }
    return path;
}

enum entry_kind { Missing, Regular, Directory, Other };

static enum entry_kind Kind(const wchar_t *path)
{
    if (!path)
        return Other;
    const DWORD attr = GetFileAttributesW(path);
    if (attr == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
             ? Missing : Other;
    }
    if (attr & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE))
        return Other;
    return attr & FILE_ATTRIBUTE_DIRECTORY ? Directory : Regular;
}

/* No DELETE sharing: prevent replacement of an opened source. Directory
 * handles must share writes to allow publishing children with MoveFileEx. */
static HANDLE Open(const wchar_t *path, bool directory, bool exclusive)
{
    if (path == NULL)
        return INVALID_HANDLE_VALUE;
    DWORD share = directory ? FILE_SHARE_READ | FILE_SHARE_WRITE
                            : exclusive ? 0 : FILE_SHARE_READ;
    HANDLE file = CreateFileW(path, GENERIC_READ, share, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT |
        (directory ? FILE_FLAG_BACKUP_SEMANTICS : 0), NULL);
    if (file == INVALID_HANDLE_VALUE)
        return file;
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileType(file) != FILE_TYPE_DISK
     || !GetFileInformationByHandle(file, &info)
     || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
     || !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory)
    {
        CloseHandle(file);
        return INVALID_HANDLE_VALUE;
    }
    return file;
}

static bool Copy(HANDLE original, const wchar_t *target)
{
    if (!target)
        return false;
    HANDLE out = CreateFileW(target, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL, NULL);
    if (out == INVALID_HANDLE_VALUE)
        return false;
    char buffer[64 * 1024];
    DWORD read, wrote;
    bool ok;
    while ((ok = ReadFile(original, buffer, sizeof(buffer), &read, NULL)) && read)
        if (!WriteFile(out, buffer, read, &wrote, NULL) || wrote != read)
        {
            ok = false;
            break;
        }
    ok = ok && FlushFileBuffers(out);
    const bool closed = CloseHandle(out);
    if (!ok || !closed)
        DeleteFileW(target);
    return ok && closed;
}

static bool CopyTree(const wchar_t *source, const wchar_t *target, unsigned depth)
{
    if (!depth || !target)
        return false;
    HANDLE dir = Open(source, true, false);
    if (dir == INVALID_HANDLE_VALUE)
        return false;
    bool ok = CreateDirectoryW(target, NULL);
    wchar_t *pattern = ok ? Join(source, L"*") : NULL;
    WIN32_FIND_DATAW info;
    HANDLE search = pattern ? FindFirstFileW(pattern, &info) : INVALID_HANDLE_VALUE;
    if (search == INVALID_HANDLE_VALUE)
        ok = pattern && GetLastError() == ERROR_FILE_NOT_FOUND;
    else
    {
        do {
            if (!wcscmp(info.cFileName, L".") || !wcscmp(info.cFileName, L".."))
                continue;
            wchar_t *from = Join(source, info.cFileName);
            wchar_t *to = Join(target, info.cFileName);
            const enum entry_kind kind = Kind(from);
            if (kind == Directory)
                ok = CopyTree(from, to, depth - 1);
            else if (kind == Regular)
            {
                HANDLE file = Open(from, false, false);
                ok = file != INVALID_HANDLE_VALUE && Copy(file, to);
                if (file != INVALID_HANDLE_VALUE)
                    CloseHandle(file);
            }
            else
                ok = false;
            free(to);
            free(from);
        } while (ok && FindNextFileW(search, &info));
        ok = ok && GetLastError() == ERROR_NO_MORE_FILES;
        FindClose(search);
    }
    free(pattern);
    CloseHandle(dir);
    return ok;
}

/* Only called on a freshly created, private staging directory. Never
 * descend into a reparse point, even in that directory. */
static void RemoveStage(const wchar_t *path, unsigned depth)
{
    if (!depth)
        return;
    wchar_t *pattern = Join(path, L"*");
    WIN32_FIND_DATAW info;
    HANDLE search = pattern ? FindFirstFileW(pattern, &info) : INVALID_HANDLE_VALUE;
    free(pattern);
    if (search != INVALID_HANDLE_VALUE)
    {
        do {
            if (!wcscmp(info.cFileName, L".") || !wcscmp(info.cFileName, L".."))
                continue;
            wchar_t *entry = Join(path, info.cFileName);
            if (!entry)
                continue;
            if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                    RemoveDirectoryW(entry);
                else
                    RemoveStage(entry, depth - 1);
            }
            else
                DeleteFileW(entry);
            free(entry);
        } while (FindNextFileW(search, &info));
        FindClose(search);
    }
    RemoveDirectoryW(path);
}

static bool CopyLibrary(const wchar_t *source, const wchar_t *stage,
                        const wchar_t *target)
{
    HANDLE dir = Open(source, true, false);
    if (dir == INVALID_HANDLE_VALUE)
        return false;

    /* Hold an exclusive read handle on the main DB and every existing
     * companion until publication. Do not let SQLite open/recover the
     * original. Its transient shared-memory index is rebuilt on the copy. */
    static const wchar_t *const names[] = {
        L"ml.db", L"ml.db-wal", L"ml.db-journal", L"ml.db-shm",
    };
    wchar_t *from[4] = { NULL };
    HANDLE files[4] = { INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE,
                        INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE };
    bool ok = true;
    for (size_t i = 0; i < sizeof(names) / sizeof(*names) && ok; ++i)
    {
        from[i] = Join(source, names[i]);
        enum entry_kind kind = Kind(from[i]);
        if (i != 0 && kind == Missing)
            continue;
        if (kind == Regular)
            files[i] = Open(from[i], false, true);
        ok = files[i] != INVALID_HANDLE_VALUE;
    }

    if (ok && (ok = CreateDirectoryW(stage, NULL)))
    {
        for (size_t i = 0; i < 3 && ok; ++i)
            if (files[i] != INVALID_HANDLE_VALUE)
            {
                wchar_t *dest = Join(stage, names[i]);
                ok = Copy(files[i], dest);
                free(dest);
            }
        wchar_t *storage = Join(source, L"mlstorage");
        wchar_t *dest_storage = Join(stage, L"mlstorage");
        const enum entry_kind kind = Kind(storage);
        ok = ok && (kind == Missing || (kind == Directory && CopyTree(storage, dest_storage, 32)));
        free(dest_storage);
        free(storage);

        for (size_t i = 1; i < sizeof(names) / sizeof(*names) && ok; ++i)
            if (files[i] == INVALID_HANDLE_VALUE)
                ok = Kind(from[i]) == Missing;
        ok = ok && MoveFileExW(stage, target, MOVEFILE_WRITE_THROUGH);
        if (!ok)
            RemoveStage(stage, 34);
    }
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i)
    {
        if (files[i] != INVALID_HANDLE_VALUE)
            CloseHandle(files[i]);
        free(from[i]);
    }
    CloseHandle(dir);
    return ok;
}

static bool Import(const wchar_t *source, const wchar_t *target, bool library)
{
    GUID id;
    wchar_t name[48];
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(&id, name, 40))
        return false;
    wchar_t *temp = Join(target, name);
    wchar_t *final = Join(target, library ? L"ml" : L"vlcrc");
    bool ok = false;
    if (temp && final)
    {
        if (library)
            ok = CopyLibrary(source, temp, final);
        else
        {
            HANDLE file = Open(source, false, false);
            if (file != INVALID_HANDLE_VALUE)
            {
                if (Copy(file, temp))
                {
                    ok = MoveFileExW(temp, final, MOVEFILE_WRITE_THROUGH);
                    if (!ok)
                        DeleteFileW(temp);
                }
                CloseHandle(file);
            }
        }
    }
    free(final);
    free(temp);
    return ok;
}

static bool Mark(const wchar_t *path)
{
    if (!path)
        return false;
    if (Kind(path) == Regular)
        return true;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    const bool flushed = FlushFileBuffers(file);
    return CloseHandle(file) && flushed;
}

static unsigned Pending(const wchar_t *config, const wchar_t *library,
                        const wchar_t *new_config, const wchar_t *new_library)
{
    return ((Kind(config) != Missing && Kind(new_config) == Missing)
                ? TerrikonImportSettingsPending : 0)
         | ((Kind(library) != Missing && Kind(new_library) == Missing)
                ? TerrikonImportLibraryPending : 0);
}

unsigned terrikon_ImportPortableProfile(const wchar_t *profile,
                                        terrikon_import_question question, void *opaque)
{
    const unsigned failed = TerrikonImportSettingsPending
                          | TerrikonImportLibraryPending | TerrikonImportFailed;
    wchar_t *root = _wcsdup(profile);
    if (!root)
        return failed;
    wchar_t *slash = wcsrchr(root, L'\\');
    if (!slash || slash == root)
    {
        free(root);
        return failed;
    }
    *slash = 0;

    wchar_t *config = Join(root, L"vlcrc");
    wchar_t *library = Join(root, L"ml");
    wchar_t *new_config = Join(profile, L"vlcrc");
    wchar_t *new_library = Join(profile, L"ml");
    wchar_t *skipped = Join(profile, L".legacy-profile-skipped");
    wchar_t *imported = Join(profile, L".legacy-profile-imported");
    wchar_t *uncertain = Join(profile, L".legacy-profile-confirmation-required");
    unsigned result = failed;
    if (!config || !library || !new_config || !new_library || !skipped
     || !imported || !uncertain)
        goto done;
    result = Pending(config, library, new_config, new_library);
    if (Kind(skipped) == Regular || Kind(imported) == Regular || !result)
    {
        /* Deleting the new files later must not bring the old ones back. */
        if (!result && (Kind(config) != Missing || Kind(library) != Missing))
            Mark(imported);
        result = TerrikonImportReady;
        goto done;
    }

    /* Only one launcher may make a choice or publish. Another launch may
     * continue while the destinations reserved for import stay untouched. */
    HANDLE parent = Open(root, true, false);
    HANDLE private_dir = parent != INVALID_HANDLE_VALUE
                       ? Open(profile, true, false) : INVALID_HANDLE_VALUE;
    wchar_t *lockpath = private_dir != INVALID_HANDLE_VALUE
                      ? Join(profile, L".legacy-profile-lock") : NULL;
    HANDLE lock = lockpath ? CreateFileW(lockpath, GENERIC_READ | GENERIC_WRITE,
        0, NULL, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, NULL) : INVALID_HANDLE_VALUE;
    free(lockpath);
    if (lock == INVALID_HANDLE_VALUE || parent == INVALID_HANDLE_VALUE
     || private_dir == INVALID_HANDLE_VALUE)
        result |= TerrikonImportFailed;
    else if (Kind(skipped) == Regular)
        result = TerrikonImportReady;
    else
    {
        result = Pending(config, library, new_config, new_library);
        if (result & TerrikonImportLibraryPending && Kind(library) == Directory)
        {
            wchar_t *database = Join(library, L"ml.db");
            if (Kind(database) == Missing)
                result &= ~TerrikonImportLibraryPending;
            free(database);
        }
        if (result)
        {
            const bool copy_config = (result & TerrikonImportSettingsPending) != 0;
            const bool copy_library = (result & TerrikonImportLibraryPending) != 0;
            wchar_t *marker = Join(profile, L"vlc-qt-interface.ini");
            wchar_t *top = wcsrchr(root, L'\\');
            if (top)
                *top = 0;
            wchar_t *vlc = top ? Join(root, L"vlc.exe") : NULL;
            const bool automatic = Kind(marker) == Regular && top && Kind(vlc) == Missing
                                && Kind(uncertain) == Missing;
            free(vlc);
            free(marker);

            /* If we start without importing, this run can create a Qt INI.
             * It must not turn an ambiguous legacy profile into a trusted
             * candidate on the next run. */
            if (!automatic && !Mark(uncertain))
                result |= TerrikonImportFailed;
            else
            {
                const enum terrikon_profile_choice choice = automatic ? TerrikonImportConfirm
                    : question(copy_config, copy_library, opaque);
                if (choice == TerrikonImportConfirm)
                {
                    if (copy_config && Import(config, profile, false))
                        result &= ~TerrikonImportSettingsPending;
                    if (copy_library && Import(library, profile, true))
                        result &= ~TerrikonImportLibraryPending;
                    if (result)
                    {
                        result |= TerrikonImportFailed;
                        /* Without a question this would fail on every start,
                         * with no way to go on without the old files. */
                        if (automatic)
                            Mark(uncertain);
                    }
                    else
                        Mark(imported);
                }
                else if (choice == TerrikonImportSkip)
                {
                    if (Mark(skipped))
                        result = TerrikonImportReady;
                    else
                        result |= TerrikonImportFailed;
                }
            }
        }
        else if (Kind(config) != Missing)
            Mark(imported);
    }
    if (private_dir != INVALID_HANDLE_VALUE)
        CloseHandle(private_dir);
    if (parent != INVALID_HANDLE_VALUE)
        CloseHandle(parent);
    if (lock != INVALID_HANDLE_VALUE)
        CloseHandle(lock);

done:
    free(uncertain);
    free(imported);
    free(skipped);
    free(new_library);
    free(new_config);
    free(library);
    free(config);
    free(root);
    return result;
}
