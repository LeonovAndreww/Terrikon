/*****************************************************************************
 * file.c: file input (file: access plug-in)
 *****************************************************************************
 * Copyright (C) 2001-2006 VLC authors and VideoLAN
 * Copyright © 2006-2007 Rémi Denis-Courmont
 *
 * Authors: Christophe Massiot <massiot@via.ecp.fr>
 *          Rémi Denis-Courmont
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

#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#ifdef HAVE_FSTATVFS
#   include <sys/statvfs.h>
#   if defined (HAVE_SYS_MOUNT_H)
#      include <sys/param.h>
#      include <sys/mount.h>
#   endif
#endif
#ifdef HAVE_LINUX_MAGIC_H
#   include <sys/vfs.h>
#   include <linux/magic.h>
#endif

#if defined( _WIN32 )
#   include <io.h>
#   include <ctype.h>
#else
#   include <unistd.h>
#endif

#include <vlc_common.h>
#include "fs.h"
#include <vlc_access.h>
#include <vlc_interrupt.h>
#include "file_recovery.h"
#include <vlc_dialog.h>
#ifdef _WIN32
# include <vlc_charset.h>
#endif
#include <vlc_fs.h>
#include <vlc_url.h>

typedef struct
{
    int fd;
    struct file_identity identity;
    bool can_recover;
    bool terminal_read_error;
#ifdef _WIN32
    bool is_remote;
    bool is_named_playback_file;
    int64_t read_offset; /* -1 if the current position is not known */
#else
    off_t failed_offset; /* where waiting for the drive did not help */
#endif

    bool b_pace_control;
} access_sys_t;

#if !defined (_WIN32) && !defined (__OS2__)
static bool IsRemote (int fd)
{
#if defined(__APPLE__)
    /* This has to preceed the general fstatvfs implmentation below,
     * as even though Darwin has fstatvfs, it does not expose the
     * MNT_LOCAL in the statvfs.f_flag field.
     */
    struct statfs sfs;

    if (fstatfs (fd, &sfs))
        return false;

    return !((sfs.f_flags & MNT_LOCAL) == MNT_LOCAL);

#elif defined (HAVE_FSTATVFS) && defined (MNT_LOCAL)
    struct statvfs stf;

    if (fstatvfs (fd, &stf))
        return false;
    /* fstatvfs() is in POSIX, but MNT_LOCAL is not */
    return !(stf.f_flag & MNT_LOCAL);

#elif defined (HAVE_LINUX_MAGIC_H)
    struct statfs stf;

    if (fstatfs (fd, &stf))
        return false;

    switch ((unsigned long)stf.f_type)
    {
        case AFS_SUPER_MAGIC:
        case CODA_SUPER_MAGIC:
        case NCP_SUPER_MAGIC:
        case NFS_SUPER_MAGIC:
        case SMB_SUPER_MAGIC:
        case 0xFF534D42 /*CIFS_MAGIC_NUMBER*/:
            return true;
    }
    return false;

#else
    (void)fd;
    return false;

#endif
}
# define IsRemote(fd,path) IsRemote(fd)

#elif defined(_WIN32)

# include "file_network_prefetch.h"

static bool IsMappedDrive(char letter)
{
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP) || NTDDI_VERSION >= NTDDI_WIN10_RS3
    const wchar_t root[] = { (wchar_t)letter, L':', L'\\', 0 };
    return GetDriveTypeW(root) == DRIVE_REMOTE;
#else
    VLC_UNUSED(letter);
    return false;
#endif
}

#else /* __OS2__ */

static bool IsRemote (const char *path)
{
    return (! strncmp(path, "\\\\", 2));
}
# define IsRemote(fd,path) IsRemote(path)
#endif

static bool FileIsRemote(const stream_t *access)
{
    const access_sys_t *sys = access->p_sys;
#ifdef _WIN32
    return sys->is_remote;
#else
    return IsRemote(sys->fd, access->psz_filepath);
#endif
}

#ifndef HAVE_POSIX_FADVISE
# define posix_fadvise(fd, off, len, adv)
#endif

static ssize_t Read (stream_t *, void *, size_t);
static int FileSeek (stream_t *, uint64_t);
static int FileControl (stream_t *, int, va_list);

/*****************************************************************************
 * FileOpen: open the file
 *****************************************************************************/
