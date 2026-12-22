/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <vlc_common.h>
#include <vlc_media_library.h>
#include <QObject>
#include <functional>
#include <vector>
#include <cassert>

class MediaLib : public QObject
{
public:
    vlc_ml_event_callback_t *registerEventListener(void (*)(void *, const vlc_ml_event_t *), void *)
    {
        ++registered;
        return reinterpret_cast<vlc_ml_event_callback_t *>(this);
    }
    void unregisterEventListener(vlc_ml_event_callback_t *callback)
    {
        assert(callback == reinterpret_cast<vlc_ml_event_callback_t *>(this));
        ++unregistered;
    }
    template<class Context, class Work, class Deliver>
    quint64 runOnMLThread(const QObject *, Work, Deliver callback)
    {
        pending.emplace_back([callback] {
            Context result{};
            callback(1, result);
        });
        return 1;
    }
    template<class Work>
    quint64 runOnMLThread(const QObject *, Work, const char * = nullptr)
    {
        ++requests;
        return 1;
    }
    int registered = 0, unregistered = 0, requests = 0;
    std::vector<std::function<void()>> pending;
};
