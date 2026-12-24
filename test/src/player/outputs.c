// SPDX-License-Identifier: LGPL-2.1-or-later
/*****************************************************************************
 * outputs.c: audio/video outputs player test
 *****************************************************************************
 * Copyright (C) 2018-2025 VLC authors and VideoLAN
 *****************************************************************************/

#include "common.h"

static void
test_no_outputs(struct ctx *ctx)
{
    test_log("test_no_outputs\n");
    vlc_player_t *player = ctx->player;

    struct media_params params = DEFAULT_MEDIA_PARAMS(VLC_TICK_FROM_MS(10));
    player_set_current_mock_media(ctx, "media1", &params, false);
    player_start(ctx);

    wait_state(ctx, VLC_PLAYER_STATE_STOPPING);
    {
        vec_on_vout_changed *vec = &ctx->report.on_vout_changed;
        assert(vec->size == 0);
    }

    audio_output_t *aout = vlc_player_aout_Hold(player);
    assert(!aout);

    test_end(ctx);
}

static void
test_outputs(struct ctx *ctx)
{
    test_log("test_outputs\n");
    vlc_player_t *player = ctx->player;

    /* Test that the player has a valid aout and vout, even before first
     * playback */
    audio_output_t *aout = vlc_player_aout_Hold(player);
    assert(aout);

    vout_thread_t *vout = vlc_player_vout_Hold(player);
    assert(vout);

    size_t vout_count;
    vout_thread_t **vout_list = vlc_player_vout_HoldAll(player, &vout_count);
    assert(vout_count == 1 && vout_list[0] == vout);
    vout_Release(vout_list[0]);
    free(vout_list);
    vout_Release(vout);

    /* Test that the player keep the same aout and vout during playback */
    struct media_params params = DEFAULT_MEDIA_PARAMS(VLC_TICK_FROM_MS(10));

    player_set_current_mock_media(ctx, "media1", &params, false);
    player_start(ctx);

    wait_state(ctx, VLC_PLAYER_STATE_STOPPING);

    {
        vec_on_vout_changed *vec = &ctx->report.on_vout_changed;
        assert(vec->size >= 1);
        assert(vec->data[0].action == VLC_PLAYER_VOUT_STARTED);

        vout_thread_t *same_vout = vlc_player_vout_Hold(player);
        assert(vec->data[0].vout == same_vout);
        vout_Release(same_vout);
    }

    audio_output_t *same_aout = vlc_player_aout_Hold(player);
    assert(same_aout == aout);
    aout_Release(same_aout);

    aout_Release(aout);
    test_end(ctx);
}

static void
check_aouts(struct ctx *ctx, size_t count, float volume, bool muted, char device)
{
    size_t opened = 0;
    for (size_t i = 0; i < ARRAY_SIZE(ctx->aouts); ++i)
    {
        struct test_aout *aout = &ctx->aouts[i];
        if (!atomic_load(&aout->opened))
            continue;
        opened++;
        assert(atomic_load(&aout->volume) == volume);
        assert(atomic_load(&aout->muted) == muted);
        assert(atomic_load(&aout->device) == device);
    }
    assert(opened == count);
}

/* Several audio tracks at once: each has an output, and the volume, the mute
 * state and the device of the player are those of all of them. */
static void
test_several_audio_outputs(struct ctx *ctx)
{
    test_log("test_several_audio_outputs\n");
    vlc_player_t *player = ctx->player;

    vlc_player_aout_SetVolume(player, .5f);
    vlc_player_aout_Mute(player, true);
    audio_output_t *aout = vlc_player_aout_Hold(player);
    assert(aout_DeviceSet(aout, "x") == 0);
    check_aouts(ctx, 1, .5f, true, 'x');

    struct media_params params = DEFAULT_MEDIA_PARAMS(VLC_TICK_FROM_SEC(10));
    params.track_count[VIDEO_ES] = 0;
    params.track_count[AUDIO_ES] = 2;
    params.track_count[SPU_ES] = 0;
    player_set_current_mock_media(ctx, "media1", &params, false);
    player_start(ctx);

    while (vlc_player_GetTrackCount(player, AUDIO_ES) < 2)
        vlc_player_CondWait(player, &ctx->wait);
    vlc_es_id_t *ids[] = {
        vlc_player_GetTrackAt(player, AUDIO_ES, 0)->es_id,
        vlc_player_GetTrackAt(player, AUDIO_ES, 1)->es_id,
        NULL,
    };
    vlc_player_SelectEsIdList(player, AUDIO_ES, ids);

    vec_on_aout_first_pts *started = &ctx->report.on_aout_first_pts;
    while (started->size < 2)
        vlc_player_CondWait(player, &ctx->wait);

    /* The new one starts like the first */
    check_aouts(ctx, 2, .5f, true, 'x');

    /* and follows it */
    vlc_player_aout_SetVolume(player, 1.25f);
    vlc_player_aout_Mute(player, false);
    assert(aout_DeviceSet(aout, "y") == 0);
    check_aouts(ctx, 2, 1.25f, false, 'y');
    aout_Release(aout);

    test_end(ctx);

    /* Only the first one is kept */
    check_aouts(ctx, 1, 1.25f, false, 'y');
}

int
main(void)
{
    struct ctx ctx;

    /* Test with --aout=none --vout=none */
    ctx_init(&ctx, DISABLE_VIDEO_OUTPUT | DISABLE_AUDIO_OUTPUT);
    test_no_outputs(&ctx);
    ctx_destroy(&ctx);

    /* Test with normal outputs */
    ctx_init(&ctx, 0);
    test_outputs(&ctx);
    ctx_destroy(&ctx);

    ctx_init(&ctx, AUDIO_VOLUME);
    test_several_audio_outputs(&ctx);
    ctx_destroy(&ctx);

    return 0;
}
