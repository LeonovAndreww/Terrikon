// SPDX-License-Identifier: GPL-2.0-or-later
#include "network_prefetch.hpp"

#include <vlc_configuration.h>
#include <vlc_url.h>
#include <vlc_variables.h>
#include <memory>

#ifdef _WIN32
# include <windows.h>
#endif

namespace terrikon
{

void addNetworkPrefetchOptions(input_item_t *item, bool remote, bool automaticFilter,
                               bool defaultBuffer)
{
    if (!remote || !automaticFilter)
        return;

    bool otherFilter = false;
    bool otherBuffer = false;
    bool trustedFilter = false;
    bool trustedBuffer = false;
    {
        vlc_mutex_locker lock(&item->lock);
        for (int i = 0; i < item->i_options; ++i)
        {
            std::string_view option(item->ppsz_options[i]);
            if (!option.empty() && option.front() == ':')
                option.remove_prefix(1);
            const auto key = option.substr(0, option.find('='));
            const bool trusted = item->optflagv[i] & VLC_INPUT_OPTION_TRUSTED;
            if (key == "stream-filter")
            {
                otherFilter |= option != "stream-filter=prefetch";
                trustedFilter |= trusted && option == "stream-filter=prefetch";
            }
            else if (key == "prefetch-buffer-size")
            {
                otherBuffer |= option != "prefetch-buffer-size=131072";
                trustedBuffer |= trusted && option == "prefetch-buffer-size=131072";
            }
        }
    }
    if (otherFilter)
        return;

    // Old M3U/JSON snapshots had no provenance. Keep identical option
    // strings as untrusted; only rederive these exact constants from the
    // current drive policy. Never promote a saved option or its value.
    constexpr unsigned generated = VLC_INPUT_OPTION_TRUSTED
                                 | VLC_INPUT_OPTION_TERRIKON_NETWORK_PREFETCH;
    if (!trustedFilter
        && input_item_AddOption(item, ":stream-filter=prefetch", generated) != VLC_SUCCESS)
        return;
    if (defaultBuffer && !otherBuffer && !trustedBuffer)
        input_item_AddOption(item, ":prefetch-buffer-size=131072", generated);
}

void readAheadOnNetworkDrive(vlc_object_t *prefs, input_item_t *item)
{
#ifdef _WIN32
    if (!prefs || !item)
        return;
    const std::unique_ptr<char, decltype(&free)> uri(input_item_GetURI(item), free);
    if (!uri || std::string_view(uri.get()).substr(0, 5) != "file:")
        return;
    const std::unique_ptr<char, decltype(&free)> path(vlc_uri2path(uri.get()), free);
    if (!path || !isNetworkDrivePath(path.get(), [](char drive) {
            const wchar_t root[] = {static_cast<wchar_t>(drive), L':', L'\\', 0};
            return GetDriveTypeW(root) == DRIVE_REMOTE;
        }))
        return;

    const auto *buffer = config_FindConfig("prefetch-buffer-size");
    if (!buffer)
        return; // filter not built
    const std::unique_ptr<char, decltype(&free)> filter(var_InheritString(prefs, "stream-filter"), free);
    auto *instance = VLC_OBJECT(vlc_object_instance(prefs));
    const bool automaticFilter = (!filter || !*filter.get()) && !var_Type(instance, "stream-filter");
    const bool defaultBuffer = !var_Type(instance, "prefetch-buffer-size")
        && var_InheritInteger(prefs, "prefetch-buffer-size") == buffer->orig.i;
    addNetworkPrefetchOptions(item, true, automaticFilter, defaultBuffer);
#else
    VLC_UNUSED(prefs);
    VLC_UNUSED(item);
#endif
}

}
