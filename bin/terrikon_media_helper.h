/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_MEDIA_HELPER_H
#define TERRIKON_MEDIA_HELPER_H

/*
 * A short-lived supervisor owns external media helpers. It never loads the
 * player, its profile or plugins. The interface starts it in a private
 * process group (POSIX) or captures it with a QProcess (Windows).
 */
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <wchar.h>

#define TERRIKON_HELPER_MODE L"--internal-terrikon-media-helper"

/* The launcher and UI permit only these existing components. */
static bool terrikon_helper_name(const wchar_t *name)
{
    const wchar_t *const names[] = { L"ffmpeg.exe", L"ffprobe.exe", L"yt-dlp.exe",
                                     L"curl.exe", L"tar.exe" };
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i)
        if (!_wcsicmp(name, names[i]))
            return true;
    return false;
}

static bool terrikon_helper_under(const wchar_t *program, const wchar_t *dir,
                                  const wchar_t *name)
{
    const size_t n = wcslen(dir) + wcslen(name) + 2;
    wchar_t *expected = malloc(n * sizeof(*expected));
    if (!expected)
        return false;
    swprintf(expected, n, L"%ls\\%ls", dir, name);
    wchar_t *full = malloc(32768 * sizeof(*full));
    const DWORD length = full ? GetFullPathNameW(expected, 32768, full, NULL) : 0;
    const bool matches = length && length < 32768 && !_wcsicmp(program, full);
    free(full);
    free(expected);
    return matches;
}

static bool terrikon_helper_path(const wchar_t *program)
{
    wchar_t *full = malloc(32768 * sizeof(*full));
    wchar_t *directory = malloc(32768 * sizeof(*directory));
    if (!full || !directory)
    {
        free(full); free(directory);
        return false;
    }
    const DWORD length = GetFullPathNameW(program, 32768, full, NULL);
    wchar_t *name = length && length < 32768 ? wcsrchr(full, L'\\') : NULL;
    bool allowed = false;
    /* Require an absolute, normalized spelling. Never resolve an arbitrary
     * relative command or a search-path executable in this mode. */
    if (!name || !terrikon_helper_name(++name)
        || !((program[0] && program[1] == L':' && program[2] == L'\\')
          || (program[0] == L'\\' && program[1] == L'\\')))
        goto out;
    const bool system = !_wcsicmp(name, L"curl.exe") || !_wcsicmp(name, L"tar.exe");
    if (system)
    {
        const UINT count = GetSystemDirectoryW(directory, 32768);
        allowed = count && count < 32768 && terrikon_helper_under(full, directory, name);
        goto out;
    }
    const DWORD count = GetModuleFileNameW(NULL, directory, 32768);
    if (count && count < 32768)
    {
        wchar_t *base = wcsrchr(directory, L'\\');
        if (base)
        {
            *base = L'\0';
            allowed = terrikon_helper_under(full, directory, name);
            if (!allowed && wcslen(directory) + 7 < 32768)
            {
                wcscat(directory, L"\\tools");
                allowed = terrikon_helper_under(full, directory, name);
            }
        }
    }
    if (!allowed)
    {
        PWSTR local = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &local)))
        {
            if (wcslen(local) + 16 < 32768)
            {
                wcscpy(directory, local);
                wcscat(directory, L"\\terrikon\\tools");
                allowed = terrikon_helper_under(full, directory, name);
            }
            CoTaskMemFree(local);
        }
    }
out:
    free(full); free(directory);
    return allowed;
}

/* CommandLineToArgvW decoded the incoming arguments. Re-encode each
 * individually using the Windows CRT quoting rules (including trailing
 * backslashes). No shell is involved. */
static wchar_t *terrikon_helper_command(int argc, wchar_t **argv)
{
    size_t capacity = 1;
    for (int i = 0; i < argc; ++i)
    {
        const size_t len = wcslen(argv[i]);
        if (len > 32767 || capacity + 2 * len + 3 > 32767)
            return NULL;
        capacity += 2 * len + 3;
    }
    wchar_t *command = malloc(capacity * sizeof(*command));
    if (!command)
        return NULL;
    wchar_t *out = command;
    for (int i = 0; i < argc; ++i)
    {
        if (i)
            *out++ = L' ';
        *out++ = L'"';
        size_t slashes = 0;
        for (const wchar_t *p = argv[i]; ; ++p)
        {
            if (*p == L'\\')
            {
                ++slashes;
                continue;
            }
            const size_t copies = (*p == L'"' || !*p) ? 2 * slashes : slashes;
            for (size_t j = 0; j < copies; ++j)
                *out++ = L'\\';
            slashes = 0;
            if (!*p)
                break;
            if (*p == L'"')
                *out++ = L'\\';
            *out++ = *p;
        }
        *out++ = L'"';
    }
    *out = L'\0';
    return command;
}

