/*****************************************************************************
 * winvlc.c: the Windows VLC media player
 *****************************************************************************
 * Copyright (C) 1998-2011 the VideoLAN team
 *
 * Authors: Vincent Seguin <seguin@via.ecp.fr>
 *          Samuel Hocevar <sam@zoy.org>
 *          Gildas Bazin <gbazin@videolan.org>
 *          Derk-Jan Hartman <hartman at videolan dot org>
 *          Lots of other people, see the libvlc AUTHORS file
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#ifndef UNICODE
#define UNICODE
#endif

#include <vlc/vlc.h>
#include <windows.h>
#include <shellapi.h>

#include <stdio.h>
#include <stdint.h>
#include <fcntl.h>
#include <io.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <dbghelp.h>
#include <terrikon_language_win32.h>
#include "terrikon_crashdump.h"
#include "terrikon_media_helper.h"
#include "terrikon_portable_cache.h"
#include "terrikon_portable_import.h"

#include "../lib/libvlc_internal.h"

#ifdef HAVE_BREAKPAD
void CheckCrashDump( const wchar_t* crashdump_path );
void* InstallCrashHandler( const wchar_t* crashdump_path );
void ReleaseCrashHandler( void* handler );
#endif

static char *FromWide (const wchar_t *wide)
{
    size_t len;
    len = WideCharToMultiByte (CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);

    char *out = (char *)malloc (len);
    if (out)
        WideCharToMultiByte (CP_UTF8, 0, wide, -1, out, len, NULL, NULL);
    return out;
}

static void PrioritizeSystem32(void)
{
#if _WIN32_WINNT < _WIN32_WINNT_WIN8
    BOOL (WINAPI *SetProcessMitigationPolicy)(PROCESS_MITIGATION_POLICY, PVOID, SIZE_T);
    HINSTANCE h_Kernel32 = GetModuleHandle(TEXT("kernel32.dll"));
    if ( !h_Kernel32 )
        return;
    SetProcessMitigationPolicy = (BOOL (WINAPI *)(PROCESS_MITIGATION_POLICY, PVOID, SIZE_T))
                                   GetProcAddress(h_Kernel32, "SetProcessMitigationPolicy");
    if (SetProcessMitigationPolicy == NULL)
        return;
#endif
    PROCESS_MITIGATION_IMAGE_LOAD_POLICY m = { .Flags = 0 };
    m.PreferSystem32Images = 1;
    SetProcessMitigationPolicy( ProcessImageLoadPolicy, &m, sizeof( m ) );
}

const char vlc_module_name[] = "terrikon";

static void vlc_kill(void *data)
{
    HANDLE *semp = data;

    ReleaseSemaphore(*semp, 1, NULL);
}

/* DbgHelp can fault or deadlock inside a crashed process. Only the
 * short-lived helper loads it; the coordinator waits with a deadline. */
typedef BOOL (WINAPI *MiniDumpWriteDumpFn)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
    PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION,
    PMINIDUMP_CALLBACK_INFORMATION);

#define CRASH_WORKER L"--internal-terrikon-crash-dump"

static const MINIDUMP_TYPE crash_types[] = {
    MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo,
    MiniDumpNormal,
    MiniDumpWithThreadInfo,
};

static bool parse_dump_number(const wchar_t *str, uintptr_t *value)
{
    if (!*str)
        return false;
    uintptr_t n = 0;
    for (; *str; ++str)
    {
        if (*str < L'0' || *str > L'9')
            return false;
        unsigned digit = *str - L'0';
        if (n > (UINTPTR_MAX - digit) / 10)
            return false;
        n = n * 10 + digit;
    }
    *value = n;
    return true;
}

