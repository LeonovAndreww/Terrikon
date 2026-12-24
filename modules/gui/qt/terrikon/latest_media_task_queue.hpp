/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "media_task_limit.hpp"
#include <QCoreApplication>
#include <QObject>
#include <QPointer>
#include <array>
#include <list>
#include <algorithm>
#include <atomic>

namespace terrikon {

enum class MediaTaskScope {
    EncoderProbe, SourceSize, ClipSample, Waveform, Thumbnail,
    FolderQueue, PreviewDiagnosis, Marks, Lyrics,
    FFmpegVerification, YtdlpVerification
};

// GUI-owned pending requests. Worker threads only post a coalesced wakeup
// through the lifetime lock; no worker evaluates a GUI object predicate.
class LatestMediaTaskQueue final : public QObject
{
public:
    using Token = std::shared_ptr<std::atomic_bool>;
private:
    struct Notice {
        std::mutex lock;
        LatestMediaTaskQueue *receiver = nullptr;
        bool posted = false;
        bool accepting = true;
    };
    static Notice &notice()
    {
        static Notice state;
        return state;
    }
    struct Request {
        QPointer<QObject> context;
        MediaTaskScope scope;
        MediaTaskLane lane;
        std::function<bool()> current;
        std::function<MediaTaskStart(const Token &)> start;
        Token token;
        std::function<void()> unavailable;
        QMetaObject::Connection destroyed;
    };

public:
    static void submit(QObject *context, MediaTaskScope scope, MediaTaskLane lane,
                       std::function<bool()> current,
                       std::function<MediaTaskStart(const Token &)> start,
                       std::function<void()> unavailable)
    {
        if (!context || !current())
            return;
        LatestMediaTaskQueue *queue;
        {
            auto &state = notice();
            std::lock_guard guard(state.lock);
            if (!state.accepting)
                return;
            if (!state.receiver)
                state.receiver = new LatestMediaTaskQueue(QCoreApplication::instance());
            queue = state.receiver;
        }
        queue->enqueue({context, scope, lane, std::move(current), std::move(start),
                        std::make_shared<std::atomic_bool>(true), std::move(unavailable), {}});
    }

    static void slotReleased()
    {
        auto &state = notice();
        std::lock_guard guard(state.lock);
        if (!state.accepting || !state.receiver || state.posted)
            return;
        state.posted = true;
        auto *queue = state.receiver;
        QMetaObject::invokeMethod(queue, [queue] {
            {
                auto &state = notice();
                std::lock_guard guard(state.lock);
                state.posted = false;
                if (!state.accepting)
                    return;
            }
            queue->m_blocked.fill(false);
            queue->drain();
        }, Qt::QueuedConnection);
    }

    static void open()
    {
        auto &state = notice();
        std::lock_guard guard(state.lock);
        state.accepting = true;
    }

    static void close()
    {
        LatestMediaTaskQueue *queue;
        {
            auto &state = notice();
            std::lock_guard guard(state.lock);
            state.accepting = false;
            queue = state.receiver;
        }
        if (queue)
            queue->clear();
    }

private:
    explicit LatestMediaTaskQueue(QObject *parent) : QObject(parent) {}
    ~LatestMediaTaskQueue() override
    {
        auto &state = notice();
        {
            std::lock_guard guard(state.lock);
            state.receiver = nullptr;
            state.posted = false;
        }
        clear();
    }

    using Iterator = std::list<Request>::iterator;
    Iterator erase(Iterator item)
    {
        QObject::disconnect(item->destroyed);
        return m_pending.erase(item);
    }
    void clear()
    {
        for (const auto &key : m_latest)
            if (const auto token = key.token.lock())
                *token = false;
        m_latest.clear();
        m_blocked.fill(false);
        while (!m_pending.empty())
            erase(m_pending.begin());
    }

    void enqueue(Request request)
    {
        // The token also prevents a superseded admitted job from beginning
        // on its worker if it has not begun yet. Never call its predicate
        // from there: it belongs to the GUI.
        for (auto it = m_latest.begin(); it != m_latest.end();)
        {
            const auto token = it->token.lock();
            if (!token || !it->context || (it->context == request.context && it->scope == request.scope))
            {
                if (token)
                    *token = false;
                it = m_latest.erase(it);
            }
            else
                ++it;
        }
        m_latest.push_back({request.context, request.scope, request.token});

        // Drop retired contexts and superseded requests, while preserving
        // the position of a live scope already waiting its turn.
        for (auto it = m_pending.begin(); it != m_pending.end();)
        {
            if (it->context == request.context && it->scope == request.scope)
            {
                request.destroyed = it->destroyed;
                *it = std::move(request);
                drain();
                return;
            }
            if (!it->context || !it->current())
                it = erase(it);
            else
                ++it;
        }

        constexpr unsigned maxPendingPerLane = 128;
        if (std::count_if(m_pending.begin(), m_pending.end(), [&](const Request &item) {
                return item.lane == request.lane;
            }) >= maxPendingPerLane)
        {
            if (request.unavailable)
                request.unavailable();
            return;
        }
        QObject *key = request.context.data();
        request.destroyed = QObject::connect(key, &QObject::destroyed, this, [this, key] {
            for (auto it = m_pending.begin(); it != m_pending.end();)
                if (!it->context || it->context == key)
                    it = erase(it);
                else
                    ++it;
        });
        m_pending.push_back(std::move(request));
        drain();
    }

    void drain()
    {
        if (m_draining)
            return;
        m_draining = true;
        std::list<Request> unavailable;
        for (auto it = m_pending.begin(); it != m_pending.end();)
        {
            if (!it->context || !it->current())
            {
                it = erase(it);
                continue;
            }
            auto &blocked = m_blocked[static_cast<std::size_t>(it->lane)];
            if (blocked)
            {
                ++it;
                continue;
            }
            const auto result = it->start(it->token);
            if (result == MediaTaskStart::Busy)
            {
                blocked = true;
                ++it;
            }
            else
            {
                if (result == MediaTaskStart::Unavailable)
                    unavailable.push_back(*it);
                it = erase(it);
            }
        }
        m_draining = false;
        for (const auto &item : unavailable)
            if (item.context && item.current() && item.unavailable)
                item.unavailable();
    }

    struct Latest {
        QPointer<QObject> context;
        MediaTaskScope scope;
        std::weak_ptr<std::atomic_bool> token;
    };
    std::list<Latest> m_latest;
    std::list<Request> m_pending;
    std::array<bool, 5> m_blocked{};
    bool m_draining = false;
};
}
