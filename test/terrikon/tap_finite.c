/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon_tap.c"
#include <assert.h>
#include <float.h>

extern libvlc_int_t *libvlc_InternalCreate(void);
extern void libvlc_InternalDestroy(libvlc_int_t *);

static void feed(filter_t *filter, bool bad)
{
    const unsigned count = 4 * WINDOW_SIZE;
    block_t *block = block_Alloc(count * 2 * sizeof(float));
    assert(block != NULL);
    block->i_nb_samples = count;
    block->i_pts = VLC_TICK_0;
    float *data = (float *)block->p_buffer;
    for (unsigned i = 0; i < count; ++i)
    {
        const float tone = .25f * sinf(2.f * (float)M_PI * 440.f * i / 48000.f);
        data[2 * i] = tone;
        data[2 * i + 1] = tone;
        if (bad)
        {
            if (i % 8 == 0)
                data[2 * i] = NAN;
            if (i % 8 == 1)
                data[2 * i + 1] = INFINITY;
            if (i % 8 == 2)
                data[2 * i + 1] = -INFINITY;
            if (i % 8 == 3)
                data[2 * i] = FLT_MAX;
        }
    }
    assert(Process(filter, block) == block);
    // The tap is only an observer. Do not modify decoder output.
    if (bad)
        assert(isnan(data[0]) && isinf(data[3]) && data[6] == FLT_MAX);
    block_Release(block);
}

static void inspect(const struct terrikon_tap *tap)
{
    assert(tap->count > 1);
    bool heard = false;
    for (unsigned i = 0; i < tap->count; ++i)
    {
        const unsigned ringIndex = (tap->head + TERRIKON_TAP_RING - 1 - i) % TERRIKON_TAP_RING;
        const struct terrikon_tap_frame *frame = &tap->ring[ringIndex];
        assert(isfinite(frame->level) && frame->level >= 0.f && frame->level <= 1.f);
        heard |= frame->level > 0.f;
        for (unsigned b = 0; b < TERRIKON_TAP_BANDS; ++b)
            assert(isfinite(frame->bands[b]) && frame->bands[b] >= 0.f && frame->bands[b] <= 1.f);
        for (unsigned w = 0; w < TERRIKON_TAP_WAVE; ++w)
            assert(isfinite(frame->wave[w]) && fabsf(frame->wave[w]) <= 1.f);
    }
    assert(heard);
}

int main(void)
{
    libvlc_int_t *vlc = libvlc_InternalCreate();
    assert(vlc != NULL);
    struct terrikon_tap tap = {0};
    vlc_mutex_init(&tap.lock);
    assert(var_Create(vlc, TERRIKON_TAP_VAR, VLC_VAR_ADDRESS) == VLC_SUCCESS);
    var_SetAddress(vlc, TERRIKON_TAP_VAR, &tap);
    filter_t *filter = vlc_object_create(vlc, sizeof(*filter));
    assert(filter != NULL);
    filter->fmt_in.audio.i_format = VLC_CODEC_FL32;
    filter->fmt_in.audio.i_rate = 48000;
    filter->fmt_in.audio.i_physical_channels = AOUT_CHANS_STEREO;
    aout_FormatPrepare(&filter->fmt_in.audio);
    filter->fmt_out.audio = filter->fmt_in.audio;
    assert(Open(VLC_OBJECT(filter)) == VLC_SUCCESS);
    filter_sys_t *sys = filter->p_sys;
    feed(filter, false);
    assert(tap.count == 0 && sys->filled == 0);
    terrikon_tap_SetEnabled(&tap, true);
    feed(filter, false);
    inspect(&tap);
    terrikon_tap_SetEnabled(&tap, false);
    assert(tap.count == 0);
    const unsigned pos = sys->pos, filled = sys->filled;
    feed(filter, true);
    assert(tap.count == 0 && sys->pos == pos && sys->filled == filled);
    terrikon_tap_SetEnabled(&tap, true);
    Publish(sys, VLC_TICK_0); // An audio block from before the last disable.
    assert(tap.count == 0);
    feed(filter, false);
    inspect(&tap);
    Flush(filter);
    assert(tap.count == 0);
    feed(filter, true);
    inspect(&tap);
    feed(filter, false);
    inspect(&tap);
    Close(filter);
    vlc_obj_free(VLC_OBJECT(filter), filter->p_sys);
    vlc_object_delete(filter);
    libvlc_InternalDestroy(vlc);
}
