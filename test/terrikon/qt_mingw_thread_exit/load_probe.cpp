// SPDX-License-Identifier: GPL-2.0-or-later
#include <windows.h>

#include <cstdio>
#include <string>

int main()
{
    wchar_t executable[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (!length || length >= MAX_PATH)
    {
        std::fputs("FAIL: could not get the launcher path\n", stderr);
        return 2;
    }
    std::wstring path(executable, length);
    path.resize(path.find_last_of(L"\\/") + 1);
    path += L"qt_thread_exit_probe.dll";
    HMODULE dll = LoadLibraryW(path.c_str());
    if (!dll)
    {
        std::fprintf(stderr, "FAIL: LoadLibraryW: %lu\n", GetLastError());
        return 2;
    }

    using Probe = int (*)();
    const auto run = reinterpret_cast<Probe>(
        reinterpret_cast<void *>(GetProcAddress(dll, "terrikon_qt_thread_exit_probe")));
    const int result = run ? run() : 2;
    if (!run)
        std::fputs("FAIL: probe symbol not found\n", stderr);
    if (!FreeLibrary(dll))
        return 2;
    return result;
}
