/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_FILE_RECOVERY_H
#define TERRIKON_FILE_RECOVERY_H

#include <vlc_common.h>
#include <sys/stat.h>
#include <limits.h>

#ifdef _WIN32
# include <io.h>
# include <windows.h>
#endif

struct file_identity
{
    uint64_t volume;
    uint64_t index;
#ifdef _WIN32
    uint64_t size, created, written;
#endif
};

static inline bool file_identity_Get(int fd, struct file_identity *identity)
{
#ifdef _WIN32
    HANDLE handle = (HANDLE)_get_osfhandle(fd);
    BY_HANDLE_FILE_INFORMATION info;
    if (handle == INVALID_HANDLE_VALUE || GetFileType(handle) != FILE_TYPE_DISK
     || !GetFileInformationByHandle(handle, &info)
     || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return false;
# if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    /* The legacy ID is documented as non-unique on ReFS. Without a
     * verified 128-bit ID, do not enable recovery there. */
    wchar_t filesystem[16];
    if (GetVolumeInformationByHandleW(handle, NULL, 0, NULL, NULL, NULL,
                                      filesystem, ARRAY_SIZE(filesystem))
     && !_wcsicmp(filesystem, L"ReFS"))
        return false;
# endif
    identity->volume = info.dwVolumeSerialNumber;
    identity->index = ((uint64_t)info.nFileIndexHigh << 32) | info.nFileIndexLow;
    identity->size = ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    identity->created = ((uint64_t)info.ftCreationTime.dwHighDateTime << 32) | info.ftCreationTime.dwLowDateTime;
    identity->written = ((uint64_t)info.ftLastWriteTime.dwHighDateTime << 32) | info.ftLastWriteTime.dwLowDateTime;
    // A network provider can return partial information even on success.
    if (!identity->volume || !identity->created || !identity->written)
        return false;
#else
    struct stat info;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode))
        return false;
    identity->volume = info.st_dev;
    identity->index = info.st_ino;
#endif
    return identity->index != 0;
}

static inline bool file_identity_Matches(const struct file_identity *expected, int fd)
{
    struct file_identity recovered;
    return file_identity_Get(fd, &recovered)
        && expected->volume == recovered.volume && expected->index == recovered.index
#ifdef _WIN32
        // IDs may be reused after disconnect. FAT/exFAT IDs need not be
        // stable; SMB servers may expose partial or changed metadata.
        // Equality is best effort, not a content check.
        // A dead Windows handle must be released before the device can
        // return; matching the saved metadata remains mandatory.
        && expected->size == recovered.size
        && expected->created == recovered.created
        && expected->written == recovered.written
#endif
        ;
}

#ifdef _WIN32
typedef DWORD file_read_error_t;

// A named synchronous file owns its position. Track successful transfers
// even when a disconnected device no longer supports position queries.
static inline int64_t file_read_AdvanceOffset(int64_t pos, size_t transferred)
{
    if (pos < 0 || transferred > (uint64_t)(INT64_MAX - pos))
        return -1;
    return pos + (int64_t)transferred;
}


// Use the native seek on the same synchronous handle as ReadFile. The
// CRT's _lseeki64 promises errno, not the Win32 last-error value.
static inline bool file_read_SeekWindows(int fd, int64_t pos,
                                         file_read_error_t *error)
{
    HANDLE handle = (HANDLE)_get_osfhandle(fd);
    if (handle == INVALID_HANDLE_VALUE)
    {
        *error = ERROR_INVALID_HANDLE;
        return false;
    }

    LARGE_INTEGER distance, actual;
    distance.QuadPart = pos;
    if (!SetFilePointerEx(handle, distance, &actual, FILE_BEGIN))
    {
        *error = GetLastError();
        return false;
    }
    *error = actual.QuadPart == pos ? ERROR_SUCCESS : ERROR_SEEK;
    return *error == ERROR_SUCCESS;
}

