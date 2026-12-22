/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_FILE_RECOVERY_H
#define TERRIKON_FILE_RECOVERY_H

#include <vlc_common.h>
#include <sys/stat.h>

#ifdef _WIN32
# include <io.h>
# include <windows.h>
#endif

struct file_identity
{
    uint64_t volume;
    uint64_t index;
};

static inline bool file_identity_Get(int fd, struct file_identity *identity)
{
#ifdef _WIN32
    HANDLE handle = (HANDLE)_get_osfhandle(fd);
    BY_HANDLE_FILE_INFORMATION info;
    if (handle == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return false;
    identity->volume = info.dwVolumeSerialNumber;
    identity->index = ((uint64_t)info.nFileIndexHigh << 32) | info.nFileIndexLow;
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
        && expected->volume == recovered.volume && expected->index == recovered.index;
}

static inline bool file_error_CanRetry(int error)
{
    switch (error)
    {
        case EIO:
        case ENODEV:
#ifdef ESTALE
        case ESTALE:
#endif
        case ETIMEDOUT:
            return true;
        default:
            return false;
    }
}

#endif
