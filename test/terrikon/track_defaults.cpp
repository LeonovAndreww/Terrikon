/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "player/input_models.hpp"
#include <QCoreApplication>
#include <QEventLoop>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <cassert>
#include <vector>
#include <algorithm>

struct vlc_es_id_t { es_format_category_e category; float gain = 1.f; };
struct vlc_player_t {
    vlc_player_track *live = nullptr;
    vlc_player_track *second = nullptr;
    vlc_player_track *third = nullptr;
    std::vector<vlc_es_id_t *> pending;
    bool hasPending = false;
    vlc_es_id_t *chosen = nullptr;
    bool locked = false;
};
vlc_es_id_t *vlc_es_id_Hold(vlc_es_id_t *id) { return id; }
void vlc_es_id_Release(vlc_es_id_t *) {}
es_format_category_e vlc_es_id_GetCat(vlc_es_id_t *id) { return id->category; }
void vlc_player_Lock(vlc_player_t *player) { assert(!player->locked); player->locked = true; }
void vlc_player_Unlock(vlc_player_t *player)
{
    assert(player->locked);
    player->locked = false;
    if (player->hasPending)
    {
        for (auto *track : {player->live, player->second, player->third})
            if (track)
                track->selected = std::find(player->pending.begin(), player->pending.end(), track->es_id) != player->pending.end();
        player->pending.clear();
        player->hasPending = false;
    }
}
const vlc_player_track *vlc_player_GetTrack(vlc_player_t *player, vlc_es_id_t *id)
{
    assert(player->locked);
    if (player->live && player->live->es_id == id)
        return player->live;
    if (player->second && player->second->es_id == id)
        return player->second;
    return player->third && player->third->es_id == id ? player->third : nullptr;
}
unsigned vlc_player_SelectEsIdList(vlc_player_t *player, enum es_format_category_e, vlc_es_id_t *const ids[])
{
    assert(player->locked);
    player->pending.clear();
    for (size_t i = 0; ids[i]; ++i)
    {
        player->pending.push_back(ids[i]);
        if (!vlc_player_GetTrack(player, ids[i])->selected)
            player->chosen = ids[i];
    }
    player->hasPending = true;
    return player->pending.size();
}
unsigned vlc_player_SelectEsId(vlc_player_t *player, vlc_es_id_t *id, vlc_player_select_policy policy)
{
    assert(player->locked);
    player->chosen = id;
    if (id->category != AUDIO_ES)
    {
        if (player->second && player->second->es_id == id)
            player->second->selected = true;
        return 1;
    }
    std::vector<vlc_es_id_t *> ids{id};
    if (policy == VLC_PLAYER_SELECT_SIMULTANEOUS)
        for (auto *track : {player->live, player->second, player->third})
            if (track && track->selected && track->es_id != id)
                ids.push_back(track->es_id);
    ids.push_back(nullptr);
    return vlc_player_SelectEsIdList(player, id->category, ids.data());
}

size_t vlc_player_GetTrackCount(vlc_player_t *player, enum es_format_category_e category)
{
    assert(player->locked);
    size_t count = 0;
    for (auto *track : {player->live, player->second, player->third})
        if (track && track->es_id->category == category)
            ++count;
    return count;
}
const vlc_player_track *vlc_player_GetTrackAt(vlc_player_t *player, enum es_format_category_e category, size_t index)
{
    assert(player->locked);
    for (auto *track : {player->live, player->second, player->third})
        if (track && track->es_id->category == category && index-- == 0)
            return track;
    assert(false);
    return nullptr;
}

vout_thread_t *vlc_player_GetEsIdVout(vlc_player_t *player, vlc_es_id_t *id, enum vlc_vout_order *order)
{
    assert(vlc_player_GetTrack(player, id));
    *order = VLC_VOUT_ORDER_NONE;
    return nullptr;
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
    // Three selected as one replacement list, while the input cannot
    // apply the requests until the player lock is released.
    vlc_player_t threePlayer;
    TrackListModel three(&threePlayer);
    vlc_es_id_t oneId{AUDIO_ES}, twoId{AUDIO_ES}, threeId{AUDIO_ES};
    vlc_player_track one{}, two{}, third{};
    char oneName[] = "One", twoName[] = "Two", threeName[] = "Three";
    one.name=oneName; two.name=twoName; third.name=threeName;
    one.es_id=&oneId; two.es_id=&twoId; third.es_id=&threeId;
    one.selected=true;
    threePlayer.live=&one; threePlayer.second=&two; threePlayer.third=&third;
    three.updateTracks(VLC_PLAYER_LIST_ADDED, &one);
    three.updateTracks(VLC_PLAYER_LIST_ADDED, &two);
    three.updateTracks(VLC_PLAYER_LIST_ADDED, &third);
    three.setMultiSelect(true);
    if (argc <= 1)
    {
        assert(one.selected && two.selected && third.selected);
        assert(oneId.gain == 1.f && twoId.gain == 0.f && threeId.gain == 0.f);
    }

    // Core cycle retains the last already selected track when all tracks
    // are selected; only a deselection callback is delivered.
    vlc_player_t cyclePlayer;
    TrackListModel cycle(&cyclePlayer);
    one.selected=true; two.selected=false; oneId.gain=twoId.gain=1.f;
    cyclePlayer.live=&one; cyclePlayer.second=&two;
    cycle.updateTracks(VLC_PLAYER_LIST_ADDED, &one);
    cycle.updateTracks(VLC_PLAYER_LIST_ADDED, &two);
    cycle.setMultiSelect(true);
    cycle.updateTrackSelection(&twoId, true);
    {
        vlc_player_Lock(&cyclePlayer);
        vlc_player_SelectNextTrack(&cyclePlayer, AUDIO_ES, VLC_VOUT_ORDER_PRIMARY);
        vlc_player_Unlock(&cyclePlayer);
    }
    assert(!one.selected && two.selected);
    cycle.updateTrackSelection(&oneId, false);
    assert(two.selected && twoId.gain == 1.f);
    assert(cycle.data(cycle.index(1), Qt::CheckStateRole).toBool());
    // Explicit all-off is not undone when a silent track disappears.
    assert(cycle.setData(cycle.index(1), false, Qt::CheckStateRole));
    assert(twoId.gain == 0.f);
    assert(!cycle.data(cycle.index(1), Qt::CheckStateRole).toBool());
    qInfo("Track defaults: normal and stale subtitle requests, manual Off and audio gain priority");
}
