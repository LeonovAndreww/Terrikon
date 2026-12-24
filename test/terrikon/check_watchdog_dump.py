#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Test the actual watchdog's freeze/recovery path against a delayed dump."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[2]
src = Path(os.environ.get("WATCHDOG_REPO", repo))
qt = src / "modules/gui/qt"
source = (qt / "terrikon/diagnostics.cpp").read_text()
a = source.index("journal::Watchdog watchdog;")
b = source.index("for (;;)", a)
state = source[a:b].replace("#ifdef _WIN32", "").replace("#endif", "")
a = source.index("if (state.event == journal::Watchdog::Event::Frozen)", b)
b = source.index("\n        }\n    });", a)
body = source[a:b].replace("#ifdef _WIN32", "").replace("#endif", "")
fixture = r'''
#include "terrikon/diagnostics_journal.hpp"
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
using namespace terrikon;
std::mutex lock;
std::condition_variable wake;
bool entered = false, releaseDump = false, recovered = false;
struct Log {
    std::atomic_bool enabled{true}, stopping{false}, hangDumpsEnabled{true};
    std::mutex dumpLock;
    QString base;
    void write(const QString &line) {
        std::lock_guard<std::mutex> guard(lock);
        if (line.startsWith(QStringLiteral("responding again"))) {
            recovered = true;
            wake.notify_all();
        }
    }
};
QString writeDump(const QString &) {
    std::unique_lock<std::mutex> guard(lock);
    entered = true;
    wake.notify_all();
    wake.wait(guard, [] { return releaseDump; });
    return QStringLiteral("fixture");
}
int main(int argc, char **) {
    Log log;
    const bool allow = argc == 1;
    log.hangDumpsEnabled = allow;
    auto *d = &log;
    const bool skipHangDump = false;
    std::thread observer([&] {
''' + state + r'''
        // Simulate normal sampling, then a confirmed five-second stall and
        // a fresh GUI heartbeat while the synthetic dump remains blocked.
        for (qint64 now = 1000; now <= 7000; now += 1000) {
            const qint64 heartbeat = now == 7000 ? 6900 : 1000;
            const auto state = watchdog.observe(now, heartbeat, true);
''' + body + r'''
        }
    });
    bool success;
    {
        std::unique_lock<std::mutex> guard(lock);
        if (allow) {
            assert(wake.wait_for(guard, std::chrono::seconds(2), [] { return entered; }));
            success = wake.wait_for(guard, std::chrono::milliseconds(500), [] { return recovered; });
        } else {
            assert(wake.wait_for(guard, std::chrono::seconds(2), [] { return entered || recovered; }));
            success = recovered && !entered;
        }
        releaseDump = true;
        wake.notify_all();
    }
    observer.join();
    if (!allow)
        success = recovered && !entered;
    if (!success)
        qCritical(allow ? "Watchdog lost the recovery while the dump was pending"
                        : "Disabled hang dumps still invoke the dump callback");
    return !success;
}
'''
with TemporaryDirectory() as temp:
    path = Path(temp)
    (path / "check.cpp").write_text(fixture)
    cflags = shlex.split(os.environ.get("QT_CFLAGS") or subprocess.check_output(["pkg-config", "--cflags", "Qt6Core"], text=True))
    libs = shlex.split(os.environ.get("QT_LIBS") or subprocess.check_output(["pkg-config", "--libs", "Qt6Core"], text=True))
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC", "-pthread", "-I"+str(qt), *cflags, str(path / "check.cpp"), *libs, "-o", str(path / "check")], check=True)
    subprocess.run([str(path / "check")], check=True)
    subprocess.run([str(path / "check"), "disabled"], check=True)
