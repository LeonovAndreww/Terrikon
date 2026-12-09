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

#ifdef _WIN32
# include <windows.h>
#endif

namespace terrikon {

enum class ClipPublish { Published, Occupied, Failed };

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
    std::error_code error;
    std::filesystem::create_hard_link(part, output, error);
    if (!error)
        return ClipPublish::Published; /* private staging owner removes the old name */
    return error == std::errc::file_exists ? ClipPublish::Occupied : ClipPublish::Failed;
#endif
}

}
#endif
