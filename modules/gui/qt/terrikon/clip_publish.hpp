/*****************************************************************************
 * clip_publish.hpp: publish a finished clip without replacing a file
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifndef TERRIKON_CLIP_PUBLISH_HPP
#define TERRIKON_CLIP_PUBLISH_HPP

#include <filesystem>
#include <system_error>
#include <cerrno>
#include <QTemporaryDir>
#include <QThread>
#include <memory>

#ifdef _WIN32
# include <windows.h>
#elif defined(__linux__)
# include <fcntl.h>
# include <linux/fs.h>
# include <sys/syscall.h>
# include <unistd.h>
#endif

namespace terrikon {

enum class ClipPublish { Published, Occupied, Failed };

#ifndef _WIN32
namespace detail {

// Keep the two primitives separate from policy, including the distinction
// between unsupported flags and a genuine collision or publication error.
inline std::error_code renameNoReplace(const std::filesystem::path &part,
                                      const std::filesystem::path &output)
{
#if defined(__linux__) && defined(SYS_renameat2) && defined(RENAME_NOREPLACE)
    if (syscall(SYS_renameat2, AT_FDCWD, part.c_str(), AT_FDCWD, output.c_str(),
                RENAME_NOREPLACE) == 0)
        return {};
    return {errno, std::generic_category()};
#else
    (void)part;
    (void)output;
    return std::make_error_code(std::errc::function_not_supported);
#endif
}

inline std::error_code linkNoReplace(const std::filesystem::path &part,
                                    const std::filesystem::path &output)
{
    std::error_code error;
    std::filesystem::create_hard_link(part, output, error);
    return error;
}

template<class Rename, class Link>
ClipPublish publishPosix(const std::filesystem::path &part,
                         const std::filesystem::path &output,
                         Rename rename, Link link)
{
    auto error = rename(part, output);
    if (error == std::errc::function_not_supported ||
        error == std::errc::operation_not_supported ||
        error == std::errc::invalid_argument)
    {
        // Linux reports EINVAL when the filesystem does not support the
        // rename flag. A hard link is still atomic and cannot replace a file.
        error = link(part, output);
    }
    if (!error)
        return ClipPublish::Published;
    return error == std::errc::file_exists ? ClipPublish::Occupied : ClipPublish::Failed;
}
}
#endif

// The process supervisor may exit before Windows completes termination
// of the FFmpeg child and releases its output handle. Retain the original
// owned directory through a short bounded cleanup retry (not a directory
// scan). Publication failures that preserve the finished clip opt out.
template<class Remove, class Wait>
void removeClipStage(QTemporaryDir &stage, Remove remove, Wait wait)
{
    if (!stage.isValid() || !stage.autoRemove())
        return;
    for (unsigned delay = 1; ; delay *= 2)
    {
        if (remove(stage))
        {
            stage.setAutoRemove(false);
            return;
        }
        if (delay > 64)
            return;
        wait(delay);
    }
}

inline std::shared_ptr<QTemporaryDir> makeClipStage(const QString &pattern)
{
    return {new QTemporaryDir(pattern), [](QTemporaryDir *stage) {
        removeClipStage(*stage, [](QTemporaryDir &dir) { return dir.remove(); },
                        [](unsigned delay) { QThread::msleep(delay); });
        delete stage;
    }};
}

// Called only after encoding succeeded and atomic publication failed.
inline void preserveFinishedClip(QTemporaryDir &staging)
{
    staging.setAutoRemove(false);
}

/* Both paths are on the destination volume. Do not use QFile::rename:
 * its copy fallback can publish an incomplete clip, and checking whether
 * the target exists before a normal POSIX rename is a race. */
inline ClipPublish publishNewClip(const std::filesystem::path &part,
                                  const std::filesystem::path &output)
{
#ifdef _WIN32
    if (MoveFileExW(part.c_str(), output.c_str(), 0))
        return ClipPublish::Published;
    const DWORD error = GetLastError();
    return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS
        ? ClipPublish::Occupied : ClipPublish::Failed;
#else
    return detail::publishPosix(part, output, detail::renameNoReplace,
                                detail::linkNoReplace);
#endif
}

}
#endif
