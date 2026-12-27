// SPDX-License-Identifier: GPL-2.0-or-later
#include <QCoreApplication>
#include <QThread>
#include <QThreadStorage>

#include <windows.h>

#include <atomic>
#include <cstdio>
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

int runProbe(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QThread *const mainThread = QThread::currentThread();
    std::atomic<int> finished{0};
    std::atomic<int> destroyed{0};
    std::atomic<int> storageDestroyed{0};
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

        QThread *const thread = QThread::currentThread();
        adopted = thread && thread != mainThread && thread == QThread::currentThread();
        if (!adopted)
            return;

        QObject::connect(thread, &QThread::finished, [&] { ++finished; });
        QObject::connect(thread, &QObject::destroyed, [&] { ++destroyed; });
        storage.setLocalData(new Token{storageDestroyed});
        std::puts("worker: returning normally");
        std::fflush(stdout);
    });

    worker.join();
    if (!nativeThread)
    {
        std::fputs("FAIL: could not duplicate the worker handle\n", stderr);
        return 1;
    }
    const DWORD wait = WaitForSingleObject(nativeThread, INFINITE);
    CloseHandle(nativeThread);
    if (wait != WAIT_OBJECT_0)
    {
        std::fputs("FAIL: could not wait for native thread teardown\n", stderr);
        return 1;
    }

    const int f = finished.load();
    const int d = destroyed.load();
    const int s = storageDestroyed.load();
    const bool passed = adopted && f == 1 && d == 1 && s == 1;
    std::printf("%s: adopted=%d finished=%d destroyed=%d TLS destructor=%d\n",
                passed ? "PASS" : "FAIL", int(adopted), f, d, s);
    return passed ? 0 : 1;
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
