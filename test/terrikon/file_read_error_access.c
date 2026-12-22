/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "config.h"
#include <vlc_common.h>
#include <vlc_plugin.h>
#include <vlc_access.h>

struct fixture { uint64_t offset, size; bool fault; };
static const uint64_t failure_offset = UINT64_C(160044);

static ssize_t Read(stream_t *access, void *dst, size_t len)
{
    struct fixture *f = access->p_sys;
    uint64_t *offset = &f->offset;
    const uint64_t size = f->size;
    if (f->fault && *offset >= failure_offset)
    {
        vlc_access_ReportFatalRead(access);
        return 0;
    }
    len = __MIN(len, (f->fault ? failure_offset : size) - *offset);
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
    struct fixture *f = access->p_sys;
    f->offset = __MIN(offset, f->size);
    return VLC_SUCCESS;
}

static int Control(stream_t *access, int query, va_list args)
{
    struct fixture *f = access->p_sys;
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
            *va_arg(args, uint64_t *) = f->size;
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

static int Open(vlc_object_t *obj)
{
    stream_t *access = (stream_t *)obj;
    struct fixture *f = vlc_obj_calloc(access, 1, sizeof(*f));
    if (!f)
        return VLC_ENOMEM;
    f->fault = strcmp(access->psz_location, "fault") == 0;
    f->size = f->fault ? 320044 : 16044;
    access->p_sys = f;
    access->pf_read = Read;
    access->pf_seek = Seek;
    access->pf_control = Control;
    return VLC_SUCCESS;
}

vlc_module_begin()
    set_description("Synthetic WAV access with a terminal I/O failure")
    set_capability("access", 0)
    add_shortcut("terrikon-read-error")
    set_callback(Open)
vlc_module_end()
