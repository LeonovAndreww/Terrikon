#!/usr/bin/env python3
"""Answers of the file system that Wine does not give: errors, reparse points."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

HEADER = Path(__file__).resolve().parents[2] / "bin/terrikon_crashdump.h"

WINDOWS = r"""
#pragma once
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t DWORD;
typedef wchar_t *PWSTR;
#define INVALID_FILE_ATTRIBUTES UINT32_MAX
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_DEVICE 0x40
#define FILE_ATTRIBUTE_NORMAL 0x80
#define FILE_ATTRIBUTE_REPARSE_POINT 0x400
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define SUCCEEDED(x) ((x) >= 0)
#define CoTaskMemFree free
static int FOLDERID_RoamingAppData;
static DWORD file, file_error, profile, last_error;
static int folder_result;
static const wchar_t *expected;
static DWORD GetLastError(void) { return last_error; }
static DWORD GetFileAttributesW(const wchar_t *path)
{
    const size_t length = wcslen(expected);
    assert(!wcsncmp(path, expected, length));
    const _Bool of_profile = !path[length];
    assert(of_profile || !wcscmp(path + length, L"\\crashdump-disabled"));
    last_error = of_profile ? ERROR_PATH_NOT_FOUND : file_error;
    return of_profile ? profile : file;
}
static int SHGetKnownFolderPath(int *id, int flags, void *token, PWSTR *path)
{
    (void)id; (void)flags; (void)token;
    *path = folder_result < 0 ? NULL : wcsdup(L"C:\\Roaming");
    return folder_result;
}
"""

MAIN = r"""
#include "terrikon_crashdump.h"
int main(void)
{
    const DWORD none = INVALID_FILE_ATTRIBUTES, dir = FILE_ATTRIBUTE_DIRECTORY;
    const struct { DWORD file, error, profile; enum terrikon_crashdump state; } cases[] = {
        { none, ERROR_FILE_NOT_FOUND, dir, TerrikonCrashDumpOn },
        { none, ERROR_PATH_NOT_FOUND, none, TerrikonCrashDumpOn },
        { none, ERROR_PATH_NOT_FOUND, dir, TerrikonCrashDumpUnknown },
        { none, ERROR_ACCESS_DENIED, dir, TerrikonCrashDumpUnknown },
        { FILE_ATTRIBUTE_NORMAL, 0, dir, TerrikonCrashDumpOff },
        { FILE_ATTRIBUTE_DIRECTORY, 0, dir, TerrikonCrashDumpUnknown },
        { FILE_ATTRIBUTE_REPARSE_POINT, 0, dir, TerrikonCrashDumpUnknown },
        { FILE_ATTRIBUTE_DEVICE, 0, dir, TerrikonCrashDumpUnknown },
    };
    static const wchar_t *const profiles[] = { NULL, L"D:\\Player\\portable\\terrikon" };
    for (int p = 0; p < 2; ++p)
    {
        expected = p ? profiles[p] : L"C:\\Roaming\\terrikon";
        for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i)
        {
            file = cases[i].file;
            file_error = cases[i].error;
            profile = cases[i].profile;
            assert(terrikon_CrashDumpState(profiles[p]) == cases[i].state);
        }
    }
    folder_result = -1;
    assert(terrikon_CrashDumpState(NULL) == TerrikonCrashDumpUnknown);
    return 0;
}
"""

with tempfile.TemporaryDirectory() as dirname:
    scratch = Path(dirname)
    (scratch / "windows.h").write_text(WINDOWS)
    for name in ("shlobj.h", "knownfolders.h"):
        (scratch / name).write_text("")
    (scratch / "test.c").write_text(MAIN)
    subprocess.run(shlex.split(os.environ.get("CC", "cc"))
                   + ["-std=gnu17", "-Wall", "-Wextra", "-Werror", "-I", dirname,
                      "-I", str(HEADER.parent), str(scratch / "test.c"),
                      "-o", str(scratch / "test")], check=True)
    subprocess.run([str(scratch / "test")], check=True)
