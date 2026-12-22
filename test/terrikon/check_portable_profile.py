#!/usr/bin/env python3
"""Check the actual Win32 profile resolver with synthetic directory metadata."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / "src/win32/dirs.c").read_text()
resolver = SOURCE[SOURCE.index("static char *config_GetAppDir"):SOURCE.index("char *platform_GetUserDir")]
shim = r"""
#ifndef TEST_WINDOWS_H
#define TEST_WINDOWS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>
typedef wchar_t WCHAR;
typedef uint32_t DWORD;
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define MAX_PATH 260
#define TEXT(x) L##x
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_REPARSE_POINT 0x400
#define INVALID_FILE_ATTRIBUTES UINT32_MAX
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_ALREADY_EXISTS 183
#define FOLDERID_RoamingAppData 0

static DWORD last_error;
static DWORD GetLastError(void) { return last_error; }
static const wchar_t *exe = L"C:\\Player\\terrikon.exe";
static int mode, created;
static DWORD GetModuleFileNameW(void *module, wchar_t *path, DWORD capacity)
{
    (void)module;
    if (wcslen(exe) >= capacity)
        return capacity;
    wcscpy(path, exe);
    return wcslen(path);
}
static DWORD GetFileAttributesW(const wchar_t *path)
{
    last_error = ERROR_FILE_NOT_FOUND;
    if (!wcscmp(path, L"C:\\Player\\portable"))
        return mode ? FILE_ATTRIBUTE_DIRECTORY : INVALID_FILE_ATTRIBUTES;
    if (!wcscmp(path, L"C:\\Player\\portable\\terrikon"))
    {
        if (mode == 2)
            return FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT;
        if (created)
            return FILE_ATTRIBUTE_DIRECTORY;
    }
    return INVALID_FILE_ATTRIBUTES;
}
static bool CreateDirectoryW(const wchar_t *path, void *security)
{
    (void)security;
    assert(!wcscmp(path, L"C:\\Player\\portable\\terrikon"));
    ++created;
    return true;
}
#endif
"""

tests = r"""
static char *config_GetKnownFolder(int unused)
{
    (void)unused;
    return strdup("C:\\Users\\Test\\Roaming");
}

static char *FromWide(const wchar_t *path)
{
    char *result = malloc(wcslen(path) + 1);
    size_t length = wcstombs(result, path, wcslen(path) + 1);
    assert(length != (size_t)-1);
    return result;
}

static int wcscat_s(wchar_t *path, size_t capacity, const wchar_t *part)
{
    assert(wcslen(path) + wcslen(part) < capacity);
    wcscat(path, part);
    return 0;
}

RESOLVER

int main(void)
{
    char *path = config_GetAppDir();
    assert(path && !strcmp(path, "C:\\Users\\Test\\Roaming\\terrikon"));
    free(path);
    mode = 1;
    path = config_GetAppDir();
    assert(path && !strcmp(path, "C:\\Player\\portable\\terrikon"));
    assert(created == 1);
    free(path);
    path = config_GetAppDir();
    assert(path && created == 1);
    free(path);
    mode = 2;
    assert(config_GetAppDir() == NULL);
}
"""

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    (tmp / "windows.h").write_text(shim)
    headers = "#define _GNU_SOURCE\n#include <assert.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <windows.h>\n"
    if "terrikon_PortableProfilePath" in resolver:
        headers += '#include "terrikon_portable_win32.h"\n'
    source = tmp / "test.c"
    source.write_text(headers + tests.replace("RESOLVER", resolver))
    test = tmp / "profile"
    subprocess.run(shlex.split(os.environ.get("CC", "cc"))
                   + ["-I" + str(tmp), "-I" + str(ROOT / "include"),
                      str(source), "-o", str(test)], check=True)
    subprocess.run([str(test)], check=True)
