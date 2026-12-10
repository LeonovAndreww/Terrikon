// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_LIBRARY_APPEND_HPP
#define TERRIKON_LIBRARY_APPEND_HPP

#include <atomic>

namespace terrikon {

// A library selection is already an explicit queue; do not add its siblings
// as we do when opening an individual file from Explorer.
class LibraryAppend
{
public:
    LibraryAppend() { ++s_count; }
    ~LibraryAppend() { --s_count; }
    LibraryAppend(const LibraryAppend &) = delete;
    LibraryAppend &operator=(const LibraryAppend &) = delete;

    static bool active() { return s_count.load() > 0; }

private:
    inline static std::atomic<int> s_count{0};
};

} // namespace terrikon

#endif
