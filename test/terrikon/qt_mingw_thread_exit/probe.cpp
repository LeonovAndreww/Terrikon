// SPDX-License-Identifier: GPL-2.0-or-later
#include <QCoreApplication>
#include <QThread>
#include <QThreadStorage>

#include <windows.h>

#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#ifdef PROBE_TERRIKON_TLS_ORDER
# include "../../../modules/gui/qt/terrikon/mingw_tls_order.hpp"
#endif

namespace {

struct Token
{
    std::atomic<int> &destroyed;
    ~Token() { ++destroyed; }
};

thread_local bool threadMarker = false;

bool checkThreadExit(QCoreApplication &app)
{
    QThread *const mainThread = app.thread();
    std::atomic<int> finished{0};
    std::atomic<int> destroyed{0};
    std::atomic<int> storageDestroyed{0};
    std::atomic<bool> markerIntact{false};
    QThreadStorage<Token *> storage;
    HANDLE nativeThread = nullptr;
    bool adopted = false;

    std::thread worker([&] {
        // Join the actual Windows thread as well as std::thread, so that
        // the checks cannot race DLL_THREAD_DETACH on the POSIX runtime.
        const HANDLE process = GetCurrentProcess();
        if (!DuplicateHandle(process, GetCurrentThread(), process, &nativeThread,
                             SYNCHRONIZE, FALSE, 0))
            return;

        // Initialize emulated TLS before Qt registers its thread cleanup.
        threadMarker = true;
        QThread *const thread = QThread::currentThread();
        adopted = thread && thread != mainThread && thread == QThread::currentThread();
        if (!adopted)
            return;

        // A connection with the adopted thread as its own context holds a
        // reference to its QThreadData and can keep the thread object alive.
        QObject::connect(thread, &QThread::finished, &app, [&] {
            markerIntact = threadMarker;
            ++finished;
        }, Qt::DirectConnection);
        QObject::connect(thread, &QObject::destroyed, &app, [&] { ++destroyed; },
                         Qt::DirectConnection);
        storage.setLocalData(new Token{storageDestroyed});
    });

    worker.join();
    if (!nativeThread)
    {
        std::fputs("FAIL: could not duplicate the worker handle\n", stderr);
        return false;
    }
    const DWORD wait = WaitForSingleObject(nativeThread, INFINITE);
    CloseHandle(nativeThread);
    if (wait != WAIT_OBJECT_0)
    {
        std::fputs("FAIL: could not wait for native thread teardown\n", stderr);
        return false;
    }

    const int f = finished.load();
    const int d = destroyed.load();
    const int s = storageDestroyed.load();
    const bool marker = markerIntact.load();
    const bool passed = adopted && f == 1 && d == 1 && s == 1 && marker;
    if (!passed)
        std::fprintf(stderr, "FAIL: adopted=%d finished=%d destroyed=%d TLS destructor=%d marker=%d\n",
                     int(adopted), f, d, s, int(marker));
    return passed;
}

int runProbe(int argc, char **argv)
{
    unsigned iterations = 1;
    if (const char *value = std::getenv("TERRIKON_TLS_PROBE_ITERATIONS"))
    {
        const char *end = value + std::strlen(value);
        const auto parsed = std::from_chars(value, end, iterations);
        if (parsed.ec != std::errc{} || parsed.ptr != end || iterations == 0)
        {
            std::fputs("TERRIKON_TLS_PROBE_ITERATIONS must be a positive integer\n", stderr);
            return 2;
        }
    }

    QCoreApplication app(argc, argv);
    for (unsigned completed = 0; completed < iterations; ++completed)
        if (!checkThreadExit(app))
        {
            std::fprintf(stderr, "Thread exit failed at iteration %u of %u\n",
                         completed + 1, iterations);
            return 1;
        }

    std::printf("PASS: %u adopted thread exits with intact TLS and one of each Qt cleanup callback\n",
                iterations);
    return 0;
}

}

#ifdef PROBE_DLL
extern "C" __declspec(dllexport) int terrikon_qt_thread_exit_probe()
{
    char name[] = "qt_thread_exit_probe";
    char *argv[] = {name, nullptr};
    return runProbe(1, argv);
}
#else
int main(int argc, char **argv)
{
    return runProbe(argc, argv);
}
#endif