int FileOpen( vlc_object_t *p_this )
{
    stream_t *p_access = (stream_t*)p_this;

    /* Open file */
    int fd = -1;

    if (!strcasecmp (p_access->psz_name, "fd"))
    {
        char *end;
        unsigned long oldfd = strtoul(p_access->psz_location, &end, 10);

        if (oldfd > INT_MAX)
            errno = EBADF;
        else if (*end == '\0')
            fd = vlc_dup (oldfd);
        else if (*end == '/' && end > p_access->psz_location)
        {
            char *name = vlc_uri_decode_duplicate (end - 1);
            if (name != NULL)
            {
                name[0] = '.';
                fd = vlc_openat (oldfd, name, O_RDONLY | O_NONBLOCK);
                free (name);
            }
        }
    }
    else
    {
        if (unlikely(p_access->psz_filepath == NULL))
            return VLC_EGENERIC;
        fd = vlc_open (p_access->psz_filepath, O_RDONLY | O_NONBLOCK);
    }

    if (fd == -1)
    {
        msg_Err (p_access, "cannot open file %s (%s)",
                 p_access->psz_filepath ? p_access->psz_filepath
                                        : p_access->psz_location,
                 vlc_strerror_c(errno));
        return VLC_EGENERIC;
    }

    struct stat st;
    if (fstat (fd, &st))
    {
        msg_Err (p_access, "read error: %s", vlc_strerror_c(errno));
        goto error;
    }

#if O_NONBLOCK
    /* Force blocking mode back */
    fcntl (fd, F_SETFL, fcntl (fd, F_GETFL) & ~O_NONBLOCK);
#endif

    /* Directories can be opened and read from, but only readdir() knows
     * how to parse the data. The directory plugin will do it. */
    if (S_ISDIR (st.st_mode))
    {
#ifdef HAVE_FDOPENDIR
        DIR *p_dir = fdopendir(fd);
        if (!p_dir) {
            msg_Err (p_access, "fdopendir error: %s", vlc_strerror_c(errno));
            goto error;
        }
        return DirInit (p_access, p_dir);
#else
        msg_Dbg (p_access, "ignoring directory");
        goto error;
#endif
    }

    access_sys_t *p_sys = vlc_obj_malloc(p_this, sizeof (*p_sys));
    if (unlikely(p_sys == NULL))
        goto error;
    p_access->pf_read = Read;
    p_access->pf_block = NULL;
    p_access->pf_control = FileControl;
    p_access->p_sys = p_sys;
    p_sys->terminal_read_error = false;
#ifndef _WIN32
    p_sys->failed_offset = -1;
#endif
    p_sys->fd = fd;
    // Only reopen a named regular file used for playback, not an fd or a
    // media-library probe. Keep its identity before a drive can disappear.
    const bool named_playback_file = S_ISREG(st.st_mode) && !p_access->b_preparsing
        && p_access->psz_filepath != NULL && !strcasecmp(p_access->psz_name, "file");
    p_sys->can_recover = named_playback_file && file_identity_Get(fd, &p_sys->identity);
#ifdef _WIN32
    p_sys->is_named_playback_file = named_playback_file;
    p_sys->read_offset = named_playback_file ? 0 : -1;
    p_sys->is_remote = false;
#endif

    if (S_ISREG (st.st_mode) || S_ISBLK (st.st_mode))
    {
        p_access->pf_seek = FileSeek;
        p_sys->b_pace_control = true;
#ifdef _WIN32
        // An fd may have a synthetic path. It is not evidence of a share.
        p_sys->is_remote = strcasecmp(p_access->psz_name, "fd") != 0
            && terrikon_IsWindowsNetworkPath(p_access->psz_filepath, IsMappedDrive);
        if (strcasecmp(p_access->psz_name, "file") == 0)
            terrikon_SetNetworkFileBuffer(p_access, p_sys->is_remote);
#endif

        /* Demuxers will need the beginning of the file for probing. */
        posix_fadvise (fd, 0, 4096, POSIX_FADV_WILLNEED);
        /* In most cases, we only read the file once. */
        posix_fadvise (fd, 0, 0, POSIX_FADV_NOREUSE);
#ifdef F_NOCACHE
        fcntl (fd, F_NOCACHE, 0);
#endif
#ifdef F_RDAHEAD
        if (FileIsRemote(p_access))
            fcntl (fd, F_RDAHEAD, 0);
        else
            fcntl (fd, F_RDAHEAD, 1);
#endif
    }
    else
    {
        p_access->pf_seek = NULL;
        p_sys->b_pace_control = strcasecmp (p_access->psz_name, "stream");
    }

    return VLC_SUCCESS;

error:
    vlc_close (fd);
    return VLC_EGENERIC;
}

/*****************************************************************************
 * FileClose: close the target
 *****************************************************************************/
