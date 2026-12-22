/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "config.h"
#include <vlc_common.h>
#include <vlc_plugin.h>
#include "access/file_network_prefetch.h"

static const uint64_t size = UINT64_C(64717597);

static ssize_t Read(stream_t *access, void *dst, size_t len)
{
    uint64_t *offset = access->p_sys;
    len = __MIN(len, size - *offset);
    memset(dst, 0, len);
    /* Mono PCM, 8 kHz. Only a short synthetic prefix is played. */
    uint8_t header[] = {
        'R','I','F','F', 0x95,0x87,0xdb,0x03, 'W','A','V','E',
        'f','m','t',' ', 16,0,0,0, 1,0,1,0, 0x40,0x1f,0,0, 0x80,0x3e,0,0, 2,0,16,0,
        'd','a','t','a', 0x71,0x87,0xdb,0x03
    };
    SetDWLE(header + 4, size - 8);
    SetDWLE(header + 40, size - sizeof(header));
    if (*offset < sizeof(header))
        memcpy(dst, header + *offset, __MIN(len, sizeof(header) - *offset));
    *offset += len;
    return len;
}

static int Seek(stream_t *access, uint64_t offset)
{
    *(uint64_t *)access->p_sys = __MIN(offset, size);
    return VLC_SUCCESS;
}

static int Control(stream_t *access, int query, va_list args)
{
    VLC_UNUSED(access);
    switch (query)
    {
        case STREAM_CAN_SEEK:
        case STREAM_CAN_CONTROL_PACE:
        case STREAM_CAN_PAUSE:
            *va_arg(args, bool *) = true;
            return VLC_SUCCESS;
        case STREAM_CAN_FASTSEEK:
            *va_arg(args, bool *) = false;
            return VLC_SUCCESS;
        case STREAM_GET_SIZE:
            *va_arg(args, uint64_t *) = size;
            return VLC_SUCCESS;
        case STREAM_GET_PTS_DELAY:
            *va_arg(args, vlc_tick_t *) = VLC_TICK_FROM_MS(10);
            return VLC_SUCCESS;
        case STREAM_SET_PAUSE_STATE:
            return VLC_SUCCESS;
        default:
            return VLC_EGENERIC;
    }
}

static bool IsMapped(char drive)
{
    return drive == 'Z';
}

static int Open(vlc_object_t *obj)
{
    stream_t *access = (stream_t *)obj;
    const char *kind = access->psz_location;
    const char *path = "C:\\clips\\sample.wav";
    const bool legacy_default = strcmp(kind, "legacy-default") == 0;
    const bool legacy_custom = strcmp(kind, "legacy-custom") == 0;
    if (strcmp(kind, "unc") == 0 || strcmp(kind, "preparse") == 0 || legacy_default || legacy_custom)
        path = "\\\\fixture.invalid\\clips\\sample.wav";
    else if (strcmp(kind, "mapped") == 0)
        path = "Z:\\clips\\sample.wav";
    else if (strcmp(kind, "extended-local") == 0)
        path = "\\\\?\\C:\\clips\\sample.wav";
    else if (strcmp(kind, "extended-unc") == 0)
        path = "\\\\?\\UNC\\fixture.invalid\\clips\\sample.wav";

    access->p_sys = vlc_obj_calloc(access, 1, sizeof(uint64_t));
    if (!access->p_sys)
        return VLC_ENOMEM;
    access->pf_read = Read;
    access->pf_seek = Seek;
    access->pf_control = Control;

    input_item_t *item = access->p_input_item;
    if (legacy_default || legacy_custom)
    {
        if (input_item_AddOption(item, "stream-filter=prefetch", 0) != VLC_SUCCESS
            || input_item_AddOption(item, legacy_default ? "prefetch-buffer-size=131072"
                                                        : "prefetch-buffer-size=49152", 0) != VLC_SUCCESS)
            return VLC_ENOMEM;
    }
    const int options = item->i_options;
    const bool was_preparsing = access->b_preparsing;
    access->b_preparsing |= strcmp(kind, "preparse") == 0;
    terrikon_SetNetworkFileBuffer(access, terrikon_IsWindowsNetworkPath(path, IsMapped));
    access->b_preparsing = was_preparsing;
    assert(item->i_options == options);
    if (legacy_default || legacy_custom)
        assert(item->optflagv[options - 2] == 0 && item->optflagv[options - 1] == 0);
    return VLC_SUCCESS;
}

vlc_module_begin()
    set_description("Synthetic file access for the Terrikon network buffer test")
    set_capability("access", 0)
    add_shortcut("terrikon-prefetch-test")
    set_callback(Open)
#ifndef _WIN32
    add_bool("terrikon-player", false, "Test the Windows launcher opt-in", NULL)
#endif
vlc_module_end()
