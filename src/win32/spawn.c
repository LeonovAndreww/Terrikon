/*****************************************************************************
 * spawn.c
 *****************************************************************************
 * Copyright (C) 2022 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <windows.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>

#include <vlc_common.h>
#include <vlc_fs.h>
#include <vlc_spawn.h>
#include "spawn_argv.h"
#include <vlc_charset.h>

static LPPROC_THREAD_ATTRIBUTE_LIST allow_hstd_inherit(HANDLE *handles)
{
    SIZE_T attribute_list_size;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attribute_list_size);

    LPPROC_THREAD_ATTRIBUTE_LIST lpAttributeList = malloc(attribute_list_size);
    if (unlikely(!lpAttributeList))
        return NULL;

    BOOL result;
    result = InitializeProcThreadAttributeList(lpAttributeList, 1, 0,
                                               &attribute_list_size);
    if (unlikely(!result))
        goto error;

    /* duplicated handles in authorized list will cause CreateProcess() failure */
    int nb_handles = handles[2] == INVALID_HANDLE_VALUE ? 2 : 3;
    if (handles[0] == handles[nb_handles - 1])
        --nb_handles;
    if (nb_handles > 2 && (handles[1] == handles[2]))
        --nb_handles;
    if (nb_handles > 1 && (handles[0] == handles[1])) {
        ++handles;
        --nb_handles;
    }

    result = UpdateProcThreadAttribute(lpAttributeList, 0,
                                       PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                       sizeof(*handles) * nb_handles, NULL, NULL);
    if (unlikely(!result))
        goto error;

    return lpAttributeList;

error:
    if (lpAttributeList)
        free(lpAttributeList);
    return NULL;
}

static HANDLE dup_handle_from_fd(const int fd)
{
    intptr_t vlc_handle = _get_osfhandle(fd);
    if (vlc_handle == (intptr_t)INVALID_HANDLE_VALUE)
        return INVALID_HANDLE_VALUE;

    if (vlc_handle == -2)
        return INVALID_HANDLE_VALUE;

    HANDLE dup_inheritable_handle;
    BOOL result = DuplicateHandle(GetCurrentProcess(), (HANDLE)vlc_handle, GetCurrentProcess(),
                                  &dup_inheritable_handle, 0, TRUE, DUPLICATE_SAME_ACCESS);
    if (!result)
        return INVALID_HANDLE_VALUE;

    return dup_inheritable_handle;
}

struct vlc_spawn_group {
    HANDLE job, process;
};