static int terrikon_dump_child(int argc, wchar_t **argv)
{
    uintptr_t process_value, file_value, thread_id, ep, attempt;
    if (argc != 7
     || !parse_dump_number(argv[2], &process_value)
     || !parse_dump_number(argv[3], &file_value)
     || !parse_dump_number(argv[4], &thread_id) || thread_id > MAXDWORD
     || !parse_dump_number(argv[5], &ep)
     || !parse_dump_number(argv[6], &attempt) || attempt >= ARRAY_SIZE(crash_types))
        return 1;

    /* Do not inherit the parent's exception UI or start VLC/Qt. */
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    HANDLE process = (HANDLE)process_value;
    HANDLE file = (HANDLE)file_value;
    DWORD pid = GetProcessId(process);
    if (!pid || pid == GetCurrentProcessId() || GetFileType(file) != FILE_TYPE_DISK)
        return 1;

    HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    MiniDumpWriteDumpFn write = dbghelp
        ? (MiniDumpWriteDumpFn)(void *)GetProcAddress(dbghelp, "MiniDumpWriteDump") : NULL;
    if (!write)
        return 1;

    /* Both the exception pointers and their pointees live in the target.
     * The last attempt is a threads-only snapshot if reading them fails. */
    MINIDUMP_EXCEPTION_INFORMATION info = {
        (DWORD)thread_id, (EXCEPTION_POINTERS *)ep, TRUE
    };
    return !write(process, pid, file, crash_types[attempt],
                  attempt < 2 && ep ? &info : NULL, NULL, NULL);
}

static HANDLE crash_request, crash_done, crash_thread;
static EXCEPTION_POINTERS *crash_exception;
static DWORD crash_thread_id;
static wchar_t crash_executable[MAX_PATH];

static bool terrikon_dump_attempt(HANDLE target, const wchar_t *temp, unsigned attempt)
{
    SECURITY_ATTRIBUTES inheritable = { sizeof(inheritable), NULL, TRUE };
    HANDLE file = CreateFileW(temp, GENERIC_READ | GENERIC_WRITE, 0, &inheritable,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return false;

    bool ok = false;
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &bytes);
    LPPROC_THREAD_ATTRIBUTE_LIST attr = bytes ? malloc(bytes) : NULL;
    if (attr && InitializeProcThreadAttributeList(attr, 1, 0, &bytes))
    {
        HANDLE handles[] = { target, file };
        STARTUPINFOEXW startup = { .StartupInfo.cb = sizeof(startup), .lpAttributeList = attr };
        PROCESS_INFORMATION child;
        /* No paths coming from the crashing thread. The application is
         * selected by its absolute path; only these two handles are inherited. */
        wchar_t command[192];
        int count = swprintf(command, ARRAY_SIZE(command),
            L"crashdump " CRASH_WORKER L" %llu %llu %lu %llu %u",
            (unsigned long long)(uintptr_t)target, (unsigned long long)(uintptr_t)file,
            crash_thread_id, (unsigned long long)(uintptr_t)crash_exception, attempt);
        if (count > 0 && count < (int)ARRAY_SIZE(command)
         && UpdateProcThreadAttribute(attr, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                   handles, sizeof(handles), NULL, NULL)
         && CreateProcessW(crash_executable, command, NULL, NULL, TRUE,
                   CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                   NULL, NULL, &startup.StartupInfo, &child))
        {
            CloseHandle(child.hThread);
            DWORD exit_code;
            if (WaitForSingleObject(child.hProcess, 2500) != WAIT_OBJECT_0)
            {
                TerminateProcess(child.hProcess, 1);
                WaitForSingleObject(child.hProcess, 500);
            }
            else if (GetExitCodeProcess(child.hProcess, &exit_code) && exit_code == 0)
            {
                LARGE_INTEGER zero = { .QuadPart = 0 }, size;
                char signature[4];
                DWORD read;
                ok = GetFileSizeEx(file, &size) && size.QuadPart >= (LONGLONG)sizeof(MINIDUMP_HEADER)
                  && SetFilePointerEx(file, zero, NULL, FILE_BEGIN)
                  && ReadFile(file, signature, sizeof(signature), &read, NULL)
                  && read == sizeof(signature) && !memcmp(signature, "MDMP", sizeof(signature));
            }
            CloseHandle(child.hProcess);
        }
        DeleteProcThreadAttributeList(attr);
    }
    free(attr);
    CloseHandle(file);
    if (!ok)
        DeleteFileW(temp);
    return ok;
}

