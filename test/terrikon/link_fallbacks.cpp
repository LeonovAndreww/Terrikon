/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "config.h"
#include <vlc_common.h>
#include <vlc_player.h>
#include <vlc_playlist.h>
#include <vlc_dialog.h>
#include "playlist/link_fallbacks.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <atomic>
#include <cassert>

extern "C" {
libvlc_int_t *libvlc_InternalCreate();
int libvlc_InternalInit(libvlc_int_t *, int, const char *[]);
void libvlc_InternalCleanup(libvlc_int_t *);
void libvlc_InternalDestroy(libvlc_int_t *);
}

struct Observation
{
    vlc::playlist::LinkFallbacks fallbacks;
    std::atomic_int played{0}, stopped{0}, failures{0}, notices{0};
    std::atomic<input_item_t *> failed{nullptr};
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    assert(argc == 2);
    const QByteArray base(argv[1]);
    auto *vlc = libvlc_InternalCreate();
    assert(vlc);
    const char *options[] = {"--ignore-config", "--no-media-library", "--aout=adummy",
        "--no-video", "--no-metadata-network-access"};
    assert(libvlc_InternalInit(vlc, 5, options) == VLC_SUCCESS);
    auto *list = vlc_playlist_New(VLC_OBJECT(vlc), VLC_PLAYLIST_PREPARSING_DISABLED, 1, 0);
    assert(list);
    Observation observation;
    vlc_player_cbs callbacks{};
    callbacks.on_state_changed = [](vlc_player_t *, vlc_player_state state, void *opaque) {
        if (state == VLC_PLAYER_STATE_PLAYING)
            ++static_cast<Observation *>(opaque)->played;
    };
    callbacks.on_stopping_current_media = [](vlc_player_t *, input_item_t *,
                                               vlc_player_media_stopping_reason, void *opaque) {
        ++static_cast<Observation *>(opaque)->stopped;
    };
    callbacks.on_media_opening_failed = [](vlc_player_t *, input_item_t *media, void *opaque) {
        auto &o = *static_cast<Observation *>(opaque);
        o.failed = media;
        ++o.failures;
        auto match = o.fallbacks.take(media);
        if (match.media)
        {
            assert(match.media.get() == media && match.reason == QStringLiteral("resolver unavailable"));
            ++o.notices;
        }
    };

    SharedInputItem radio(input_item_New(QByteArray(base + "/radio").constData(), nullptr), false);
    SharedInputItem missing(input_item_New(QByteArray(base + "/missing").constData(), nullptr), false);
    SharedInputItem sameUrl(input_item_New(QByteArray(base + "/missing").constData(), nullptr), false);
    SharedInputItem removed(input_item_New(QByteArray(base + "/removed").constData(), nullptr), false);
    assert(radio && missing && sameUrl && removed);

    vlc_playlist_Lock(list);
    auto *player = vlc_playlist_GetPlayer(list);
    auto *listener = vlc_player_AddListener(player, &callbacks, &observation);
    assert(listener);
    vlc_playlist_SetMediaStoppedAction(list, VLC_PLAYLIST_MEDIA_STOPPED_STOP);
    for (const auto &item : {radio, missing, sameUrl, removed})
        assert(vlc_playlist_AppendOne(list, item.get()) == VLC_SUCCESS);
    for (const auto &item : {radio, missing, removed})
        observation.fallbacks.remember(item.get(), QStringLiteral("resolver unavailable"));
    vlc_playlist_RemoveOne(list, 3);
    observation.fallbacks.prune(list);
    assert(!observation.fallbacks.take(removed.get()).media);
    assert(vlc_playlist_PlayAt(list, 0) == VLC_SUCCESS);
    vlc_playlist_Unlock(list);

    auto wait = [&](int stops) {
        QElapsedTimer timer;
        timer.start();
        while (observation.stopped < stops && timer.elapsed() < 12000)
            QThread::msleep(10);
        assert(observation.stopped >= stops);
    };
    auto play = [&](int index) {
        vlc_playlist_Lock(list);
        assert(vlc_playlist_PlayAt(list, index) == VLC_SUCCESS);
        vlc_playlist_Unlock(list);
    };

    // Native HTTP radio may play even when yt-dlp could not resolve it.
    wait(1);
    assert(observation.played == 1 && observation.failures == 0 && observation.notices == 0);

    // Two equal URLs are nevertheless two distinct input items.
    play(2);
    wait(2);
    assert(observation.failures == 1 && observation.failed == sameUrl.get());
    assert(observation.notices == 0);
    play(1);
    wait(3);
    assert(observation.failures == 2 && observation.failed == missing.get());
    assert(observation.notices == 1);
    play(1);
    wait(4);
    assert(observation.failures == 3 && observation.notices == 1);

    vlc_playlist_Lock(list);
    vlc_player_RemoveListener(player, listener);
    vlc_playlist_Clear(list);
    observation.fallbacks.prune(list);
    assert(!observation.fallbacks.take(radio.get()).media);
    vlc_playlist_Unlock(list);
    vlc_playlist_Delete(list);
    libvlc_InternalCleanup(vlc);
    libvlc_InternalDestroy(vlc);
    qInfo("Native HTTP opening failure: exact input, one notice, successful radio and removed inputs silent");
}
