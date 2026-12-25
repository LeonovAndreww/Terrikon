/*****************************************************************************
 * media_task_limit.cpp: shared background media task admission
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "qt.hpp"
#include "media_tools.hpp"
#include "media_helper_process.hpp"

#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

#ifdef _WIN32
# include <windows.h>
#endif

namespace terrikon {

void keepPluginLoaded()
{
#ifdef _WIN32
    static std::once_flag once;
    std::call_once(once, [] {
        HMODULE self;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&keepPluginLoaded), &self);
    });
#endif
}

namespace {

const MediaTaskLimit &mediaTaskLimit()
{
    static const MediaTaskLimit limit;
    return limit;
}

}

std::shared_ptr<const std::atomic_bool> mediaTaskTicket()
{
    return mediaTaskLimit().ticket();
}

void openMediaTasks()
{
    openMediaHelpers();
    mediaTaskLimit().open();
    LatestMediaTaskQueue::open();
}

void closeMediaTasks()
{
    closeMediaHelpers();
    LatestMediaTaskQueue::close();
    mediaTaskLimit().close();
}

MediaTaskStart tryLaunchMediaTask(MediaTaskLane lane, std::function<void()> work)
{
    auto permit = mediaTaskLimit().acquire(lane);
    if (!permit)
        return MediaTaskStart::Busy;

    keepPluginLoaded();
    try
    {
        std::thread([permit = std::move(permit), work = std::move(work)]() mutable {
            {
                auto active = std::move(permit);
                if (active.canStart())
                    work();
            } // Return the permit before posting a capacity wakeup.
            LatestMediaTaskQueue::slotReleased();
        }).detach();
    }
    catch (const std::system_error &)
    {
        return MediaTaskStart::Unavailable;
    }
    return MediaTaskStart::Started;
}

bool launchMediaTask(MediaTaskLane lane, std::function<void()> work)
{
    return tryLaunchMediaTask(lane, std::move(work)) == MediaTaskStart::Started;
}

QString mediaTasksBusyText()
{
    return qtr("Too many media tasks are running. Try again shortly.");
}

}
