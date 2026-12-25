/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../src/win32/spawn_argv.h"
#include <assert.h>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
#endif

int main(void)
{
    const char *args[] = {"C:\\Program Files\\Terrikon\\yt-dlp.exe",
        "--batch-file", "-", "", "two words", "one\"quote", "ending\\",
        "\\\"quote", "кириллица", NULL};
    char *command = vlc_win32_spawn_command(args);
    assert(command);
    assert(!strcmp(command,
        "\"C:\\Program Files\\Terrikon\\yt-dlp.exe\" \"--batch-file\" \"-\" "
        "\"\" \"two words\" \"one\\\"quote\" \"ending\\\\\" "
        "\"\\\\\\\"quote\" \"кириллица\""));
#ifdef _WIN32
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                    command, -1, NULL, 0);
    assert(length > 0);
    wchar_t *wide = malloc(length * sizeof(*wide));
    assert(wide && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                       command, -1, wide, length));
    int argc;
    wchar_t **decoded = CommandLineToArgvW(wide, &argc);
    assert(decoded && argc == 9);
    for (int i = 0; i < argc; ++i) {
        char actual[256];
        assert(WideCharToMultiByte(CP_UTF8, 0, decoded[i], -1, actual,
                                   sizeof(actual), NULL, NULL));
        assert(!strcmp(actual, args[i]));
    }
    LocalFree(decoded);
    free(wide);
#endif
    free(command);
    puts("PASS Windows argument boundaries and quoting");
}
