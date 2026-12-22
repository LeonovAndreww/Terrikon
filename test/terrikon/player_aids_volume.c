/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <vlc_common.h>
#include <vlc_aout.h>
#include <vlc_configuration.h>
#include <vlc_player.h>

#include <assert.h>
#include <math.h>

extern libvlc_int_t *libvlc_InternalCreate(void);
extern int libvlc_InternalInit(libvlc_int_t *, int, const char *[]);
extern void libvlc_InternalCleanup(libvlc_int_t *);
extern void libvlc_InternalDestroy(libvlc_int_t *);

static int store_volume(audio_output_t *out, float volume)
{
    aout_VolumeReport(out, volume);
    return VLC_SUCCESS;
}

int main(void)
{
    libvlc_int_t *vlc = libvlc_InternalCreate();
    assert(vlc);
    const char *args[] = {"--ignore-config", "--aout=adummy", "--no-volume-save"};
    assert(libvlc_InternalInit(vlc, 3, args) == VLC_SUCCESS);
    vlc_player_t *player = vlc_player_New(VLC_OBJECT(vlc), VLC_PLAYER_LOCK_NORMAL);
    assert(player);
    audio_output_t *out = vlc_player_aout_Hold(player);
    assert(out);
    out->volume_set = store_volume; // dummy sink; real VLC player and volume policy
    const char *cap = "terrikon-volume-step-cap";
    float volume;
    assert(vlc_player_aout_SetVolume(player, .99f) == VLC_SUCCESS);
    assert(vlc_player_aout_IncrementVolume(player, 10, &volume) == VLC_SUCCESS);
    assert(fabsf(volume - 1.f) < 1e-4f);
    assert(vlc_player_aout_SetVolume(player, 1.25f) == VLC_SUCCESS);
    assert(vlc_player_aout_IncrementVolume(player, 1, &volume) == VLC_SUCCESS);
    assert(fabsf(volume - 1.25f) < 1e-4f);
    if (config_FindConfig(cap))
        config_PutInt(cap, false);
    assert(vlc_player_aout_IncrementVolume(player, 10, &volume) == VLC_SUCCESS);
    assert(volume > 1.25f && volume <= (float)AOUT_VOLUME_MAX / AOUT_VOLUME_DEFAULT);
    assert(vlc_player_aout_DecrementVolume(player, 1, &volume) == VLC_SUCCESS);
    assert(volume < (float)AOUT_VOLUME_MAX / AOUT_VOLUME_DEFAULT);
    config_PutInt(cap, true);
    assert(vlc_player_aout_SetVolume(player, 1.f) == VLC_SUCCESS);
    assert(vlc_player_aout_IncrementVolume(player, 10, &volume) == VLC_SUCCESS);
    assert(fabsf(volume - 1.f) < 1e-4f);
    aout_Release(out);
    vlc_player_Delete(player);
    libvlc_InternalCleanup(vlc);
    libvlc_InternalDestroy(vlc);
}