// Only for our own named, regular binary file with a synchronous handle.
// Unlike CRT errno, the native error distinguishes a disconnected drive
// from a permanent media fault. The underlying file position is unchanged
// by this wrapper beyond the transfer performed by ReadFile.
static inline ssize_t file_read_Windows(int fd, void *buffer, size_t count,
                                        file_read_error_t *error)
{
    *error = ERROR_SUCCESS;
    HANDLE handle = (HANDLE)_get_osfhandle(fd);
    if (handle == INVALID_HANDLE_VALUE)
    {
        *error = ERROR_INVALID_HANDLE;
        errno = EBADF;
        return -1;
    }

    DWORD transferred;
    if (ReadFile(handle, buffer, (DWORD)__MIN(count, (size_t)INT_MAX),
                 &transferred, NULL))
        return transferred;

    *error = GetLastError();
    if (*error == ERROR_HANDLE_EOF)
        return 0;
    errno = *error == ERROR_OPERATION_ABORTED ? EINTR : EIO;
    return -1;
}

static inline bool file_error_CanRetry(file_read_error_t error, bool remote)
{
    switch (error)
    {
        // The file was already opened and identified. A removable SATA
        // volume can vanish underneath an open handle with any of these
        // codes, including FILE_NOT_FOUND (observed on FAT32).
        case ERROR_FILE_NOT_FOUND:
        case ERROR_IO_DEVICE:
        case ERROR_NO_SUCH_DEVICE:
        case ERROR_FILE_INVALID:
        case ERROR_NO_MEDIA_IN_DRIVE:
        case ERROR_NOT_READY:
        case ERROR_DEV_NOT_EXIST:
        case ERROR_DEVICE_NOT_CONNECTED:
        case ERROR_SEM_TIMEOUT:
            return true;
        case ERROR_NETNAME_DELETED:
        case ERROR_CONNECTION_ABORTED:
        case ERROR_UNEXP_NET_ERR:
        case ERROR_BAD_NETPATH:
        case ERROR_BAD_NET_NAME:
        case ERROR_NETWORK_UNREACHABLE:
        case ERROR_HOST_UNREACHABLE:
        case ERROR_NO_NETWORK:
            return remote;
        default:
            return false;
    }
}

// These open failures are meaningful only after a confirmed transient
// read from an identified, already-open file. A returning drive or share
// may temporarily have no path. The path errors below are not retryable
// reads or ordinary opens.
static inline bool file_error_CanReopen(file_read_error_t error, bool remote)
{
    if (file_error_CanRetry(error, remote))
        return true;
    switch (error)
    {
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_DRIVE:
            return true;
        default:
            return false;
    }
}

// Whether a failed read says that the file is out of reach, and not only
// that this range of it cannot be read. A lost share has too many codes to
// list them: there only the known faults of a range are told apart.
static inline bool file_error_IsFileLost(file_read_error_t error, bool remote)
{
    switch (error)
    {
        case ERROR_CRC:
        case ERROR_SEEK:
        case ERROR_SECTOR_NOT_FOUND:
        case ERROR_READ_FAULT:
        case ERROR_LOCK_VIOLATION:
            return false;
        default:
            return remote || file_error_CanReopen(error, remote);
    }
}
#else
typedef int file_read_error_t;

static inline bool file_error_CanRetry(file_read_error_t error, bool remote)
{
    VLC_UNUSED(remote);
    switch (error)
    {
        case EIO:
        case ENODEV:
        case ENXIO:
#ifdef ESTALE
        case ESTALE:
#endif
        case ETIMEDOUT:
        case ENOTCONN:
        case ECONNRESET:
        case ECONNABORTED:
        case ENETDOWN:
        case ENETUNREACH:
        case EHOSTUNREACH:
#ifdef EHOSTDOWN
        case EHOSTDOWN:
#endif
            return true;
        default:
            return false;
    }
}

// EIO may as well be one bad sector: the demuxer can go on with the rest.
static inline bool file_error_IsFileLost(file_read_error_t error, bool remote)
{
    return error != EIO && file_error_CanRetry(error, remote);
}

#endif /* _WIN32 */

#endif
