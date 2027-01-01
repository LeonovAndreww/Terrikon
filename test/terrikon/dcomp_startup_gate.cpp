// SPDX-License-Identifier: GPL-2.0-or-later
#include "maininterface/dcomp_startup_gate.hpp"

#include <cassert>
#include <future>
#include <thread>

using Gate = vlc::DcompStartupGate;
using namespace std::chrono_literals;

int main()
{
    // Simulate a stalled GUI/driver operation before readiness can be
    // published. The provider must return even while that operation blocks.
    Gate gate;
    std::promise<void> entered, release;
    auto unblock = release.get_future();
    std::thread graphics([&] {
        assert(gate.state() == Gate::State::Pending);
        entered.set_value();
        unblock.wait();
        assert(gate.ready());
    });
    entered.get_future().wait();
    const auto start = std::chrono::steady_clock::now();
    assert(gate.waitFor(50ms) == Gate::Result::Timeout);
    assert(std::chrono::steady_clock::now() - start < 1s);
    // A timeout does not poison a slow but otherwise working scene graph.
    assert(gate.state() == Gate::State::Pending);
    release.set_value();
    graphics.join();
    assert(gate.waitFor(0ms) == Gate::Result::Ready);

    // Shutdown/scene graph error wakes every waiter and rejects a late
    // completion from a graphics operation already in progress.
    Gate failing;
    auto first = std::async(std::launch::async, [&] { return failing.waitFor(5s); });
    auto second = std::async(std::launch::async, [&] { return failing.waitFor(5s); });
    failing.fail();
    assert(first.wait_for(1s) == std::future_status::ready);
    assert(second.wait_for(1s) == std::future_status::ready);
    assert(first.get() == Gate::Result::Failed && second.get() == Gate::Result::Failed);
    assert(!failing.ready());
    assert(failing.waitFor(0ms) == Gate::Result::Failed);

    // A successful result is visible to all waiters and later teardown
    // changes that result to failure.
    Gate success;
    auto waiting = std::async(std::launch::async, [&] { return success.waitFor(5s); });
    assert(success.ready());
    assert(waiting.wait_for(1s) == std::future_status::ready);
    assert(waiting.get() == Gate::Result::Ready);
    success.fail();
    assert(success.waitFor(0ms) == Gate::Result::Failed);
}
