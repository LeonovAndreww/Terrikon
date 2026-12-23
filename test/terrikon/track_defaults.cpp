/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "player/input_models.hpp"
#include <QCoreApplication>
#include <QEventLoop>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <cassert>

struct vlc_es_id_t { es_format_category_e category; float gain = 1.f; };
struct vlc_player_t {
    vlc_player_track *live = nullptr;
    vlc_player_track *second = nullptr;
    vlc_es_id_t *chosen = nullptr;
    bool locked = false;
};
vlc_es_id_t *vlc_es_id_Hold(vlc_es_id_t *id) { return id; }
void vlc_es_id_Release(vlc_es_id_t *) {}
es_format_category_e vlc_es_id_GetCat(vlc_es_id_t *id) { return id->category; }
void vlc_player_Lock(vlc_player_t *player) { assert(!player->locked); player->locked = true; }
void vlc_player_Unlock(vlc_player_t *player) { assert(player->locked); player->locked = false; }
const vlc_player_track *vlc_player_GetTrack(vlc_player_t *player, vlc_es_id_t *id)
{
    assert(player->locked);
    if (player->live && player->live->es_id == id)
        return player->live;
    return player->second && player->second->es_id == id ? player->second : nullptr;
}
unsigned vlc_player_SelectEsId(vlc_player_t *player, vlc_es_id_t *id, vlc_player_select_policy)
{
    assert(player->locked);
    player->chosen = id;
    if (player->second && player->second->es_id == id)
        player->second->selected = true;
    return 1;
}

size_t vlc_player_GetTrackCount(vlc_player_t *player, enum es_format_category_e category)
{
    assert(player->locked);
    return player->live && player->live->es_id->category == category ? 1 : 0;
}
const vlc_player_track *vlc_player_GetTrackAt(vlc_player_t *player, enum es_format_category_e category, size_t index)
{
    assert(index == 0 && vlc_player_GetTrackCount(player, category) == 1);
    return player->live;
}

int vlc_player_SetEsIdVolume(vlc_player_t *player, vlc_es_id_t *id, float gain)
{
    assert(vlc_player_GetTrack(player, id));
    id->gain = gain;
    return VLC_SUCCESS;
}
float vlc_player_GetEsIdVolume(vlc_player_t *player, vlc_es_id_t *id)
{
    assert(vlc_player_GetTrack(player, id));
    return id->gain;
}

