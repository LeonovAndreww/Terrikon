/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include "../../modules/access/file_network_prefetch.h"

static bool mapped(char drive)
{
    return drive == 'Z' || drive == 'z';
}

int main(void)
{
    assert(!terrikon_IsWindowsNetworkPath(NULL, mapped));
    assert(!terrikon_IsWindowsNetworkPath("C:\\clips\\first.mkv", mapped));
    assert(!terrikon_IsWindowsNetworkPath("\\\\?\\C:\\clips\\first.mkv", mapped));
    assert(!terrikon_IsWindowsNetworkPath("\\\\.\\device", mapped));
    assert(!terrikon_IsWindowsNetworkPath("\\\\host", mapped));
    assert(terrikon_IsWindowsNetworkPath("z:\\clips\\first.mkv", mapped));
    assert(terrikon_IsWindowsNetworkPath("\\\\?\\Z:\\clips\\first.mkv", mapped));
    assert(terrikon_IsWindowsNetworkPath("\\\\local-fixture\\clips\\first.mkv", mapped));
    assert(terrikon_IsWindowsNetworkPath("\\\\?\\unc\\local-fixture\\clips\\first.mkv", mapped));
    return 0;
}
