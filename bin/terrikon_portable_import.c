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

/* Do not follow a final symlink, allow the source to be replaced while
 * copying, or take a snapshot of a file held open for writing. */
static HANDLE Open(const wchar_t *path, bool directory)
{
    if (path == NULL)
        return INVALID_HANDLE_VALUE;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT |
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
    HANDLE dir = Open(source, true);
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
                HANDLE file = Open(from, false);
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

static bool NoJournal(const wchar_t *library)
{
    static const wchar_t *const names[] = { L"ml.db-wal", L"ml.db-shm", L"ml.db-journal" };
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i)
    {
        wchar_t *entry = Join(library, names[i]);
        /* Even an empty sidecar indicates a profile that should be closed
         * and checkpointed before doing a filesystem-level copy. */
        const bool absent = Kind(entry) == Missing;
        free(entry);
        if (!absent)
            return false;
    }
    return true;
}

static bool CopyLibrary(const wchar_t *source, const wchar_t *stage,
                        const wchar_t *target)
{
    HANDLE dir = Open(source, true);
    if (dir == INVALID_HANDLE_VALUE)
        return false;
    wchar_t *db = Join(source, L"ml.db");
    HANDLE file = Open(db, false);
    free(db);
    bool ok = false;
    if (file != INVALID_HANDLE_VALUE && NoJournal(source)
     && CreateDirectoryW(stage, NULL))
    {
        wchar_t *dest_db = Join(stage, L"ml.db");
        wchar_t *storage = Join(source, L"mlstorage");
        wchar_t *dest_storage = Join(stage, L"mlstorage");
        const enum entry_kind kind = Kind(storage);
        ok = Copy(file, dest_db) &&
            (kind == Missing || (kind == Directory && CopyTree(storage, dest_storage, 32)))
            && NoJournal(source) && MoveFileExW(stage, target, MOVEFILE_WRITE_THROUGH);
        if (!ok)
            RemoveStage(stage, 34);
        free(dest_storage);
        free(storage);
        free(dest_db);
    }
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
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
            HANDLE file = Open(source, false);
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

bool terrikon_ImportPortableProfile(const wchar_t *profile,
                                    terrikon_import_question question, void *opaque)
{
    wchar_t *root = _wcsdup(profile);
    if (!root)
        return false;
    wchar_t *slash = wcsrchr(root, L'\\');
    if (!slash || slash == root)
    {
        free(root);
        return false;
    }
    *slash = 0;

    wchar_t *config = Join(root, L"vlcrc");
    wchar_t *library = Join(root, L"ml");
    wchar_t *new_config = Join(profile, L"vlcrc");
    wchar_t *new_library = Join(profile, L"ml");
    wchar_t *skipped = Join(profile, L".legacy-profile-skipped");
    bool ok = config && library && new_config && new_library && skipped;
    if (!ok || Kind(skipped) == Regular
     || ((Kind(config) == Missing || Kind(new_config) != Missing)
      && (Kind(library) == Missing || Kind(new_library) != Missing)))
        goto done;

    /* Fail rather than let another launcher start with an empty library
     * while this one is waiting for a decision or publishing the copy. */
    HANDLE parent = Open(root, true);
    HANDLE private_dir = parent != INVALID_HANDLE_VALUE
                       ? Open(profile, true) : INVALID_HANDLE_VALUE;
    wchar_t *lockpath = private_dir != INVALID_HANDLE_VALUE
                      ? Join(profile, L".legacy-profile-lock") : NULL;
    HANDLE lock = lockpath ? CreateFileW(lockpath, GENERIC_READ | GENERIC_WRITE,
        0, NULL, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, NULL) : INVALID_HANDLE_VALUE;
    free(lockpath);
    if (lock == INVALID_HANDLE_VALUE || parent == INVALID_HANDLE_VALUE
     || private_dir == INVALID_HANDLE_VALUE)
        ok = false;
    else if (Kind(skipped) != Regular)
    {
        const enum entry_kind old_config = Kind(config), old_library = Kind(library);
        const enum entry_kind dst_config = Kind(new_config), dst_library = Kind(new_library);
        const bool copy_config = old_config == Regular && dst_config == Missing;
        const bool copy_library = old_library == Directory && dst_library == Missing;
        const bool blocked = (old_config != Missing && !copy_config && dst_config == Missing)
                          || (old_library != Missing && !copy_library && dst_library == Missing);
        if (blocked)
            ok = false;
        else if (copy_config || copy_library)
        {
            wchar_t *marker = Join(profile, L"vlc-qt-interface.ini");
            wchar_t *top = wcsrchr(root, L'\\');
            if (top)
                *top = 0;
            wchar_t *vlc = top ? Join(root, L"vlc.exe") : NULL;
            const bool automatic = copy_config && Kind(marker) == Regular
                                && top && Kind(vlc) == Missing;
            free(vlc);
            free(marker);

            /* An existing Terrikon INI supports the settings migration,
             * but does not establish ownership of the old shared ML DB. */
            const bool ask_config = copy_config && !automatic;
            const enum terrikon_profile_choice choice = ask_config || copy_library
                ? question(ask_config, copy_library, opaque) : TerrikonImportConfirm;
            ok = choice != TerrikonImportCancel;
            if (ok && (automatic || (ask_config && choice == TerrikonImportConfirm)))
                ok = Import(config, profile, false);
            if (ok && copy_library && choice == TerrikonImportConfirm)
                ok = Import(library, profile, true);
            if (ok && choice == TerrikonImportSkip)
            {
                HANDLE marker_file = CreateFileW(skipped, GENERIC_WRITE, 0, NULL,
                    CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
                ok = marker_file != INVALID_HANDLE_VALUE && CloseHandle(marker_file);
            }
        }
    }
    if (private_dir != INVALID_HANDLE_VALUE)
        CloseHandle(private_dir);
    if (parent != INVALID_HANDLE_VALUE)
        CloseHandle(parent);
    if (lock != INVALID_HANDLE_VALUE)
        CloseHandle(lock);

done:
    free(skipped);
    free(new_library);
    free(new_config);
    free(library);
    free(config);
    free(root);
    return ok;
}