static int vlc_spawn_inner(pid_t *restrict pid, const char *path,
                           const int fdv[4], const char *const *argv,
                           bool search, vlc_spawn_group_t *group)
{
    assert(pid != NULL);
    assert(path != NULL);
    assert(fdv != NULL);
    assert(argv != NULL);

    int ret = EINVAL;
    int nulfd = -1;
    HANDLE nul_handle = INVALID_HANDLE_VALUE;
    PROCESS_INFORMATION pi = {0};
    STARTUPINFOEXW siEx = {
        .StartupInfo = {
            .cb         = sizeof(siEx),
            .hStdInput  = INVALID_HANDLE_VALUE,
            .hStdOutput = INVALID_HANDLE_VALUE,
            .hStdError  = INVALID_HANDLE_VALUE,
            .dwFlags    = STARTF_USESTDHANDLES
        }
    };

    wchar_t *application_name = NULL;
    wchar_t *wide_path = ToWide(path);
    if (unlikely(wide_path == NULL))
        return ENOMEM;
    wchar_t *cmdline = NULL;

    HANDLE hstd[3] = { INVALID_HANDLE_VALUE, INVALID_HANDLE_VALUE,
                       INVALID_HANDLE_VALUE };
    bool need_nul = false;

    for (int i = 0; i < 3; i++) {
        if (fdv[i] == -1) {
            need_nul = true;
            continue;
        }

        hstd[i] = dup_handle_from_fd(fdv[i]);
        if (hstd[i] == INVALID_HANDLE_VALUE) {
            if (fdv[i] < 0 || fdv[i] > 2) {
                ret = EBADF;
                goto error;
            }
            need_nul = true;
        }
    }

    if (need_nul) {
        nulfd = _open("\\\\.\\NUL", O_RDWR);
        if (unlikely(nulfd == -1)) {
            ret = errno;
            goto error;
        }

        nul_handle = dup_handle_from_fd(nulfd);
        if (unlikely(nul_handle == INVALID_HANDLE_VALUE)) {
            ret = EBADF;
            goto error;
        }

        for (int i = 0; i < 3; i++)
            if (hstd[i] == INVALID_HANDLE_VALUE)
                hstd[i] = nul_handle;
    }

    siEx.StartupInfo.hStdInput  = hstd[0];
    siEx.StartupInfo.hStdOutput = hstd[1];
    siEx.StartupInfo.hStdError  = hstd[2];

    HANDLE handles[3] = {
        siEx.StartupInfo.hStdInput,
        siEx.StartupInfo.hStdOutput,
        siEx.StartupInfo.hStdError
    };
    siEx.lpAttributeList = allow_hstd_inherit(handles);
    if (unlikely(!siEx.lpAttributeList)) {
        ret = ENOMEM;
        goto error;
    }

    if (search) {
        wchar_t short_path[MAX_PATH];
        if (!SetSearchPathMode(BASE_SEARCH_PATH_ENABLE_SAFE_SEARCHMODE))
            goto error;

        DWORD path_size = SearchPathW(NULL, wide_path, NULL, ARRAY_SIZE(short_path), short_path, NULL);
        if (path_size == 0) {
            ret = ENOENT;
            goto error;
        }
        if (path_size <= ARRAY_SIZE(short_path)) {
            application_name = _wcsdup(short_path);
            if (unlikely(!application_name)) {
                ret = ENOMEM;
                goto error;
            }
        } else {
            application_name = malloc(path_size * sizeof(*application_name));
            if (unlikely(!application_name)) {
                ret = ENOMEM;
                goto error;
            }

            DWORD full_path_size = SearchPathW(NULL, wide_path, NULL, path_size, application_name, NULL);
            if (unlikely(path_size < full_path_size)) {
                ret = ENOENT;
                goto error;
            }
        }
    } else {
        application_name = wide_path;
    }

    if (likely(argv[0])) {
        char *command = vlc_win32_spawn_command(argv);
        if (unlikely(command == NULL)) {
            ret = ENOMEM;
            goto error;
        }
        cmdline = ToWide(command);
        free(command);
        if (unlikely(cmdline == NULL)) {
            ret = ENOMEM;
            goto error;
        }
    }

    DWORD flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW;
    if (group)
        flags |= CREATE_SUSPENDED;
    BOOL bSuccess;
retry_create:
    bSuccess = CreateProcessW(application_name, cmdline, NULL,
                                   NULL, TRUE, flags,
                                   NULL, NULL, &siEx.StartupInfo, &pi);
    if (!bSuccess) {
        switch (GetLastError()) {
            case ERROR_FILE_NOT_FOUND:
            case ERROR_PATH_NOT_FOUND:
                ret = ENOENT;
                goto error;
            case ERROR_ACCESS_DENIED:
                ret = EACCES;
                goto error;
            case ERROR_BAD_EXE_FORMAT:
                ret = ENOEXEC;
                goto error;
            default:
                ret = EINVAL;
                goto error;
        }
    }

    if (group) {
        if (!AssignProcessToJobObject(group->job, pi.hProcess)) {
            // Windows 7 does not support nested jobs. No uncontained
            // fallback: the process is suspended and has not run.
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            pi.hProcess = NULL;
            JOBOBJECT_BASIC_LIMIT_INFORMATION enclosing;
            if (!(flags & CREATE_BREAKAWAY_FROM_JOB)
                && QueryInformationJobObject(NULL, JobObjectBasicLimitInformation,
                                              &enclosing, sizeof(enclosing), NULL)
                && (enclosing.LimitFlags & JOB_OBJECT_LIMIT_BREAKAWAY_OK)) {
                flags |= CREATE_BREAKAWAY_FROM_JOB;
                goto retry_create;
            }
            ret = EACCES;
            goto error;
        }
        if (ResumeThread(pi.hThread) == (DWORD)-1) {
            TerminateJobObject(group->job, 1);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            ret = EIO;
            goto error;
        }
        group->process = pi.hProcess;
    }

    *pid = pi.dwProcessId;

    if (!group)
        CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    ret = 0;

error:
    if (nulfd != -1)
        vlc_close(nulfd);
    if (nul_handle != INVALID_HANDLE_VALUE)
        CloseHandle(nul_handle);

    for (int i = 0; i < 3; i++)
        if (hstd[i] != INVALID_HANDLE_VALUE && hstd[i] != nul_handle)
            CloseHandle(hstd[i]);

    if (siEx.lpAttributeList) {
        DeleteProcThreadAttributeList(siEx.lpAttributeList);
        free(siEx.lpAttributeList);
    }

    if (application_name != wide_path)
        free(application_name);
    free(wide_path);
    free(cmdline);

    return ret;
}

int vlc_spawnp(pid_t *restrict pid, const char *path,
               const int *fdv, const char *const *argv)
{
    return vlc_spawn_inner(pid, path, fdv, argv, true, NULL);
}

int vlc_spawn(pid_t *restrict pid, const char *file,
              const int *fdv, const char *const *argv)
{
    return vlc_spawn_inner(pid, file, fdv, argv, false, NULL);
}

int vlc_spawnp_group(vlc_spawn_group_t **group, const char *path,
                     const int *fdv, const char *const *argv)
{
    vlc_spawn_group_t *child = calloc(1, sizeof(*child));
    if (!child)
        return ENOMEM;
    child->job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {0};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    int ret = EACCES;
    if (child->job && SetInformationJobObject(child->job,
            JobObjectExtendedLimitInformation, &limit, sizeof(limit))) {
        pid_t pid;
        ret = vlc_spawn_inner(&pid, path, fdv, argv, true, child);
        if (!ret) {
            *group = child;
            return 0;
        }
    }
    if (child->job)
        CloseHandle(child->job);
    if (child->process)
        CloseHandle(child->process);
    free(child);
    return ret;
}

void vlc_spawn_group_stop(vlc_spawn_group_t *child)
{
    // The original, never-reopened process handle remains valid even if
    // the extractor has exited. The private job also owns descendants.
    TerminateJobObject(child->job, 1);
    CloseHandle(child->job);
    WaitForSingleObject(child->process, 1000);
    CloseHandle(child->process);
    free(child);
}

int vlc_waitpid(pid_t pid)
{
    HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!process)
        return -1;

    WaitForSingleObject(process, INFINITE);

    DWORD exit_code;
    BOOL success = GetExitCodeProcess(process, &exit_code);

    CloseHandle(process);
    if (success)
        return exit_code;
    return -1;
}
