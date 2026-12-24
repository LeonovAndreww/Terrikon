/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../modules/access/file_recovery.h"

#include <assert.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    assert(argc == 2 && chdir(argv[1]) == 0);
    int first = open("clip", O_RDONLY | O_CREAT, 0600);
    assert(first >= 0);

    struct file_identity identity;
    assert(file_identity_Get(first, &identity));
    int same = open("clip", O_RDONLY);
    assert(same >= 0 && file_identity_Matches(&identity, same));
    close(same);
    close(first);

    assert(rename("clip", "previous") == 0);
    int replacement = open("clip", O_RDONLY | O_CREAT, 0600);
    assert(replacement >= 0 && lseek(replacement, 0, SEEK_SET) == 0);
    assert(!file_identity_Matches(&identity, replacement));
    close(replacement);

#ifdef _WIN32
    assert(file_read_AdvanceOffset(INT64_C(4294967419), 100) == INT64_C(4294967519));
    assert(file_read_AdvanceOffset(INT64_MAX, 0) == INT64_MAX);
    assert(file_read_AdvanceOffset(INT64_MAX, 1) == -1);
    assert(file_read_AdvanceOffset(-1, 100) == -1);
    assert(file_error_CanRetry(ERROR_NOT_READY, false));
    assert(file_error_CanRetry(ERROR_DEV_NOT_EXIST, false));
    assert(file_error_CanRetry(ERROR_DEVICE_NOT_CONNECTED, false));
    assert(file_error_CanRetry(ERROR_SEM_TIMEOUT, false));
    assert(file_error_CanRetry(ERROR_NETNAME_DELETED, true));
    assert(file_error_CanRetry(ERROR_CONNECTION_ABORTED, true));
    assert(file_error_CanRetry(ERROR_UNEXP_NET_ERR, true));
    assert(!file_error_CanRetry(ERROR_NETNAME_DELETED, false));
    assert(!file_error_CanRetry(ERROR_UNEXP_NET_ERR, false));
    assert(!file_error_CanRetry(ERROR_CONNECTION_ABORTED, false));
    assert(!file_error_CanRetry(ERROR_SUCCESS, true));
    assert(!file_error_CanRetry(ERROR_OPERATION_ABORTED, true));
    assert(!file_error_CanRetry(ERROR_CRC, true));
    assert(file_error_CanRetry(ERROR_IO_DEVICE, false));
    assert(!file_error_CanRetry(ERROR_READ_FAULT, true));
    assert(!file_error_CanRetry(ERROR_ACCESS_DENIED, true));
    assert(!file_error_CanRetry(ERROR_SHARING_VIOLATION, true));
    assert(!file_error_CanRetry(ERROR_INVALID_HANDLE, true));
    assert(file_error_CanRetry(ERROR_FILE_NOT_FOUND, false));
    assert(file_error_CanRetry(ERROR_NO_SUCH_DEVICE, false));
    assert(file_error_CanRetry(ERROR_FILE_INVALID, false));
    assert(file_error_CanRetry(ERROR_NO_MEDIA_IN_DRIVE, false));
    assert(!file_error_CanRetry(ERROR_PATH_NOT_FOUND, true));
    assert(!file_error_CanRetry(ERROR_INVALID_DRIVE, true));
    assert(file_error_CanRetry(ERROR_BAD_NETPATH, true));
    assert(file_error_CanRetry(ERROR_NETWORK_UNREACHABLE, true));
    assert(!file_error_CanRetry(ERROR_NETWORK_UNREACHABLE, false));
    assert(file_error_CanReopen(ERROR_FILE_NOT_FOUND, false));
    assert(file_error_CanReopen(ERROR_PATH_NOT_FOUND, false));
    assert(file_error_CanReopen(ERROR_INVALID_DRIVE, false));
    assert(file_error_CanReopen(ERROR_BAD_NETPATH, true));
    assert(file_error_CanReopen(ERROR_BAD_NET_NAME, true));
    assert(file_error_CanReopen(ERROR_NETWORK_UNREACHABLE, true));
    assert(file_error_CanReopen(ERROR_HOST_UNREACHABLE, true));
    assert(file_error_CanReopen(ERROR_NO_NETWORK, true));
    assert(!file_error_CanReopen(ERROR_BAD_NETPATH, false));
    assert(!file_error_CanReopen(ERROR_NO_NETWORK, false));
    assert(!file_error_CanReopen(ERROR_ACCESS_DENIED, true));
    assert(!file_error_CanReopen(ERROR_INVALID_NAME, true));
    assert(!file_error_CanReopen(ERROR_OPERATION_ABORTED, true));
    assert(!file_error_CanReopen(ERROR_SUCCESS, true));
    assert(file_error_IsFileLost(ERROR_BAD_NETPATH, true));
    assert(file_error_IsFileLost(ERROR_NETWORK_ACCESS_DENIED, true));
    assert(file_error_IsFileLost(ERROR_NOT_READY, false));
    assert(!file_error_IsFileLost(ERROR_CRC, false));
    assert(!file_error_IsFileLost(ERROR_CRC, true));
    assert(!file_error_IsFileLost(ERROR_LOCK_VIOLATION, true));
    assert(!file_error_IsFileLost(ERROR_ACCESS_DENIED, false));

    int out = open("native", O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0600);
    assert(out >= 0 && write(out, "abcd", 4) == 4);
    // A real, non-readable disk handle must report the native failure,
    // regardless of the thread's previous error value.
    char bytes[8];
    file_read_error_t error;
    SetLastError(ERROR_NOT_READY);
    assert(file_read_Windows(out, bytes, sizeof(bytes), &error) == -1);
    assert(error == ERROR_ACCESS_DENIED && !file_error_CanRetry(error, false));
    close(out);

    int in = open("native", O_RDONLY | O_BINARY);
    assert(in >= 0 && file_identity_Get(in, &identity));
    assert(lseek(in, 1, SEEK_SET) == 1);
    SetLastError(ERROR_NOT_READY);
    assert(file_read_Windows(in, bytes, sizeof(bytes), &error) == 3);
    assert(!memcmp(bytes, "bcd", 3) && error == ERROR_SUCCESS);
    assert(lseek(in, 0, SEEK_CUR) == 4);
    assert(file_read_Windows(in, bytes, sizeof(bytes), &error) == 0);
    assert(!file_error_CanRetry(error, false));
    close(in);

    out = open("native", O_WRONLY | O_APPEND | O_BINARY);
    assert(out >= 0 && write(out, "e", 1) == 1);
    close(out);
    in = open("native", O_RDONLY | O_BINARY);
    assert(in >= 0 && !file_identity_Matches(&identity, in));
    close(in);
#else
    assert(file_error_CanRetry(EIO, false));
    assert(!file_error_CanRetry(EINTR, false));
    assert(!file_error_CanRetry(EACCES, false));
    assert(!file_error_CanRetry(EBADF, false));
#endif
    return 0;
}
