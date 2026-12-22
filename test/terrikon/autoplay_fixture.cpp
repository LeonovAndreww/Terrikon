#include "config.h"
#include <vlc_common.h>
#include <vlc_interface.h>
#include <vlc_configuration.h>
#include <vlc_plugin.h>
#include <new>
#include "terrikon/autoplay_policy.hpp"
#include "terrikon/folder_queue_policy.hpp"

struct intf_sys_t
{
    vlc_playlist_t *playlist;
    vlc_player_listener_id *listener;
    intf_thread_t *intf;
};

static void OnState(vlc_player_t *, vlc_player_state state, void *opaque)
{
    auto *sys = static_cast<intf_sys_t *>(opaque);
    if (state == VLC_PLAYER_STATE_PLAYING)
    {
        msg_Info(sys->intf, "fixture: playing");
        if (getenv("TERRIKON_TEST_MENU_EXIT"))
            vlc_playlist_SetMediaStoppedAction(sys->playlist, VLC_PLAYLIST_MEDIA_STOPPED_EXIT);
        terrikon::applyAutoplayPolicy(sys->playlist, true, var_InheritBool(sys->intf, "play-and-pause"));
    }
    else if (state == VLC_PLAYER_STATE_PAUSED)
        msg_Info(sys->intf, "fixture: paused");
    else if (state == VLC_PLAYER_STATE_STOPPED)
        msg_Info(sys->intf, "fixture: stopped");
}

static int Open(vlc_object_t *object)
{
    auto *intf = reinterpret_cast<intf_thread_t *>(object);
    auto *list = vlc_intf_GetMainPlaylist(intf);
    auto *sys = new (std::nothrow) intf_sys_t{list, nullptr, intf};
    if (!sys)
        return VLC_ENOMEM;
    static const auto callbacks = [] {
        vlc_player_cbs cbs{};
        cbs.on_state_changed = OnState;
        return cbs;
    }();
    if (getenv("TERRIKON_TEST_SAVE_FOLDER_OFF"))
    {
        config_PutInt(terrikon::folderQueueOption, false);
        if (config_SaveConfigFile(intf) != VLC_SUCCESS)
        {
            delete sys;
            return VLC_EGENERIC;
        }
    }
    vlc_playlist_Lock(list);
    terrikon::FolderQueuePreference preference;
    preference.setEnabled(var_InheritBool(intf, terrikon::folderQueueOption));
    const auto revision = preference.revision();
    if (getenv("TERRIKON_TEST_FOLDER") && preference.accepts(revision)
        && terrikon::canExpandFolderQueue(list, 1))
    {
        auto *seed = vlc_playlist_Get(list, 0);
        const uint64_t id = vlc_playlist_item_GetId(seed);
        assert(terrikon::isFolderQueueSeed(list, id));
        if (getenv("TERRIKON_TEST_FOLDER_STOP_BEFORE_INSERT"))
            vlc_playlist_SetMediaStoppedAction(list, VLC_PLAYLIST_MEDIA_STOPPED_STOP);
        if (getenv("TERRIKON_TEST_FOLDER_OFF_ON"))
        {
            preference.setEnabled(false);
            assert(!preference.accepts(revision));
            preference.setEnabled(true);
            assert(preference.accepts(preference.revision()));
        }
        if (preference.accepts(revision) && terrikon::isFolderQueueSeed(list, id))
        {
            auto *media = vlc_playlist_item_GetMedia(seed);
            auto *sibling = input_item_Copy(media);
            if (sibling)
            {
                vlc_playlist_AppendOne(list, sibling);
                input_item_Release(sibling);
            }
            msg_Info(intf, "fixture: included neighbouring media");
        }
    }
    sys->listener = vlc_player_AddListener(vlc_playlist_GetPlayer(list), &callbacks, sys);
    terrikon::applyAutoplayPolicy(list, true, var_InheritBool(intf, "play-and-pause"));
    vlc_playlist_Unlock(list);
    if (!sys->listener)
    {
        delete sys;
        return VLC_ENOMEM;
    }
    intf->p_sys = sys;
    return VLC_SUCCESS;
}

static void Close(vlc_object_t *object)
{
    auto *intf = reinterpret_cast<intf_thread_t *>(object);
    auto *sys = intf->p_sys;
    vlc_playlist_Lock(sys->playlist);
    vlc_player_RemoveListener(vlc_playlist_GetPlayer(sys->playlist), sys->listener);
    vlc_playlist_Unlock(sys->playlist);
    delete sys;
}

vlc_module_begin()
    set_description("Terrikon autoplay fixture")
    set_capability("interface", 0)
    set_callbacks(Open, Close)
    add_bool(terrikon::folderQueueOption, true, "Queue folder", nullptr)
vlc_module_end()
