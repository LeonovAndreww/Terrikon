/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Run on Windows in a writable, isolated fixture directory:
 * gcc -UNDEBUG -D_WIN32_WINNT=0x0601 -Iinclude -Ibin \
 *     test/terrikon/portable_profile_startup.c bin/terrikon_portable_import.c \
 *     -lole32 -o portable-profile-test.exe
 */
#include "terrikon_portable_import.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

static unsigned prompts;
static bool want_config, want_library;
static enum terrikon_profile_choice answer;

static enum terrikon_profile_choice question(bool config, bool library, void *unused)
{
    (void)unused;
    ++prompts;
    assert(config == want_config);
    assert(library == want_library);
    return answer;
}

static void dir(const wchar_t *path)
{
    assert(CreateDirectoryW(path, NULL));
}

static void fixture(const wchar_t *path, const char *data)
{
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    assert(file != INVALID_HANDLE_VALUE);
    DWORD bytes;
    const DWORD size = strlen(data);
    assert(WriteFile(file, data, size, &bytes, NULL) && bytes == size);
    assert(CloseHandle(file));
}

static void check(const wchar_t *path, const char *data)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    assert(file != INVALID_HANDLE_VALUE);
    char buffer[256];
    DWORD bytes;
    assert(ReadFile(file, buffer, sizeof(buffer), &bytes, NULL) && bytes == strlen(data));
    assert(!memcmp(data, buffer, bytes));
    assert(CloseHandle(file));
}

static bool exists(const wchar_t *path)
{
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static void test(bool has_marker, bool other_player)
{
    dir(L"portable");
    dir(L"portable\\terrikon");
    if (has_marker)
        fixture(L"portable\\terrikon\\vlc-qt-interface.ini", "own Qt settings");
    if (other_player)
        fixture(L"vlc.exe", "sibling");
    fixture(L"portable\\vlcrc", "qt-hold-speed=0\n");
    dir(L"portable\\ml");
    dir(L"portable\\ml\\mlstorage");
    dir(L"portable\\ml\\mlstorage\\artwork");
    fixture(L"portable\\ml\\ml.db", "old catalog");
    fixture(L"portable\\ml\\mlstorage\\artwork\\cached.jpg", "old thumbnail");
    const wchar_t *new_config = L"portable\\terrikon\\vlcrc";
    const wchar_t *new_database = L"portable\\terrikon\\ml\\ml.db";
    const wchar_t *absolute = L".\\portable\\terrikon";

    want_config = !has_marker || other_player;
    want_library = true;
    answer = TerrikonImportCancel;
    prompts = 0;
    assert(!terrikon_ImportPortableProfile(absolute, question, NULL));
    assert(prompts == 1 && !exists(new_database) && !exists(new_config));

    /* A dirty database must never get published, even after consent. The
       independently completed configuration remains valid. */
    answer = TerrikonImportConfirm;
    fixture(L"portable\\ml\\ml.db-wal", "journal");
    assert(!terrikon_ImportPortableProfile(absolute, question, NULL));
    assert(prompts == 2 && !exists(new_database));
    check(new_config, "qt-hold-speed=0\n");
    assert(DeleteFileW(L"portable\\ml\\ml.db-wal"));

    want_config = false;
    if (other_player)
    {
        answer = TerrikonImportSkip;
        assert(terrikon_ImportPortableProfile(absolute, question, NULL));
        assert(!exists(new_database));
        assert(terrikon_ImportPortableProfile(absolute, question, NULL));
    }
    else
    {
        assert(terrikon_ImportPortableProfile(absolute, question, NULL));
        check(new_database, "old catalog");
        check(L"portable\\terrikon\\ml\\mlstorage\\artwork\\cached.jpg", "old thumbnail");
        assert(terrikon_ImportPortableProfile(absolute, question, NULL));
    }
    assert(prompts == 3);
    check(L"portable\\vlcrc", "qt-hold-speed=0\n");
    check(L"portable\\ml\\ml.db", "old catalog");
    if (has_marker)
        check(L"portable\\terrikon\\vlc-qt-interface.ini", "own Qt settings");
    if (other_player)
        check(L"vlc.exe", "sibling");
}

int main(void)
{
    dir(L"previous-terrikon");
    assert(SetCurrentDirectoryW(L"previous-terrikon"));
    dir(L"portable");
    dir(L"portable\\terrikon");
    fixture(L"portable\\terrikon\\vlc-qt-interface.ini", "own Qt settings");
    fixture(L"portable\\vlcrc", "qt-hold-speed=0\n");
    assert(terrikon_ImportPortableProfile(L".\\portable\\terrikon", question, NULL));
    check(L"portable\\terrikon\\vlcrc", "qt-hold-speed=0\n");
    assert(prompts == 0);

    assert(SetCurrentDirectoryW(L".."));
    dir(L"known-settings");
    assert(SetCurrentDirectoryW(L"known-settings"));
    test(true, false);
    assert(SetCurrentDirectoryW(L".."));
    dir(L"no-marker");
    assert(SetCurrentDirectoryW(L"no-marker"));
    test(false, false);
    assert(SetCurrentDirectoryW(L".."));
    dir(L"shared");
    assert(SetCurrentDirectoryW(L"shared"));
    test(true, true);
    puts("Portable migration passed (settings, ownership, journal and atomic publication)");
}
