/*****************************************************************************
 * gone_media.h: tells a deleted file from one whose drive is away
 *****************************************************************************
 * Copyright (C) 2026 the Terrikon authors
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

#ifndef TERRIKON_GONE_MEDIA_H
#define TERRIKON_GONE_MEDIA_H

#include <string>

#ifdef _WIN32
# include <windows.h>
#else
# include <cerrno>
# include <cstdio>
# include <cstdlib>
# include <dirent.h>
# include <sys/stat.h>
# ifdef __linux__
#  include <mntent.h>
# endif
#endif

/* A missing file says nothing about its history: another stick may have got
 * the same drive letter, or a disk may not be mounted on its folder. These
 * accept only files of the volume that cannot be away while the player runs:
 * the one of the system on Windows, the one of the home folder on Linux. The
 * folder of the file must be reached without a link or another volume, and
 * still hold something, as the folder of an unmounted disk is empty. Nothing
 * else is even looked at: a dead share would not answer. */
namespace terrikon {

#ifdef _WIN32

inline bool isFileGone( const std::wstring& path, wchar_t systemDrive )
{
    if ( path.size() < 4 || path[1] != L':' || path[2] != L'\\'
      || CompareStringOrdinal( &path[0], 1, &systemDrive, 1, TRUE ) != CSTR_EQUAL )
        return false;

    const auto name = path.rfind( L'\\' ) + 1;
    for ( auto end = path.find( L'\\', 3 ); end != std::wstring::npos;
          end = path.find( L'\\', end + 1 ) )
    {
        const DWORD folder = GetFileAttributesW( path.substr( 0, end ).c_str() );
        if ( folder == INVALID_FILE_ATTRIBUTES
          || ( folder & FILE_ATTRIBUTE_REPARSE_POINT ) )
            return false;
    }

    if ( GetFileAttributesW( path.c_str() ) != INVALID_FILE_ATTRIBUTES
      || GetLastError() != ERROR_FILE_NOT_FOUND )
        return false;

    WIN32_FIND_DATAW entry;
    HANDLE find = FindFirstFileW( ( path.substr( 0, name ) + L"*" ).c_str(), &entry );
    if ( find == INVALID_HANDLE_VALUE )
        return false;
    bool empty = true;
    do
        empty = !wcscmp( entry.cFileName, L"." ) || !wcscmp( entry.cFileName, L".." );
    while ( empty && FindNextFileW( find, &entry ) );
    FindClose( find );
    return !empty;
}

#else

/* The folder on which the volume of path is mounted, without touching it */
inline std::string mountPoint( const std::string& path, const char* mounts )
{
    std::string best;
#ifdef __linux__
    FILE* table = setmntent( mounts, "r" );
    if ( table == nullptr )
        return best;
    struct mntent entry;
    char buffer[4096];
    while ( getmntent_r( table, &entry, buffer, sizeof( buffer ) ) != nullptr )
    {
        std::string folder = entry.mnt_dir;
        const bool root = folder == "/";
        if ( folder.size() >= best.size()
          && ( root || path == folder
            || path.compare( 0, folder.size() + 1, folder + "/" ) == 0 ) )
            best = std::move( folder );
    }
    endmntent( table );
#else
    (void) path; (void) mounts;
#endif
    return best;
}

inline bool isFileGone( const std::string& path, const std::string& home,
                        const char* mounts = "/proc/self/mounts" )
{
    if ( home.size() < 2 || path.compare( 0, home.size() + 1, home + "/" ) != 0
      || ( path + "/" ).find( "/../" ) != std::string::npos )
        return false;

    /* The table knows only real paths */
    char* resolved = realpath( home.c_str(), nullptr );
    if ( resolved == nullptr )
        return false;
    const std::string base = resolved;
    free( resolved );
    const std::string real = base + path.substr( home.size() );

    const std::string mount = mountPoint( base, mounts );
    if ( mount.empty() || mountPoint( real, mounts ) != mount )
        return false;

    struct stat st;
    for ( auto end = real.find( '/', base.size() + 1 ); end != std::string::npos;
          end = real.find( '/', end + 1 ) )
        if ( lstat( real.substr( 0, end ).c_str(), &st ) != 0 || !S_ISDIR( st.st_mode ) )
            return false;

    if ( lstat( real.c_str(), &st ) == 0 || errno != ENOENT )
        return false;

    DIR* folder = opendir( real.substr( 0, real.rfind( '/' ) ).c_str() );
    if ( folder == nullptr )
        return false;
    bool empty = true;
    while ( const struct dirent* entry = readdir( folder ) )
    {
        const std::string name = entry->d_name;
        if ( name != "." && name != ".." )
        {
            empty = false;
            break;
        }
    }
    closedir( folder );
    return !empty;
}

#endif

}

#endif