static void wait(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QSettings(QSettings::IniFormat, QSettings::UserScope, "terrikon", "player")
        .setValue("Subtitles/shown", true);

    vlc_player_t player;
    TrackListModel model(&player);

    vlc_es_id_t a{SPU_ES}, b{SPU_ES};
    char aname[] = "A English", bname[] = "B Russian";
    vlc_player_track first{}, second{};
    first.name = aname; first.es_id = &a;
    second.name = bname; second.es_id = &b;

    player.live = &first;
    model.updateTracks(VLC_PLAYER_LIST_ADDED, &first);
    wait(200);
    model.updateTracks(VLC_PLAYER_LIST_REMOVED, &first);
    player.live = &second;
    model.updateTracks(VLC_PLAYER_LIST_ADDED, &second);
    wait(160);
    if (player.chosen != nullptr)
    {
        qCritical("The old subtitle timer selected the next input early");
        return 1;
    }
    wait(220);
    assert(player.chosen == &b);

    model.updateTracks(VLC_PLAYER_LIST_REMOVED, &second);
    player.chosen = nullptr;
    player.live = &first;
    model.updateTracks(VLC_PLAYER_LIST_ADDED, &first);
    model.turnOff();
    wait(340);
    assert(player.chosen == nullptr);

    player.live = &second;
    model.updateTracks(VLC_PLAYER_LIST_ADDED, &second);
    model.updateTracks(VLC_PLAYER_LIST_REMOVED, &first);
    wait(340);
    assert(player.chosen == &b); // The old input's manual Off does not affect the next.
    player.chosen = nullptr;
    model.updateTracks(VLC_PLAYER_LIST_REMOVED, &second);
    model.updateTracks(VLC_PLAYER_LIST_ADDED, &second);
    player.live = &first; // Core moved first; the Qt update has not arrived yet.
    wait(340);
    assert(player.chosen == nullptr);
    // Remembered audio selections normally apply after activating silent
    // tracks. A manual gain change before the delayed phase has priority.
    QSettings gains(dir.filePath("gains.ini"), QSettings::IniFormat);
    gains.setValue("audio-several", true);
    gains.setValue("audio-on", QStringList{"Mic"});
    gains.setValue("audio-volumes", QVariantMap{{"Mic", 0.6f}});
    vlc_player_t audioPlayer;
    TrackListModel audio(&audioPlayer);
    audio.remember(&gains, "audio");
    vlc_es_id_t game{AUDIO_ES}, mic{AUDIO_ES};
    char gameName[] = "Game", micName[] = "Mic";
    vlc_player_track gameTrack{}, micTrack{};
    gameTrack.name = gameName; gameTrack.es_id = &game; gameTrack.selected = true;
    micTrack.name = micName; micTrack.es_id = &mic;
    audioPlayer.live = &gameTrack;
    audioPlayer.second = &micTrack;
    audio.updateTracks(VLC_PLAYER_LIST_ADDED, &gameTrack);
    audio.updateTracks(VLC_PLAYER_LIST_ADDED, &micTrack);
    wait(600);
    assert(audioPlayer.chosen == &mic && mic.gain == 0.f);
    audio.updateTrackSelection(&mic, true);
    assert(audio.setData(audio.index(0), 0.8f, TrackListModel::VolumeRole));
    wait(450);
    assert(game.gain == 0.8f && mic.gain == 0.f);

    // No manual choice on an ordinary new input: the saved mix applies.
    audio.clear();
    game.gain = 1.f;
    mic.gain = 1.f;
    micTrack.selected = false;
    audio.updateTracks(VLC_PLAYER_LIST_ADDED, &gameTrack);
    audio.updateTracks(VLC_PLAYER_LIST_ADDED, &micTrack);
    wait(600);
    audio.updateTrackSelection(&mic, true);
    wait(450);
    assert(game.gain == 0.f && mic.gain == 0.6f);

    // Turning off saved mixes keeps the live multi-track controls working.
    audio.clear();
    game.gain = mic.gain = 1.f;
    micTrack.selected = false;
    gains.setValue("audio-volumes", QVariantMap{{"Mic", 0.6f}});
    audio.updateTracks(VLC_PLAYER_LIST_ADDED, &gameTrack);
    audio.updateTracks(VLC_PLAYER_LIST_ADDED, &micTrack);
    wait(600);
    audio.updateTrackSelection(&mic, true);
    assert(game.gain == 1.f && mic.gain == 0.f);
    audio.setRememberEnabled(false);
    wait(450);
    assert(game.gain == 1.f && mic.gain == 0.f);
    assert(audio.setData(audio.index(1), 1.5f, TrackListModel::VolumeRole));
    assert(gains.value("audio-volumes").toMap().value("Mic").toFloat() == 0.6f);
    assert(audio.setData(audio.index(1), true, Qt::CheckStateRole));
    assert(mic.gain == 1.5f);

    audio.setRememberEnabled(true);
    wait(450);
    assert(game.gain == 1.f && mic.gain == 1.5f);
    assert(gains.value("audio-volumes").toMap().value("Mic").toFloat() == 0.6f);
    assert(gains.value("audio-on").toStringList() == QStringList{"Mic"});

    audio.clear();
    game.gain = mic.gain = 1.f;
    micTrack.selected = false;
    audio.updateTracks(VLC_PLAYER_LIST_ADDED, &gameTrack);
    audio.updateTracks(VLC_PLAYER_LIST_ADDED, &micTrack);
    wait(600);
    audio.updateTrackSelection(&mic, true);
    wait(450);
    assert(game.gain == 0.f && mic.gain == 0.6f);
    qInfo("Track defaults: normal and stale subtitle requests, manual Off and audio gain priority");
}
