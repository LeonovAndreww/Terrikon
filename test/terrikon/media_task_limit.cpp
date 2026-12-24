/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/media_tools.hpp"
#include <QCoreApplication>
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

using namespace std::chrono_literals;
using namespace terrikon;

// Run the real admission limit and WorkerReply with deterministic local jobs.
static MediaTaskLimit limit;
bool terrikon::launchMediaTask(MediaTaskLane lane, std::function<void()> work)
{
    auto permit = limit.acquire(lane);
    if (!permit)
        return false;
    std::thread([permit = std::move(permit), work = std::move(work)] {
        if (permit.canStart())
            work();
    }).detach();
    return true;
}

static void waitUntil(auto ready)
{
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (!ready() && std::chrono::steady_clock::now() < deadline)
    {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(5ms);
    }
    assert(ready());
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QObject receiver;
    std::mutex lock;
    std::condition_variable signal;
    bool resume = false;
    std::atomic<int> started{0}, exited{0};
    int delivered = 0, refused = 0;
    for (int i = 0; i < 24; ++i)
        offThread(&receiver, [&] {
            ++started;
            std::unique_lock hold(lock);
            signal.wait(hold, [&] { return resume; });
            ++exited;
            return 1;
        }, [&](int result) { delivered += result; },
            MediaTaskLane::Background, [&] { ++refused; });

    waitUntil([&] { return started == 3 && refused == 21; });
    assert(delivered == 0);

    // An ordinary background request refused for capacity has no value.
    // The former overload published 0 as if this size lookup had succeeded.
    bool emptyResult = false;
    offThread(&receiver, [] { return 42; }, [&](int) { emptyResult = true; });
    const auto settle = std::chrono::steady_clock::now() + 300ms;
    while (std::chrono::steady_clock::now() < settle)
    {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(5ms);
    }
    if (emptyResult)
    {
        qCritical("A busy probe delivered a fake successful result");
        std::abort();
    }

    // Full background work does not prevent interactive clips.
    bool exported = false;
    offThread(&receiver, [] { return true; }, [&](bool result) { exported = result; }, MediaTaskLane::Clip);
    waitUntil([&] { return exported; });
    bool previewLoaded = false;
    offThread(&receiver, [] { return true; }, [&](bool result) { previewLoaded = result; },
              MediaTaskLane::Playback);
    waitUntil([&] { return previewLoaded; });

    auto closedView = std::make_unique<QObject>();
    std::atomic<bool> localStarted{false}, localExited{false};
    bool calledAfterClose = false;
    offThread(closedView.get(), [&] {
        localStarted = true;
        std::unique_lock hold(lock);
        signal.wait(hold, [&] { return resume; });
        localExited = true;
        return true;
    }, [&](bool) { calledAfterClose = true; }, MediaTaskLane::User);
    waitUntil([&] { return localStarted.load(); });
    closedView.reset();

    auto old = limit.acquire(MediaTaskLane::Drop);
    assert(old.canStart());
    limit.close();
    assert(!limit.acquire(MediaTaskLane::User));
    assert(!old.canStart());
    limit.open();
    assert(!old.canStart());
    assert(!limit.acquire(MediaTaskLane::Drop)); // Old work still counts toward the bound.

    int wanted = 1, received = 0, retriesExhausted = 0;
    std::atomic<int> lookupRuns{0};
    offThreadLatest(&receiver, [] { return 0; }, [&](int) { assert(false); },
                    MediaTaskLane::Background, [] { return true; },
                    [&] { ++retriesExhausted; });
    waitUntil([&] { return retriesExhausted != 0; });
    auto lookup = [&](int number) {
        offThreadLatest(&receiver, [&, number] { ++lookupRuns; return number; },
                        [&](int r) { received = r; }, MediaTaskLane::Background,
                        [&, number] { return wanted == number; });
        QCoreApplication::processEvents(); // Deliver the initial Busy.
    };
    lookup(1);
    wanted = 2;
    lookup(2);
    {
        std::lock_guard hold(lock);
        resume = true;
    }
    signal.notify_all();
    waitUntil([&] { return received == 2; });
    assert(lookupRuns == 1);
    waitUntil([&] { return exited == 3 && delivered == 3 && localExited; });
    QCoreApplication::processEvents();
    assert(!calledAfterClose);
    qInfo("24 requests: 3 background workers, 21 busy completions, clip lane unaffected");
}
