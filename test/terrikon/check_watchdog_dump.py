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
a = source.find("const bool dcompTimeout =", b)
if a < 0:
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
#include <string>
using namespace terrikon;
std::mutex lock;
std::condition_variable wake;
bool entered = false, releaseDump = false, recovered = false, observedDone = false;
struct Log {
    std::atomic_bool enabled{true}, stopping{false}, hangDumpsEnabled{true};
    std::atomic_bool dcompStartupTimeout{false};
    std::atomic<qint64> dcompWaitStarted{0};
    std::mutex dumpLock;
    QString base;
    void write(const QString &line, bool = false) {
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
int main(int argc, char **argv) {
    Log log;
    const std::string mode = argc == 1 ? "freeze" : argv[1];
    const bool startup = mode.find("startup") == 0;
    const bool suspend = mode == "startup-suspend";
    const bool allow = mode != "disabled" && mode != "startup-disabled";
    log.enabled = mode != "startup-journal-off";
    log.hangDumpsEnabled = allow;
    const bool skipHangDump = mode == "startup-wine-disabled";
    const bool expectDump = allow && log.enabled && !suspend && !skipHangDump;
    auto *d = &log;
    std::thread observer([&] {
''' + state + r'''
        // Simulate normal sampling, then a confirmed five-second stall and
        // a fresh GUI heartbeat while the synthetic dump remains blocked.
        for (qint64 tick = 1000; tick <= 7000; tick += 1000) {
            const qint64 now = suspend && tick >= 5000 ? tick + 3600000 : tick;
            const qint64 heartbeat = mode == "startup-beating" ? now - 100
                                   : startup ? 0 : (tick == 7000 ? 6900 : 1000);
            if (startup && tick == 1000 && mode != "startup-timeout-only")
                d->dcompWaitStarted = now;
            if (startup && tick == 6000) {
                d->dcompWaitStarted = 0;
                d->dcompStartupTimeout = true;
            }
            const auto state = watchdog.observe(now, heartbeat, d->enabled);
''' + body + r'''
            if (startup && tick == 5000 && expectDump && mode != "startup-timeout-only")
                assert(dumpTask.attempted());
        }
        {
            std::lock_guard<std::mutex> guard(lock);
            observedDone = true;
            wake.notify_all();
        }
    });
    bool success;
    {
        std::unique_lock<std::mutex> guard(lock);
        if (expectDump) {
            success = wake.wait_for(guard, std::chrono::seconds(2),
                                    [] { return entered; });
            if (!startup && success)
                success = wake.wait_for(guard, std::chrono::milliseconds(500),
                                        [] { return recovered; });
        } else {
            success = wake.wait_for(guard, std::chrono::seconds(2),
                                    [] { return observedDone || entered; })
                      && !entered && (startup || recovered);
        }
        releaseDump = true;
        wake.notify_all();
    }
    observer.join();
    if (!expectDump)
        success = success && !entered;
    if (!success)
        qCritical("Watchdog dump/recovery failed: %s", mode.c_str());
    return !success;
}
'''
with TemporaryDirectory() as temp:
    path = Path(temp)
    (path / "check.cpp").write_text(fixture)
    cflags = shlex.split(os.environ.get("QT_CFLAGS") or subprocess.check_output(["pkg-config", "--cflags", "Qt6Core"], text=True))
    libs = shlex.split(os.environ.get("QT_LIBS") or subprocess.check_output(["pkg-config", "--libs", "Qt6Core"], text=True))
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC", "-pthread", "-I"+str(qt), *cflags, str(path / "check.cpp"), *libs, "-o", str(path / "check")], check=True)
    for mode in ("freeze", "disabled", "startup", "startup-beating", "startup-timeout-only", "startup-disabled",
                 "startup-journal-off", "startup-suspend", "startup-wine-disabled"):
        subprocess.run([str(path / "check"), mode], check=True)
        print(f"{mode}: PASS")
