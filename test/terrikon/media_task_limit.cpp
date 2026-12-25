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
std::shared_ptr<const std::atomic_bool> terrikon::mediaTaskTicket()
{
    return limit.ticket();
}

static std::atomic<int> admissions{0};
#if __has_include("terrikon/latest_media_task_queue.hpp")
#define HAS_LATEST_QUEUE 1
static std::atomic_bool holdNextStart{false}, releaseStart{false};
static std::atomic_int waitingStart{0}, returnedStart{0};
MediaTaskStart terrikon::tryLaunchMediaTask(MediaTaskLane lane, std::function<void()> work)
{
    ++admissions;
    auto permit = limit.acquire(lane);
    if (!permit)
        return MediaTaskStart::Busy;
    const bool held = holdNextStart.exchange(false);
    std::thread([permit = std::move(permit), work = std::move(work), held]() mutable {
        if (held)
        {
            ++waitingStart;
            while (!releaseStart)
                std::this_thread::sleep_for(1ms);
        }
        {
            auto active = std::move(permit);
            if (active.canStart())
                work();
        }
        LatestMediaTaskQueue::slotReleased();
        if (held)
            ++returnedStart;
    }).detach();
    return MediaTaskStart::Started;
}
bool terrikon::launchMediaTask(MediaTaskLane lane, std::function<void()> work)
{
    return tryLaunchMediaTask(lane, std::move(work)) == MediaTaskStart::Started;
}
#else
enum class MediaTaskScope { SourceSize, Marks };
bool terrikon::launchMediaTask(MediaTaskLane lane, std::function<void()> work)
{
    ++admissions;
    auto permit = limit.acquire(lane);
    if (!permit)
        return false;
    std::thread([permit = std::move(permit), work = std::move(work)] {
        if (permit.canStart())
            work();
    }).detach();
    return true;
}
#endif

template<class Work, class Done, class Current>
void latest(QObject *context, MediaTaskScope scope, Work work, Done done,
            MediaTaskLane lane, Current current, std::function<void()> unavailable = {})
{
#ifdef HAS_LATEST_QUEUE
    offThreadLatest(context, scope, work, done, lane, current, unavailable);
#else
    (void)scope;
    offThreadLatest(context, work, done, lane, current, unavailable);
#endif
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

    MediaTaskLimit generationLimit;
    auto old = generationLimit.acquire(MediaTaskLane::Drop);
    assert(old.canStart());
    generationLimit.close();
    assert(!generationLimit.acquire(MediaTaskLane::User));
    assert(!old.canStart());
    generationLimit.open();
    assert(!old.canStart());
    auto second = generationLimit.acquire(MediaTaskLane::Drop);
    assert(second.canStart());
    assert(!generationLimit.acquire(MediaTaskLane::Drop)); // Old work still counts toward the bound.

    int wanted = 1, received = 0, independent = 0, refusedLatest = 0;
    std::atomic<int> lookupRuns{0}, destroyedRuns{0}, staleRuns{0};
    auto lookup = [&](int number) {
        latest(&receiver, MediaTaskScope::SourceSize,
               [&, number] { ++lookupRuns; return number; },
               [&](int r) { received = r; }, MediaTaskLane::Background,
               [&, number] { return wanted == number; }, [&] { ++refusedLatest; });
    };
    lookup(1);
    latest(&receiver, MediaTaskScope::Marks, [] { return 42; },
           [&](int r) { independent = r; }, MediaTaskLane::Background,
           [] { return true; }, [&] { ++refusedLatest; });
    auto destroyed = std::make_unique<QObject>();
    latest(destroyed.get(), MediaTaskScope::Marks, [&] { ++destroyedRuns; return 1; },
           [](int) { assert(false); }, MediaTaskLane::Background, [] { return true; });
    destroyed.reset();
    QObject stale;
    bool staleCurrent = true;
    latest(&stale, MediaTaskScope::Marks, [&] { ++staleRuns; return 1; },
           [](int) { assert(false); }, MediaTaskLane::Background, [&] { return staleCurrent; });
    staleCurrent = false;
    // Saturation lasts well beyond the former retry window.
    const auto blockedUntil = std::chrono::steady_clock::now() + 1200ms;
    while (std::chrono::steady_clock::now() < blockedUntil)
    {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(5ms);
    }
    if (refusedLatest)
        qCritical("Latest requests were dropped while real capacity remained busy");
    assert(refusedLatest == 0);
    const int beforeBurst = admissions;
    for (int number = 2; number <= 100; ++number)
    {
        wanted = number;
        lookup(number);
    }
    assert(lookupRuns == 0 && independent == 0);
#ifdef HAS_LATEST_QUEUE
    assert(admissions == beforeBurst); // No admission polling in a blocked lane.
#else
    (void)beforeBurst;
#endif
    {
        std::lock_guard hold(lock);
        resume = true;
    }
    signal.notify_all();
    waitUntil([&] { return received == 100 && independent == 42; });
    assert(lookupRuns == 1 && destroyedRuns == 0 && staleRuns == 0);
    waitUntil([&] { return exited == 3 && delivered == 3 && localExited; });
    QCoreApplication::processEvents();
    assert(!calledAfterClose);
#ifdef HAS_LATEST_QUEUE
    // An admitted request that has not begun is superseded before work.
    holdNextStart = true;
    int result = 0;
    std::atomic<int> obsolete{0};
    latest(&receiver, MediaTaskScope::SourceSize, [&] { ++obsolete; return 1; },
           [&](int v) { result = v; }, MediaTaskLane::User, [] { return true; });
    waitUntil([] { return waitingStart == 1; });
    latest(&receiver, MediaTaskScope::SourceSize, [] { return 2; },
           [&](int v) { result = v; }, MediaTaskLane::User, [] { return true; });
    waitUntil([&] { return result == 2; });
    releaseStart = true;
    waitUntil([] { return returnedStart == 1; });
    QCoreApplication::processEvents();
    assert(obsolete == 0 && result == 2);

    // Closing an interface discards a pending request, even after reopen.
    {
        auto first = limit.acquire(MediaTaskLane::User);
        auto second = limit.acquire(MediaTaskLane::User);
        assert(first && second);
        latest(&receiver, MediaTaskScope::Marks, [&] { ++obsolete; return 3; },
               [&](int v) { result = v; }, MediaTaskLane::User, [] { return true; });
        LatestMediaTaskQueue::close();
        limit.close();
    }
    limit.open();
    LatestMediaTaskQueue::open();
    LatestMediaTaskQueue::slotReleased();
    latest(&receiver, MediaTaskScope::SourceSize, [] { return 4; },
           [&](int v) { result = v; }, MediaTaskLane::User, [] { return true; });
    waitUntil([&] { return result == 4; });
    assert(obsolete == 0);
#endif
    // An ordinary worker can finish after interface shutdown while the
    // owning QObject still exists. Reopen must not revive that result.
    std::atomic_bool blocked{false}, release{false}, left{false};
    bool staleReply = false;
    offThread(&receiver, [&] {
        blocked = true;
        while (!release)
            std::this_thread::sleep_for(1ms);
        left = true;
        return 7;
    }, [&](int) { staleReply = true; }, MediaTaskLane::User);
    waitUntil([&] { return blocked.load(); });
    limit.close();
    limit.open();
    release = true;
    waitUntil([&] { return left.load(); });
    const auto staleDeadline = std::chrono::steady_clock::now() + 200ms;
    while (std::chrono::steady_clock::now() < staleDeadline)
    {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(5ms);
    }
    assert(!staleReply);

    qInfo("24 requests: 3 background workers, 21 busy completions, clip lane unaffected");
}