void FileClose (vlc_object_t * p_this)
{
    stream_t     *p_access = (stream_t*)p_this;

    if (p_access->pf_read == NULL)
    {
        DirClose (p_this);
        return;
    }

    access_sys_t *p_sys = p_access->p_sys;

    if (p_sys->fd != -1)
        vlc_close (p_sys->fd);
}


static ssize_t ReadOnce(const access_sys_t *sys, int fd, void *buffer,
                        size_t count, file_read_error_t *error)
{
    *error = 0;
#ifdef _WIN32
    if (sys->is_named_playback_file)
        return file_read_Windows(fd, buffer, count, error);
#else
    VLC_UNUSED(sys);
#endif
    ssize_t val = vlc_read_i11e(fd, buffer, count);
#ifndef _WIN32
    if (val < 0)
        *error = errno;
#endif
    return val;
}

static ssize_t Read (stream_t *p_access, void *p_buffer, size_t i_len)
{
    access_sys_t *p_sys = p_access->p_sys;
    if (p_sys->terminal_read_error || p_sys->fd == -1)
        return 0;
    int fd = p_sys->fd;

    /* where the read starts, to go on from there with the file opened again */
#ifdef _WIN32
    // A disconnected drive may make even a position query fail. We own
    // this synchronous handle and every successful read and seek below.
    const int64_t pos = p_sys->read_offset;
#else
    const off_t pos = p_sys->can_recover ? lseek(fd, 0, SEEK_CUR) : -1;
    bool missing = false; /* the file could not be opened again or not at pos */
#endif
    bool cancelled = false;
    file_read_error_t read_error;
    bool remote = false;
#ifdef _WIN32
    remote = p_sys->is_remote;
#endif
    ssize_t val = ReadOnce(p_sys, fd, p_buffer, i_len, &read_error);
    if (val < 0)
    {
        switch (errno)
        {
            case EINTR:
            case EAGAIN:
                return -1;
        }

        const int error = errno;
#ifdef _WIN32
        if (read_error != ERROR_SUCCESS)
            msg_Err(p_access, "read error: %s (Windows error %lu)",
                    vlc_strerror_c(error), (unsigned long)read_error);
        else
#endif
            msg_Err(p_access, "read error: %s", vlc_strerror_c(error));

        /* Allow a sleeping or temporarily disconnected drive to return.
         * Retry only transient errors and only while the same file returns.
         * The deadline limits retries, not time the OS spends in one call. */
        bool can_retry = p_sys->can_recover && pos != -1
                      && file_error_CanRetry(read_error, remote);
#ifndef _WIN32
        /* Demuxers read a bad sector several times: wait for it only once. */
        can_retry = can_retry && pos != p_sys->failed_offset;
#endif
        if (can_retry)
        {
            vlc_dialog_id *waiting = NULL;
            bool requested_dialog = false, interrupted = false;
            const vlc_tick_t begin = vlc_tick_now();
#ifdef _WIN32
            const vlc_tick_t deadline = begin + VLC_TICK_FROM_SEC(60);
            const vlc_tick_t interval = VLC_TICK_FROM_MS(1500);
            vlc_tick_t next_attempt = begin + interval;
            unsigned attempt = 0;
            // A dead handle can prevent Windows from re-enumerating a SATA
            // volume. Identity and exact read offset are already saved.
            // Detach ownership before closing; only a verified reopen can
            // install a new descriptor.
            p_sys->fd = -1;
            if (vlc_close(fd) == 0)
                msg_Dbg(p_access, "Released failed file handle before recovery");
            else
                msg_Warn(p_access, "Failed to close the disconnected file handle");
#else
            const vlc_tick_t deadline = begin + VLC_TICK_FROM_SEC(10);
#endif
            while (!vlc_killed())
            {
                const vlc_tick_t now = vlc_tick_now();
                if (now >= deadline)
                    break;
                if (!requested_dialog && now - begin >= VLC_TICK_FROM_SEC(1))
                {
                    requested_dialog = true;
                    waiting = vlc_dialog_display_progress(p_access, true, 0.f,
                        _("Cancel"), _("The drive does not answer"),
                        _("Reading the file again as soon as the drive answers..."));
                }
                if (waiting != NULL && vlc_dialog_is_cancelled(p_access, waiting))
                    break;
#ifdef _WIN32
                // Poll cancellation independently of the slower open cadence.
                const vlc_tick_t wake = __MIN(deadline, next_attempt);
                const vlc_tick_t delay = __MAX(0, __MIN(wake - now, VLC_TICK_FROM_MS(250)));
#else
                const vlc_tick_t delay = __MIN(deadline - now, VLC_TICK_FROM_MS(500));
#endif
                if (delay && vlc_msleep_i11e(delay))
                {
                    interrupted = true;
                    break;
                }
                if (vlc_tick_now() >= deadline || vlc_killed() ||
                    (waiting != NULL && vlc_dialog_is_cancelled(p_access, waiting)))
                    break;

#ifdef _WIN32
                const vlc_tick_t attempt_now = vlc_tick_now();
                if (attempt_now < next_attempt)
                    continue;
                next_attempt = attempt_now + interval;
                SetLastError(ERROR_SUCCESS);
#endif
                int nfd = vlc_open(p_access->psz_filepath, O_RDONLY | O_NONBLOCK);
#ifdef _WIN32
                DWORD open_error = nfd < 0 ? GetLastError() : ERROR_SUCCESS;
                msg_Dbg(p_access, "file recovery attempt %u: open Windows error %lu",
                        ++attempt, (unsigned long)open_error);
#endif
#ifndef _WIN32
                missing = nfd == -1;
#endif
                if (nfd == -1)
                {
#ifdef _WIN32
                    if (open_error == ERROR_OPERATION_ABORTED)
#else
                    if (errno == EINTR)
#endif
                    {
                        interrupted = true;
                        break;
                    }
#ifdef _WIN32
                    if (!file_error_CanReopen(open_error, remote))
                        break;
                    next_attempt = vlc_tick_now() + interval;
#endif
                    continue;
                }
                if (vlc_tick_now() >= deadline || vlc_killed() ||
                    (waiting != NULL && vlc_dialog_is_cancelled(p_access, waiting)))
                {
                    vlc_close(nfd);
                    break;
                }
                if (!file_identity_Matches(&p_sys->identity, nfd))
                {
                    vlc_close(nfd);
#ifndef _WIN32
                    missing = true;
#endif
                    msg_Warn(p_access, "The reopened file could not be identified as the same file");
                    break;
                }
#ifdef _WIN32
                if (_lseeki64(nfd, pos, SEEK_SET) != pos)
#else
                if (lseek(nfd, pos, SEEK_SET) != pos)
#endif
                {
#ifdef _WIN32
                    read_error = GetLastError();
#else
                    read_error = errno;
                    missing = true;
#endif
                    vlc_close(nfd);
                    /* The drive can go away again after the opening */
                    if (!file_error_CanRetry(read_error, remote))
                        break;
#ifdef _WIN32
                    next_attempt = vlc_tick_now() + interval;
#endif
                    continue;
                }
                if (vlc_tick_now() >= deadline || vlc_killed() ||
                    (waiting != NULL && vlc_dialog_is_cancelled(p_access, waiting)))
                {
                    vlc_close(nfd);
                    break;
                }
                val = ReadOnce(p_sys, nfd, p_buffer, i_len, &read_error);
                const int read_errno = errno;
#ifdef _WIN32
                msg_Dbg(p_access, "file recovery attempt %u: read Windows error %lu",
                        attempt, (unsigned long)read_error);
#endif
#ifdef _WIN32
                const bool verified_eof = val == 0 && (uint64_t)pos == p_sys->identity.size;
#else
                const bool verified_eof = false;
#endif
                if (val < 0 || (val == 0 && !verified_eof))
                {
                    const bool retry = val < 0 && file_error_CanRetry(read_error, remote);
                    interrupted = val < 0 && read_errno == EINTR;
                    vlc_close(nfd);
                    if (retry)
                    {
#ifdef _WIN32
                        next_attempt = vlc_tick_now() + interval;
#endif
                        continue;
                    }
                    break;
                }
                if (vlc_tick_now() >= deadline || vlc_killed() ||
                    (waiting != NULL && vlc_dialog_is_cancelled(p_access, waiting)))
                {
                    vlc_close(nfd);
                    break;
                }
                if (verified_eof)
                    msg_Dbg(p_access, "Recovered file is at its verified end");
                else
                    msg_Info(p_access, "Reading resumed on the same file");
                if (waiting != NULL)
                    vlc_dialog_release(p_access, waiting);
#ifndef _WIN32
                vlc_close(p_sys->fd);
#endif
                p_sys->fd = nfd;
#ifdef _WIN32
                p_sys->read_offset = file_read_AdvanceOffset(pos, val);
#endif
                return val;
            }
            if (waiting != NULL)
            {
                cancelled = vlc_dialog_is_cancelled(p_access, waiting);
                vlc_dialog_release(p_access, waiting);
            }
#ifdef _WIN32
            // There is no descriptor to retry after an interrupt. A killed
            // input is already stopping; otherwise report a read failure
            // below rather than silently returning normal EOF.
            if (vlc_killed())
#else
            if (interrupted || vlc_killed())
#endif
            {
                errno = EINTR;
                return -1;
            }
#ifdef _WIN32
            if (interrupted)
                msg_Dbg(p_access, "File recovery interrupted after releasing handle");
#else
            p_sys->failed_offset = pos;
#endif
        }
        /* Only when the drive or share is gone: a bad sector or a locked range leaves
         * the handle valid, and the demuxer can go on with the rest. */
#ifdef _WIN32
        const bool lost = p_sys->is_named_playback_file
            && (p_sys->fd == -1 || file_error_IsFileLost(read_error, remote));
#else
        const bool lost = p_sys->can_recover
            && (missing || file_error_IsFileLost(read_error, remote));
#endif
        if (lost && !vlc_killed())
        {
            if (!p_sys->can_recover || pos == -1)
                msg_Warn(p_access, "File recovery unavailable: unknown file identity or position");
            msg_Err(p_access, "File reading could not continue");
            // pf_read must still return zero for a fatal error. Returning
            // -1 here would let callers retry forever as if not ready yet.
            p_sys->terminal_read_error = true;
            if (vlc_access_ReportFatalRead(p_access) && !cancelled)
                vlc_dialog_display_error(p_access, _("Error"), "%s",
                                         _("File reading failed"));
        }
        val = 0;
    }
#ifdef _WIN32
    if (p_sys->is_named_playback_file && val > 0)
        p_sys->read_offset = file_read_AdvanceOffset(pos, val);
#endif
    return val;
}

