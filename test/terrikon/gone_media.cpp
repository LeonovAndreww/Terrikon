/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../modules/misc/medialibrary/gone_media.h"

#undef NDEBUG
#include <cassert>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

static void touch(const fs::path &file)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "x";
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const fs::path home = fs::absolute(argv[1]);
    touch(home / "Videos" / "kept.mkv");
    touch(home / "other disk" / "kept.mkv");
    fs::create_directories(home / "unmounted");

#ifdef _WIN32
    const wchar_t drive = home.native()[0];
    const auto gone = [&](const fs::path &file) {
        fs::path native = file;
        return terrikon::isFileGone(native.make_preferred().native(), drive);
    };
    // The same missing file, when the system is on another drive
    fs::path away = home / "Videos" / "deleted.mkv";
    assert(!terrikon::isFileGone(away.make_preferred().native(), drive == L'Q' ? L'R' : L'Q'));
    assert(!terrikon::isFileGone(L"\\\\server\\share\\film.mkv", drive));
    assert(!terrikon::isFileGone(L"C:", L'C'));
#else
    const std::string table = home / "mounts";
    // Two disks: the home folder is on the first. A space is written as \040.
    std::ofstream(table) << "/dev/a / ext4 rw 0 0\n"
                         << "/dev/b " << home.string() << "/other\\040disk ext4 rw 0 0\n"
                         << "srv:/x " << home.string() << "/nas nfs rw 0 0\n";
    const auto gone = [&](const fs::path &file) {
        return terrikon::isFileGone(file, home, table.c_str());
    };
    fs::create_directory_symlink(home / "Videos", home / "link");
    assert(!gone(home / "link" / "deleted.mkv"));
    // Another disk is mounted there now
    assert(!gone(home / "other disk" / "film.mkv"));
    assert(!gone(home / "nas" / "film.mkv"));
    // Not in the home folder, although its folder is there
    assert(!gone("/usr/film.mkv"));
    assert(!gone(home / "Videos" / ".." / ".." / "film.mkv"));
    // Without the table nothing is certain
    assert(!terrikon::isFileGone(home / "Videos" / "deleted.mkv", home, "/nonexistent"));
#endif

    assert(gone(home / "Videos" / "deleted.mkv"));
    assert(!gone(home / "Videos" / "kept.mkv"));
    assert(!gone(home / "unmounted" / "film.mkv"));
    assert(!gone(home / "no such folder" / "film.mkv"));
}
