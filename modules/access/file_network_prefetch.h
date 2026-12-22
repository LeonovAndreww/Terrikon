/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_FILE_NETWORK_PREFETCH_H
#define TERRIKON_FILE_NETWORK_PREFETCH_H

#include <vlc_common.h>
#include <vlc_configuration.h>
#include <vlc_input_item.h>
#include <vlc_stream.h>
#include <vlc_variables.h>

static inline bool terrikon_IsWindowsNetworkPath(const char *path,
    bool (*is_mapped_drive)(char))
{
    if (path == NULL)
        return false;
    const bool extended = strncmp(path, "\\\\?\\", 4) == 0;
    if (strncmp(path, "\\\\.\\", 4) == 0)
        return false;
    if (extended)
        path += 4;

    const char *unc = NULL;
    if (extended && strncasecmp(path, "UNC\\", 4) == 0)
        unc = path + 4;
    else if (!extended && strncmp(path, "\\\\", 2) == 0)
        unc = path + 2;
    if (unc)
    {
        const char *share = strchr(unc, '\\');
        return share != NULL && share != unc && share[1] != '\0' && share[1] != '\\';
    }

    return strlen(path) >= 3 && path[1] == ':' && path[2] == '\\'
        && ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))
        && is_mapped_drive(path[0]);
}

static inline bool terrikon_HasOtherItemPrefetchOptions(input_item_t *item)
{
    if (item == NULL)
        return false;
    bool other = false;
    vlc_mutex_lock(&item->lock);
    for (int i = 0; i < item->i_options && !other; ++i)
    {
        const char *option = item->ppsz_options[i];
        if (*option == ':')
            ++option;
        const size_t key = strcspn(option, "=");
        if (key == sizeof("stream-filter") - 1 && strncmp(option, "stream-filter", key) == 0)
            other = strcmp(option, "stream-filter=prefetch") != 0;
        else if (key == sizeof("prefetch-buffer-size") - 1
                 && strncmp(option, "prefetch-buffer-size", key) == 0)
            other = strcmp(option, "prefetch-buffer-size=131072") != 0;
    }
    vlc_mutex_unlock(&item->lock);
    return other;
}

static inline void terrikon_SetNetworkFileBuffer(stream_t *access, bool remote)
{
    if (!remote || access->b_preparsing || access->p_input_item == NULL
        || !var_InheritBool(access, "terrikon-player"))
        return;

    const module_config_t *buffer = config_FindConfig("prefetch-buffer-size");
    if (buffer == NULL || var_InheritInteger(access, "prefetch-buffer-size") != buffer->orig.i)
        return;

    // Keep explicit values, including a command-line value equal to the
    // default and older saved options which must not become trusted.
    for (vlc_object_t *obj = VLC_OBJECT(access); obj != NULL; obj = vlc_object_parent(obj))
        if (var_Type(obj, "prefetch-buffer-size"))
            return;
    // VLC creates a stream-filter variable on every input. The instance
    // variable, unlike that inherited copy, also detects an explicit
    // empty command-line setting.
    if (var_Type(vlc_object_instance(access), "stream-filter"))
        return;
    char *filter = var_InheritString(access, "stream-filter");
    const bool explicit_filter = filter != NULL && *filter != '\0';
    free(filter);
    if (explicit_filter || terrikon_HasOtherItemPrefetchOptions(access->p_input_item))
        return;

    // The access is the parent of VLC's existing automatic prefetch
    // filter. Tuning its local buffer does not add a filter or an item
    // option, and cannot change a different input or a recovery snapshot.
    if (var_Create(access, "prefetch-buffer-size", VLC_VAR_INTEGER) == VLC_SUCCESS)
        var_SetInteger(access, "prefetch-buffer-size", 131072);
}

#endif
