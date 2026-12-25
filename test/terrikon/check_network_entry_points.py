#!/usr/bin/env python3
"""What the media library answers about folders on network shares: a failure is
an error with a false result, and a share out of reach still counts."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "modules/misc/medialibrary/medialibrary.cpp").read_text()
start = source.index("bool MediaLibrary::hasNetworkEntryPoints() const")
look = source[start:source.index("\n}\n", start) + 3]
start = source.rindex("        case VLC_ML_HAS_NETWORK_ENTRY_POINTS:")
answer = source[start:source.index("        case VLC_ML_ADD_FOLDER:", start)]

PREFIX = r"""
#include <cassert>
#include <cstdarg>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#define VLC_SUCCESS 0
#define VLC_EGENERIC (-1)
#define VLC_ML_HAS_NETWORK_ENTRY_POINTS 1
#define msg_Err(...) ((void)0)
namespace medialibrary::fs::errors { struct DeviceRemoved : std::runtime_error
{ DeviceRemoved() : std::runtime_error("removed") {} }; }
namespace vlc::medialibrary { struct SDFileSystemFactory
{
    bool network;
    static inline const SDFileSystemFactory* last = nullptr;
    static const SDFileSystemFactory* lastUsed() { return last; }
    static void resetLastUsed() { last = nullptr; }
    bool isNetworkFileSystem() const { return network; }
}; }
static const vlc::medialibrary::SDFileSystemFactory local{ false }, share{ true };
struct Folder
{
    std::string path; // empty: on a device that is absent
    std::optional<bool> network;
    const std::string& mrl() const
    {
        if (network.has_value())
            vlc::medialibrary::SDFileSystemFactory::last = *network ? &share : &local;
        if (path.empty())
            throw medialibrary::fs::errors::DeviceRemoved();
        return path;
    }
};
struct Query
{
    std::vector<std::shared_ptr<Folder>> list;
    bool broken = false;
    std::vector<std::shared_ptr<Folder>> all() const
    {
        if (broken)
            throw std::runtime_error("database");
        return list;
    }
};
struct Library
{
    std::shared_ptr<Query> query = std::make_shared<Query>();
    bool network = true;
    bool isDiscoverNetworkEnabled() const { return network; }
    std::shared_ptr<Query> roots(void *) const { return query; }
};
struct MediaLibrary
{
    Library library, *m_ml = &library;
    bool opens = true;
    bool Init() { return opens; }
    bool hasNetworkEntryPoints() const;
    int Control(int query, ...);
};
"""

CONTROL = r"""
int MediaLibrary::Control(int query, ...)
{
    va_list args;
    va_start(args, query);
    switch (query)
    {
%s
    }
    va_end(args);
    return VLC_SUCCESS;
}
"""

MAIN = r"""
static void check(MediaLibrary& ml, int ret, bool expected)
{
    for (bool before : { false, true })
    {
        bool res = before;
        assert(ml.Control(VLC_ML_HAS_NETWORK_ENTRY_POINTS, &res) == ret);
        assert(res == expected);
    }
}
int main()
{
    MediaLibrary ml;
    auto& list = ml.library.query->list;
    check(ml, VLC_SUCCESS, false);
    list.push_back(std::make_shared<Folder>(Folder{ "file:///C:/Films/", {} }));
    list.push_back(std::make_shared<Folder>(Folder{ "", false })); // a stick
    check(ml, VLC_SUCCESS, false);
    list.push_back(std::make_shared<Folder>(Folder{ "", true }));
    check(ml, VLC_SUCCESS, true);
    list.back() = std::make_shared<Folder>(Folder{ "", {} }); // not known
    check(ml, VLC_SUCCESS, true);
    list.back() = std::make_shared<Folder>(Folder{ "smb://nas/films/", {} });
    check(ml, VLC_SUCCESS, true);

    ml.library.query->broken = true;
    check(ml, VLC_EGENERIC, false);
    ml.library.query = nullptr;
    check(ml, VLC_EGENERIC, false);
    ml.opens = false;
    check(ml, VLC_EGENERIC, false);
}
"""

with tempfile.TemporaryDirectory() as directory:
    test = Path(directory) / "network.cpp"
    test.write_text(PREFIX + look + CONTROL % answer + MAIN)
    runner = Path(directory) / "network"
    subprocess.run(shlex.split(os.environ.get("CXX", "c++"))
                   + ["-std=c++17", "-Wall", "-Wextra", "-Werror",
                      str(test), "-o", str(runner)], check=True)
    subprocess.run([str(runner)], check=True)
