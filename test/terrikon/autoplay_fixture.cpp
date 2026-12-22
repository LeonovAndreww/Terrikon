#include "config.h"
#include <vlc_common.h>
#include <vlc_interface.h>
#include <vlc_plugin.h>
#include <new>
#include "terrikon/autoplay_policy.hpp"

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
    vlc_playlist_Lock(list);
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
vlc_module_end()
