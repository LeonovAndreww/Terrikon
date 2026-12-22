// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TERRIKON_NETWORK_PREFETCH_HPP
#define TERRIKON_NETWORK_PREFETCH_HPP

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <vlc_common.h>
#include <vlc_input_item.h>
#include <string_view>

namespace terrikon
{

// No UNC I/O is needed. The supplied classifier handles mapped drives.
template <typename IsRemoteDrive>
bool isNetworkDrivePath(std::string_view path, IsRemoteDrive isRemoteDrive)
{
    const auto isUncShare = [](std::string_view relative) {
        const auto slash = relative.find('\\');
        return slash != relative.npos && slash > 0 && slash + 1 < relative.size()
            && relative[slash + 1] != '\\';
    };
    if (path.substr(0, 4) == "\\\\.\\")
        return false;
    if (path.substr(0, 4) == "\\\\?\\")
    {
        path.remove_prefix(4);
        if (path.size() > 4
            && (path[0] == 'U' || path[0] == 'u')
            && (path[1] == 'N' || path[1] == 'n')
            && (path[2] == 'C' || path[2] == 'c') && path[3] == '\\')
            return isUncShare(path.substr(4));
    }
    else if (path.substr(0, 2) == "\\\\")
        return isUncShare(path.substr(2));

    return path.size() >= 3 && path[1] == ':' && path[2] == '\\'
        && ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))
        && isRemoteDrive(path[0]);
}

void addNetworkPrefetchOptions(input_item_t *, bool remote, bool automaticFilter,
                               bool defaultBuffer);
void readAheadOnNetworkDrive(vlc_object_t *, input_item_t *);

}

#endif