/*****************************************************************************
 * Seek: seek to a specific location in a file
 *****************************************************************************/
static int FileSeek (stream_t *p_access, uint64_t i_pos)
{
    access_sys_t *sys = p_access->p_sys;

    if (sys->terminal_read_error || sys->fd == -1)
        return VLC_EGENERIC;
#ifdef _WIN32
    if (i_pos > INT64_MAX)
        return VLC_EGENERIC;
    const int64_t offset = _lseeki64(sys->fd, i_pos, SEEK_SET);
    if (offset == -1)
        return VLC_EGENERIC;
    if (sys->is_named_playback_file)
        sys->read_offset = offset;
#else
    if (lseek(sys->fd, i_pos, SEEK_SET) == (off_t)-1)
        return VLC_EGENERIC;
#endif
    return VLC_SUCCESS;
}

/*****************************************************************************
 * Control:
 *****************************************************************************/
static int FileControl( stream_t *p_access, int i_query, va_list args )
{
    access_sys_t *p_sys = p_access->p_sys;
    bool    *pb_bool;
    vlc_tick_t *pi_64;

    switch( i_query )
    {
        case STREAM_CAN_SEEK:
            pb_bool = va_arg( args, bool * );
            *pb_bool = (p_access->pf_seek != NULL);
            break;

        case STREAM_CAN_FASTSEEK:
            pb_bool = va_arg( args, bool * );
            /* Terrikon: not on a network drive, so that reading ahead of it
             * (the prefetch filter) may be used */
            *pb_bool = p_access->pf_seek != NULL && !FileIsRemote(p_access);
            break;

        case STREAM_CAN_PAUSE:
        case STREAM_CAN_CONTROL_PACE:
            pb_bool = va_arg( args, bool * );
            *pb_bool = p_sys->b_pace_control;
            break;

        case STREAM_CAN_DOWNLOAD:
            pb_bool = va_arg( args, bool * );
            *pb_bool = true;
            break;

        case STREAM_GET_SIZE:
        case STREAM_GET_MTIME:
        {
            if (p_sys->terminal_read_error || p_sys->fd == -1)
                return VLC_EGENERIC;
            struct stat st;

            if (fstat (p_sys->fd, &st) || !S_ISREG(st.st_mode))
                return VLC_EGENERIC;
            const uint64_t stat =
                (i_query == STREAM_GET_SIZE) ? st.st_size : st.st_mtime;
            *va_arg( args, uint64_t * ) = stat;
            break;
        }

        case STREAM_GET_PTS_DELAY:
            pi_64 = va_arg( args, vlc_tick_t * );
            if (FileIsRemote(p_access))
                *pi_64 = VLC_TICK_FROM_MS(
                        var_InheritInteger (p_access, "network-caching") );
            else
                *pi_64 = VLC_TICK_FROM_MS(
                        var_InheritInteger (p_access, "file-caching") );
            break;

        case STREAM_SET_PAUSE_STATE:
            /* Nothing to do */
            break;

        default:
            return VLC_EGENERIC;

    }
    return VLC_SUCCESS;
}