static DWORD WINAPI terrikon_dump_thread(LPVOID unused)
{
    (void)unused;
    if (WaitForSingleObject(crash_request, INFINITE) != WAIT_OBJECT_0)
        return 1;
    if (crash_thread_id != 0)
    {
        PWSTR local;
        if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &local)))
        {
            wchar_t directory[MAX_PATH], path[MAX_PATH], temp[MAX_PATH];
            int len = _snwprintf(directory, ARRAY_SIZE(directory), L"%ls\\terrikon", local);
            if (len > 0 && len < (int)ARRAY_SIZE(directory))
                CreateDirectoryW(directory, NULL);
            len = _snwprintf(directory, ARRAY_SIZE(directory), L"%ls\\terrikon\\crashes", local);
            CoTaskMemFree(local);
            if (len > 0 && len < (int)ARRAY_SIZE(directory))
            {
                CreateDirectoryW(directory, NULL);
                SYSTEMTIME t;
                GetLocalTime(&t);
                len = _snwprintf(temp, ARRAY_SIZE(temp),
                    L"%ls\\terrikon-%04u%02u%02u-%02u%02u%02u-%03u-%lu.tmp", directory,
                    t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
                    t.wMilliseconds, GetCurrentProcessId());
                HANDLE target;
                if (len > 0 && len < (int)ARRAY_SIZE(temp)
                 && DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(),
                         &target, PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, TRUE, 0))
                {
                    for (unsigned attempt = 0; attempt < ARRAY_SIZE(crash_types); ++attempt)
                    {
                        if (!terrikon_dump_attempt(target, temp, attempt))
                            continue;
                        len = _snwprintf(path, ARRAY_SIZE(path), L"%.*ls%ls",
                            len - 4, temp, attempt < 2 ? L".dmp" : L"-threads.dmp");
                        if (len <= 0 || len >= (int)ARRAY_SIZE(path)
                         || !MoveFileExW(temp, path, MOVEFILE_WRITE_THROUGH))
                            DeleteFileW(temp);
                        break;
                    }
                    CloseHandle(target);
                }
            }
        }
    }
    SetEvent(crash_done);
    return 0;
}