static HANDLE terrikon_helper_std(DWORD kind)
{
    HANDLE current = GetStdHandle(kind), copy = NULL;
    if (!current || current == INVALID_HANDLE_VALUE)
    {
        SECURITY_ATTRIBUTES inherit = { sizeof(inherit), NULL, TRUE };
        current = CreateFileW(L"NUL", kind == STD_INPUT_HANDLE ? GENERIC_READ : GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, NULL);
        return current == INVALID_HANDLE_VALUE ? NULL : current;
    }
    if (!DuplicateHandle(GetCurrentProcess(), current, GetCurrentProcess(), &copy,
                         0, TRUE, DUPLICATE_SAME_ACCESS))
        return NULL;
    return copy;
}

static int terrikon_media_helper(int argc, wchar_t **argv)
{
    if (argc < 4 || !terrikon_helper_path(argv[3]))
        return 125;
    wchar_t *end;
    const unsigned long parent_id = wcstoul(argv[2], &end, 10);
    if (!parent_id || *end || parent_id > UINT32_MAX)
        return 125;
    HANDLE parent = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                                FALSE, (DWORD) parent_id);
    if (!parent)
        return 125;
    FILETIME parent_created, own_created, ignored1, ignored2, ignored3;
    if (!GetProcessTimes(parent, &parent_created, &ignored1, &ignored2, &ignored3)
        || !GetProcessTimes(GetCurrentProcess(), &own_created, &ignored1, &ignored2, &ignored3)
        || CompareFileTime(&parent_created, &own_created) > 0
        || WaitForSingleObject(parent, 0) != WAIT_TIMEOUT)
    {
        CloseHandle(parent);
        return 125;
    }

    int result = 125;
    HANDLE job = CreateJobObjectW(NULL, NULL);
    HANDLE stdio[3] = { NULL, NULL, NULL };
    wchar_t *command = NULL;
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = NULL;
    bool initialized = false;
    if (!job)
        goto out;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = { 0 };
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        goto out;
    stdio[0] = terrikon_helper_std(STD_INPUT_HANDLE);
    stdio[1] = terrikon_helper_std(STD_OUTPUT_HANDLE);
    stdio[2] = terrikon_helper_std(STD_ERROR_HANDLE);
    if (!stdio[0] || !stdio[1] || !stdio[2])
        goto out;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    attrs = size ? malloc(size) : NULL;
    if (!attrs || !InitializeProcThreadAttributeList(attrs, 1, 0, &size))
        goto out;
    initialized = true;
    if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   stdio, sizeof(stdio), NULL, NULL))
        goto out;
    STARTUPINFOEXW startup = { 0 };
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = stdio[0];
    startup.StartupInfo.hStdOutput = stdio[1];
    startup.StartupInfo.hStdError = stdio[2];
    startup.lpAttributeList = attrs;
    DWORD flags = CREATE_SUSPENDED | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT;
    const DWORD priority = GetPriorityClass(GetCurrentProcess());
    if (priority == BELOW_NORMAL_PRIORITY_CLASS || priority == IDLE_PRIORITY_CLASS)
        flags |= priority;

    PROCESS_INFORMATION child = { 0 };
    for (unsigned attempt = 0; attempt < 2; ++attempt)
    {
        free(command);
        command = terrikon_helper_command(argc - 3, argv + 3);
        if (!command || !CreateProcessW(argv[3], command, NULL, NULL, TRUE,
                                       flags, NULL, NULL, &startup.StartupInfo, &child))
            goto out;
        if (AssignProcessToJobObject(job, child.hProcess))
            break;
        /* Win7 cannot nest jobs. Try breakaway only when allowed by the
         * enclosing job; the child has not executed any user code. */
        TerminateProcess(child.hProcess, 125);
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        child.hProcess = NULL;
        JOBOBJECT_BASIC_LIMIT_INFORMATION enclosing;
        if (attempt || !QueryInformationJobObject(NULL, JobObjectBasicLimitInformation,
                                                  &enclosing, sizeof(enclosing), NULL)
            || !(enclosing.LimitFlags & JOB_OBJECT_LIMIT_BREAKAWAY_OK))
            goto out;
        flags |= CREATE_BREAKAWAY_FROM_JOB;
    }
    if (!child.hProcess)
        goto out;
    if (ResumeThread(child.hThread) != (DWORD)-1)
    {
        const HANDLE wait[] = { child.hProcess, parent };
        if (WaitForMultipleObjects(2, wait, FALSE, INFINITE) == WAIT_OBJECT_0)
        {
            DWORD code;
            if (GetExitCodeProcess(child.hProcess, &code))
                result = (int) code;
        }
    }
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
out:
    if (initialized)
        DeleteProcThreadAttributeList(attrs);
    free(attrs);
    free(command);
    if (job)
        CloseHandle(job); /* also terminates any remaining descendants */
    for (size_t i = 0; i < 3; ++i)
        if (stdio[i])
            CloseHandle(stdio[i]);
    CloseHandle(parent);
    return result;
}

#else
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
# include <sys/prctl.h>
#endif

#define TERRIKON_HELPER_MODE "--internal-terrikon-media-helper"

static bool terrikon_helper_under(const char *program, const char *directory,
                                  const char *name)
{
    const size_t n = strlen(directory) + strlen(name) + 2;
    char *expected = malloc(n);
    if (!expected)
        return false;
    snprintf(expected, n, "%s/%s", directory, name);
    char *requested = realpath(program, NULL);
    char *permitted = realpath(expected, NULL);
    const bool matches = requested && permitted && !strcmp(requested, permitted);
    free(requested); free(permitted); free(expected);
    return matches;
}

