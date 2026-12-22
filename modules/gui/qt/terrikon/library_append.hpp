// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_LIBRARY_APPEND_HPP
#define TERRIKON_LIBRARY_APPEND_HPP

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

    static bool active() { return s_count != 0; }

private:
    // Playlist notifications run synchronously in the inserting thread.
    // A concurrent insertion by another client is not part of this scope.
    inline static thread_local unsigned s_count = 0;
};

} // namespace terrikon

#endif
