/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

namespace terrikon {

enum class MediaTaskStart { Started, Busy, Unavailable };

enum class MediaTaskLane { Background, Playback, Drop, User, Clip };

class MediaTaskLimit
{
    inline static constexpr std::array<unsigned, 5> capacity{3, 4, 2, 2, 2};

    struct State {
        std::mutex lock;
        std::array<unsigned, capacity.size()> active{};
        std::uint64_t generation = 0;
        bool accepting = true;
        std::shared_ptr<std::atomic_bool> ticket = std::make_shared<std::atomic_bool>(true);
    };

public:
    class Permit
    {
    public:
        Permit(Permit &&) = default;
        Permit &operator=(Permit &&) = delete;
        ~Permit()
        {
            if (m_state)
            {
                std::lock_guard guard(m_state->lock);
                --m_state->active[m_index];
            }
        }

        explicit operator bool() const { return bool(m_state); }
        bool canStart() const
        {
            if (!m_state)
                return false;
            std::lock_guard guard(m_state->lock);
            return m_state->accepting && m_generation == m_state->generation;
        }

    private:
        friend class MediaTaskLimit;
        Permit() = default;
        Permit(std::shared_ptr<State> state, std::size_t index, std::uint64_t generation)
            : m_state(std::move(state)), m_index(index), m_generation(generation) {}
        std::shared_ptr<State> m_state;
        std::size_t m_index = 0;
        std::uint64_t m_generation = 0;
    };

    Permit acquire(MediaTaskLane lane) const
    {
        const auto index = static_cast<std::size_t>(lane);
        std::lock_guard guard(m_state->lock);
        if (!m_state->accepting || m_state->active[index] == capacity[index])
            return {};
        ++m_state->active[index];
        return Permit{m_state, index, m_state->generation};
    }

    std::shared_ptr<const std::atomic_bool> ticket() const
    {
        std::lock_guard guard(m_state->lock);
        return m_state->ticket;
    }

    void close() const
    {
        std::lock_guard guard(m_state->lock);
        m_state->ticket->store(false);
        m_state->accepting = false;
        ++m_state->generation;
    }

    void open() const
    {
        std::lock_guard guard(m_state->lock);
        if (!m_state->accepting)
            m_state->ticket = std::make_shared<std::atomic_bool>(true);
        m_state->accepting = true;
    }

private:
    const std::shared_ptr<State> m_state = std::make_shared<State>();
};

MediaTaskStart tryLaunchMediaTask(MediaTaskLane lane, std::function<void()> work);
bool launchMediaTask(MediaTaskLane lane, std::function<void()> work);
std::shared_ptr<const std::atomic_bool> mediaTaskTicket();
void openMediaTasks();
void closeMediaTasks();

}