static bool terrikon_helper_path(const char *program, const char *launcher)
{
    const char *name = strrchr(program, '/');
    if (program[0] != '/' || !name)
        return false;
    ++name;
    const bool system = !strcmp(name, "curl") || !strcmp(name, "tar");
    if (!system && strcmp(name, "ffmpeg") && strcmp(name, "ffprobe") && strcmp(name, "yt-dlp"))
        return false;
    const char *const directories[] = { "/usr/bin", "/usr/local/bin", "/bin" };
    for (size_t i = 0; i < sizeof(directories) / sizeof(*directories); ++i)
        if (terrikon_helper_under(program, directories[i], name))
            return true;
    if (system)
        return false;
    char *base = realpath(launcher, NULL);
    if (base)
    {
        char *slash = strrchr(base, '/');
        if (slash)
        {
            *slash = '\0';
            if (terrikon_helper_under(program, base, name))
            {
                free(base);
                return true;
            }
            const size_t n = strlen(base) + 7;
            char *tools = malloc(n);
            if (tools)
            {
                snprintf(tools, n, "%s/tools", base);
                const bool allowed = terrikon_helper_under(program, tools, name);
                free(tools);
                if (allowed)
                {
                    free(base);
                    return true;
                }
            }
        }
        free(base);
    }
    const char *data = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    const bool explicit_data = data && data[0] == '/';
    const char *root = explicit_data ? data : home;
    if (!root || root[0] != '/')
        return false;
    const size_t n = strlen(root) + sizeof("/.local/share/terrikon/tools");
    char *tools = malloc(n);
    if (!tools)
        return false;
    snprintf(tools, n, "%s%s/terrikon/tools", root, explicit_data ? "" : "/.local/share");
    const bool allowed = terrikon_helper_under(program, tools, name);
    free(tools);
    return allowed;
}

static volatile sig_atomic_t terrikon_helper_child_group;

static void terrikon_helper_parent_gone(int signal_number)
{
    (void)signal_number;
    const pid_t child = (pid_t)terrikon_helper_child_group;
    if (child > 0)
        kill(-child, SIGKILL);
    _exit(125);
}

static int terrikon_media_helper(int argc, const char *argv[])
{
    if (argc < 4 || geteuid() != getuid() || getegid() != getgid()
        || getpgrp() != getpid())
        return 125;
    char *end;
    errno = 0;
    const long parent = strtol(argv[2], &end, 10);
    if (errno || *end || parent <= 1 || parent != (long)getppid())
        return 125;
    struct sigaction action = { .sa_handler = terrikon_helper_parent_gone };
    sigemptyset(&action.sa_mask);
    sigset_t blocked, previous;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &blocked, &previous) < 0
        || sigaction(SIGTERM, &action, NULL) < 0)
        return 125;
    // VLC normally masks termination signals on its worker threads.
    sigdelset(&previous, SIGTERM);
#ifdef __linux__
    if (prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 || parent != (long)getppid())
        return 125;
#endif
    /* Path checks and loading the executable are done in the tool child.
     * Its group is separate from the supervisor so ordinary tool exit can
     * also dispose of any remaining descendants without losing the status. */
    const pid_t self = getpid();
    const pid_t child = fork();
    if (child < 0)
        return 125;
    if (!child)
    {
        if (setpgid(0, 0) < 0)
            _exit(125);
#ifdef __linux__
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) < 0 || getppid() != self)
            _exit(125);
#else
        (void)self;
#endif
        signal(SIGTERM, SIG_DFL);
        sigprocmask(SIG_SETMASK, &previous, NULL);
        if (!terrikon_helper_path(argv[3], argv[0]))
            _exit(125);
        execv(argv[3], (char *const *)(argv + 3));
        _exit(127);
    }
    /* Establish the group even if cancellation wins the race with the child. */
    if (setpgid(child, child) < 0 && errno != EACCES && errno != ESRCH)
    {
        kill(child, SIGKILL);
        return 125;
    }
    terrikon_helper_child_group = (sig_atomic_t)child;
    sigprocmask(SIG_SETMASK, &previous, NULL);

    // Keep the child's PID reserved until the process group is disposed of.
    siginfo_t info;
    int ret;
    do
        ret = waitid(P_PID, child, &info, WEXITED | WNOWAIT);
    while (ret < 0 && errno == EINTR);
    if (ret < 0)
        terrikon_helper_parent_gone(0);
    sigprocmask(SIG_BLOCK, &blocked, NULL);
    kill(-child, SIGKILL);
    terrikon_helper_child_group = 0;
    int status;
    do
        ret = waitpid(child, &status, 0);
    while (ret < 0 && errno == EINTR);
    return ret > 0 && WIFEXITED(status) ? WEXITSTATUS(status)
         : ret > 0 && WIFSIGNALED(status) ? 128 + WTERMSIG(status) : 125;
}
#endif
#endif
