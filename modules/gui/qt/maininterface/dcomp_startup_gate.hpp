// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace vlc {

// The mutex protects only the readiness state. In particular, no graphics,
// COM or GUI operations may run with it held.
class DcompStartupGate
{
public:
    enum class State { Pending, Ready, Failed };
    enum class Result { Ready, Failed, Timeout };

    State state() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_state;
    }

    bool ready()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_state == State::Failed)
            return false;
        m_state = State::Ready;
        m_changed.notify_all();
        return true;
    }

    void fail()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_state = State::Failed;
        m_changed.notify_all();
    }

    Result waitFor(std::chrono::milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (!m_changed.wait_for(lock, timeout, [this] {
                return m_state != State::Pending;
            }))
            return Result::Timeout;

        return m_state == State::Ready ? Result::Ready : Result::Failed;
    }

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    State m_state = State::Pending;
};

}