static LONG WINAPI terrikon_crash(EXCEPTION_POINTERS *ep)
{
    static volatile LONG once;
    if (!InterlockedExchange(&once, 1))
    {
        crash_thread_id = GetCurrentThreadId();
        crash_exception = ep;
        SetEvent(crash_request);
        WaitForSingleObject(crash_done, 10000);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void terrikon_setup_dump_thread(void)
{
    const DWORD length = GetModuleFileNameW(NULL, crash_executable, ARRAY_SIZE(crash_executable));
    if (length == 0 || length >= ARRAY_SIZE(crash_executable))
        return;

    crash_request = CreateEventW(NULL, FALSE, FALSE, NULL);
    crash_done = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (crash_request && crash_done)
        crash_thread = CreateThread(NULL, 0, terrikon_dump_thread, NULL, 0, NULL);
    if (crash_thread)
        SetUnhandledExceptionFilter(terrikon_crash);
    else
    {
        if (crash_request)
            CloseHandle(crash_request);
        if (crash_done)
            CloseHandle(crash_done);
        crash_request = crash_done = NULL;
    }
}

static bool IsRussian(const wchar_t *language)
{
    return wcscmp(language, L"ru") == 0 || (wcscmp(language, L"auto") == 0 &&
           PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN);
}

struct portable_prompt {
    bool russian;
};

static enum terrikon_profile_choice AskPortableImport(bool config, bool library, void *data)
{
    struct portable_prompt *prompt = data;
    const wchar_t *text;
    if (config && library)
        text = prompt->russian
            ? L"Скопировать старые настройки и медиатеку? Выбирайте «Да», только если обе записи принадлежат Terrikon, а не VLC."
            : L"Copy the old settings and media library? Choose Yes only if both belong to Terrikon, not VLC.";
    else if (config)
        text = prompt->russian
            ? L"Скопировать старые настройки? Выбирайте «Да», только если они принадлежат Terrikon, а не VLC."
            : L"Copy the old settings? Choose Yes only if they belong to Terrikon, not VLC.";
    else
        text = prompt->russian
            ? L"Скопировать старую медиатеку? Выбирайте «Да», только если она принадлежит Terrikon, а не VLC."
            : L"Copy the old media library? Choose Yes only if it belongs to Terrikon, not VLC.";
    wchar_t message[512];
    _snwprintf(message, ARRAY_SIZE(message), L"%ls\n\n%ls", text, prompt->russian
            ? L"Оригиналы останутся без изменений. «Нет» пропускает перенос, «Отмена» откладывает перенос до следующего запуска."
            : L"The original files will not change. No skips the import; Cancel leaves it for the next launch.");
    const int result = MessageBoxW(NULL, message, L"Terrikon",
                                   MB_YESNOCANCEL | MB_DEFBUTTON3 | MB_ICONQUESTION);
    return result == IDYES ? TerrikonImportConfirm
         : result == IDNO ? TerrikonImportSkip : TerrikonImportCancel;
}

int WINAPI WinMain( HINSTANCE hInstance, HINSTANCE hPrevInstance,
                    LPSTR lpCmdLine,
                    int nCmdShow )
{
    int argc;

    /* VLC does not change the thread locale, so gettext/libintil will use the
     * user default locale as reference. */
    /* gettext versions 0.18-0.18.1 will use the Windows Vista locale name
     * if the GETTEXT_MUI environment variable is set. If not set or if running
     * on Windows 2000/XP/2003 an hard-coded language ID list is used. This
     * putenv() call may become redundant with later versions of gettext. */
    putenv("GETTEXT_MUI=1");
#ifdef TOP_BUILDDIR
    putenv("VLC_PLUGIN_PATH=Z:"TOP_BUILDDIR"/modules");
    putenv("VLC_DATA_PATH=Z:"TOP_SRCDIR"/share");
#endif

#ifndef NDEBUG
    /* Disable stderr buffering. Indeed, stderr can be buffered on Windows (if
     * connected to a pipe). */
    setvbuf (stderr, NULL, _IONBF, BUFSIZ);
#endif

    HeapSetInformation(NULL, HeapEnableTerminationOnCorruption, NULL, 0);

    /* Enable DEP */
    SetProcessDEPPolicy(PROCESS_DEP_ENABLE);

    /* Do NOT load any library from cwd. */
    SetDllDirectory(TEXT(""));

    /***
     * The LoadLibrary* calls from the modules and the 3rd party code
     * will search in SYSTEM32 only
     * */
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    /***
     * Load DLLs from system32 before any other folder (when possible)
     */
    PrioritizeSystem32();

    /* Args */
    wchar_t **wargv = CommandLineToArgvW (GetCommandLine (), &argc);
    if (wargv == NULL)
        return 1;
    if (argc > 1 && !wcscmp(wargv[1], TERRIKON_HELPER_MODE))
    {
        const int result = terrikon_media_helper(argc, wargv);
        LocalFree(wargv);
        return result;
    }
    if (argc > 1 && !wcscmp(wargv[1], CRASH_WORKER))
    {
        const int result = terrikon_dump_child(argc, wargv);
        LocalFree(wargv);
        return result;
    }

    wchar_t portable[TERRIKON_PORTABLE_PATH_CAPACITY];
    const enum terrikon_portable_path portable_state =
        terrikon_PortableProfilePath(portable, ARRAY_SIZE(portable));
    if (portable_state == TerrikonPortableUnavailable)
    {
        /* The options are not read yet: use the saved language */
        wchar_t language[TERRIKON_LANGUAGE_CAPACITY];
        terrikon_load_win_language(language);
        MessageBoxW(NULL, IsRussian(language)
                    ? L"Нет доступа к профилю переносной версии Terrikon. Проверьте права на папку программы и запустите плеер снова."
                    : L"The portable Terrikon profile is not accessible. Check the permissions of the program folder and start the player again.",
                    L"Terrikon", MB_OK | MB_ICONERROR);
        LocalFree(wargv);
        return 1;
    }

    char *argv[argc + 5];
    /* The last option given wins over the switch in the profile */
    enum { CRASHDUMP_UNSET, CRASHDUMP_OFF, CRASHDUMP_ON } crash_option = CRASHDUMP_UNSET;
    int j = 0;
    WCHAR *lang = NULL;

    argv[j++] = strdup("--media-library");
    argv[j++] = strdup("--no-ignore-config");
    argv[j++] = strdup("--terrikon-player");
    struct terrikon_portable_cache cache = { 0 };
    if (portable_state == TerrikonPortableReady && terrikon_CacheIsStale(&cache, portable))
        argv[j++] = strdup("--reset-plugins-cache");
    for (int i = 1; i < argc; i++)
    {
        if(!wcscmp(wargv[i], L"--no-crashdump"))
        {
            crash_option = CRASHDUMP_OFF;
            continue; /* don't give argument to libvlc */
        }
        if (!wcscmp(wargv[i], L"--crashdump"))
        {
            crash_option = CRASHDUMP_ON;
            continue;
        }
        if (wcscmp(wargv[i], L"--language") == 0 || wcsncmp(wargv[i], L"--language=", 11) == 0)
        {
            const WCHAR *value = wargv[i][10] == L'=' ? wargv[i] + 11
                               : (i < argc - 1 && wcsncmp(wargv[i + 1], L"--", 2) != 0) ? wargv[++i] : L"auto";
            free(lang);
            lang = _wcsdup(terrikon_valid_language(value) ? value : L"auto");
            continue;
        }

        argv[j++] = FromWide (wargv[i]);
    }

    argc = j;
    argv[argc] = NULL;
    LocalFree (wargv);
    const enum terrikon_crashdump crash_state =
        crash_option == CRASHDUMP_ON ? TerrikonCrashDumpOn
      : crash_option == CRASHDUMP_OFF ? TerrikonCrashDumpOff
      : terrikon_CrashDumpState(portable_state == TerrikonPortableReady ? portable : NULL);
    const bool crash_handling = crash_state == TerrikonCrashDumpOn;
    if (crash_handling)
        terrikon_setup_dump_thread();

#ifdef HAVE_BREAKPAD
    void* eh = NULL;
    if(crash_handling)
    {
        PWSTR copath;
        if( S_OK != SHGetKnownFolderPath(&FOLDERID_RoamingAppData, KF_FLAG_CREATE, 0, &copath) )
            fprintf( stderr, "Can't open the vlc conf PATH\n" );
        else
        {
            const size_t pathlen = wcslen( copath );
            wchar_t *path = malloc( ( pathlen + wcslen(L"\\vlc\\crashdump") + 1 ) * sizeof(*path) );
            if ( path != NULL)
            {
                memcpy( path, copath, pathlen * sizeof(*path) );
                memcpy( &path[pathlen], L"\\vlc\\crashdump", (wcslen(L"\\vlc\\crashdump") + 1)  * sizeof(*path) );
                CheckCrashDump( path );
                eh = InstallCrashHandler( path );
                free( path );
            }
            CoTaskMemFree( copath );
        }
    }
#endif

    _setmode( _fileno( stdin ), _O_BINARY ); /* Needed for pipes */

    WCHAR savedLanguage[TERRIKON_LANGUAGE_CAPACITY];
    if (!lang)
        terrikon_load_win_language(savedLanguage);
    const WCHAR *language = lang ? lang : savedLanguage;
    if (wcscmp(language, L"auto") != 0)
    {
        char setting[5 + TERRIKON_LANGUAGE_CAPACITY];
        snprintf(setting, sizeof(setting), "LANG=%ls", language);
        putenv(setting);
    }
    struct portable_prompt prompt = {
        .russian = IsRussian(language),
    };
    free(lang);
    if (portable_state == TerrikonPortableReady)
    {
        const unsigned result = terrikon_ImportPortableProfile(portable,
                                                AskPortableImport, &prompt);
        if (result & TerrikonImportFailed)
            MessageBoxW(NULL, prompt.russian
                ? L"Перенос старого профиля не завершён. Terrikon откроется; оригиналы не изменены. Закройте другие копии плеера, проверьте доступ к папке и перезапустите Terrikon, чтобы повторить перенос."
                : L"The old profile was not fully imported. Terrikon will open, and the originals are unchanged. Close other copies, check folder access, and restart Terrikon to retry.",
                L"Terrikon", MB_OK | MB_ICONWARNING);

        /* Do not create an empty destination when retrying next launch.
         * Keep user-supplied command-line overrides after these defaults. */
        if (result & TerrikonImportLibraryPending)
        {
            free(argv[0]);
            argv[0] = strdup("--no-media-library");
        }
        if ((result & TerrikonImportSettingsPending) &&
            terrikon_portable_append(portable, ARRAY_SIZE(portable),
                                     L"\\" TERRIKON_PENDING_CONFIG))
        {
            char *path = FromWide(portable);
            const size_t size = path ? strlen(path) + sizeof("--config=") : 0;
            char *option = size ? malloc(size) : NULL;
            if (option)
            {
                snprintf(option, size, "--config=%s", path);
                memmove(argv + 4, argv + 3, (argc - 2) * sizeof(*argv));
                argv[3] = option;
                ++argc;
            }
            free(path);
        }
    }

    /* Initialize libvlc */
    libvlc_instance_t *vlc;
    vlc = libvlc_new (argc, (const char **)argv);
    if (vlc != NULL && cache.path != NULL)
        terrikon_CacheRebuilt(&cache);
    if (vlc != NULL)
    {
        if (crash_state == TerrikonCrashDumpUnknown)
            msg_Warn(vlc->p_libvlc_int, "crash dumps are off: cannot tell "
                     "whether they are wanted, check crashdump-disabled in "
                     "the profile folder");

        HANDLE sem = CreateSemaphore(NULL, 0, 1, NULL);

        if (sem != NULL)
            libvlc_SetExitHandler(vlc->p_libvlc_int, vlc_kill, &sem);
        libvlc_set_app_id (vlc, "org.VideoLAN.VLC", PACKAGE_VERSION,
                           PACKAGE_NAME);
        libvlc_set_user_agent (vlc, "VLC media player", "VLC/"PACKAGE_VERSION);
        /* without an interface nothing would ever ask to leave */
        if (sem != NULL && libvlc_InternalAddIntf (vlc->p_libvlc_int, NULL) == 0)
        {
            libvlc_InternalPlay (vlc->p_libvlc_int);
            WaitForSingleObject(sem, INFINITE);
        }
        else
            MessageBox(NULL, prompt.russian
                       ? TEXT("Не удалось запустить интерфейс. Переустановите Terrikon.")
                       : TEXT("The interface could not be started. Reinstall Terrikon."),
                       TEXT("Terrikon"), MB_OK|MB_ICONERROR);
        if (sem != NULL)
        {
            // This waits for any exit callback already using the handle.
            libvlc_SetExitHandler(vlc->p_libvlc_int, NULL, NULL);
            CloseHandle(sem);
        }

        libvlc_release (vlc);

        /* Everything is closed and saved by now. Leave at once: on the
         * normal way out Windows ends the threads still around (a library's
         * own, not VLC's) wherever they are, then runs the clean up of each
         * DLL; one ended while holding the lock of the thread keys left the
         * clean up of the C++ runtime waiting for it, and the process stayed
         * there without a window, holding the files and the drive it had
         * opened. */
        fflush (NULL);
        TerminateProcess (GetCurrentProcess (), 0);
    }
    else
        /* Not from the message catalog: the files may be missing here */
        MessageBox (NULL, prompt.russian
                    ? TEXT("Не удалось запустить Terrikon.\n"
                      "Неверные параметры командной строки или не найдены модули. Если вы не задавали параметры, переустановите плеер.\n")
                    : TEXT("Terrikon could not start.\n"
                      "Either the command line options were invalid or no plugins were found. If you did not set any options, reinstall the player.\n"),
                    TEXT("Terrikon"),
                    MB_OK|MB_ICONERROR);


#ifdef HAVE_BREAKPAD
    ReleaseCrashHandler( eh );
#endif
    if (crash_thread)
    {
        SetUnhandledExceptionFilter(NULL);
        SetEvent(crash_request);
        WaitForSingleObject(crash_thread, INFINITE);
        CloseHandle(crash_thread);
        CloseHandle(crash_request);
        CloseHandle(crash_done);
    }
    for (int i = 0; i < argc; i++)
        free (argv[i]);

    (void)hInstance; (void)hPrevInstance; (void)lpCmdLine; (void)nCmdShow;
    return 0;
}
