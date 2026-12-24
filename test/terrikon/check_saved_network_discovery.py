#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the actual startup policy with an isolated ML API fixture."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(os.environ.get("NETWORK_DISCOVERY_REPO", Path(__file__).resolve().parents[2]))
source = (repo / "modules/gui/qt/medialibrary/medialib.cpp").read_text()
a = source.index("    m_runner = new ThreadRunner();", source.index("MediaLib::MediaLib("))
a = source.index("\n", a)
startup = source[a:source.index("\n}", a)]
a = source.index("void MediaLib::startNetworkDiscovery()")
explicit = source[a:source.index("\n}", a) + 2]
a = source.index("void MediaLib::reload()")
reload = source[a:source.index("\n}", a) + 2]
helper = ""
if "void enableDiscoveryForSavedRoots(" in source:
    a = source.index("void enableDiscoveryForSavedRoots(")
    helper = source[a:source.index("\n}", a) + 2]
fixture = r'''
#include <QCoreApplication>
#include <QThreadPool>
#include <QThread>
#include <atomic>
#include <cassert>
#include <functional>
struct vlc_medialibrary_t {
    bool saved = false, enabled = true;
    int status = 0;
    std::atomic_int queries{0}, releases{0}, reloads{0};
};
constexpr int VLC_SUCCESS = 0;
bool var_InheritBool(bool *enabled, const char *) { return *enabled; }
int vlc_ml_has_network_entry_points(vlc_medialibrary_t *ml, bool *out) {
    assert(QThread::currentThread() != QCoreApplication::instance()->thread());
    ++ml->queries;
    *out = ml->saved && ml->enabled;
    return ml->status;
}
int vlc_ml_defer_network_discovery(vlc_medialibrary_t *ml, bool defer) {
    assert(QThread::currentThread() != QCoreApplication::instance()->thread());
    assert(!defer);
    ++ml->releases;
    return 0;
}
int vlc_ml_reload_folder(vlc_medialibrary_t *ml, const char *) {
    ++ml->reloads;
    return 0;
}
''' + helper + r'''
struct MediaLib {
    bool preference;
    bool *m_intf = &preference;
    vlc_medialibrary_t *ml;
    QThreadPool pool;
    void runOnMLThread(MediaLib *, std::function<void(vlc_medialibrary_t *)> fn) {
        pool.start([this, fn = std::move(fn)] { fn(ml); });
    }
    MediaLib(bool enabled, vlc_medialibrary_t *fixture) : preference(enabled), ml(fixture) {
''' + startup + r'''
    }
    ~MediaLib() { pool.waitForDone(); }
    void startNetworkDiscovery();
    void reload();
};
''' + explicit + reload + r'''
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    for (bool enabled : {false, true})
        for (bool saved : {false, true})
            for (int status : {0, -1}) {
                vlc_medialibrary_t ml;
                ml.saved = saved;
                ml.enabled = enabled;
                ml.status = status;
                MediaLib model(enabled, &ml);
                model.pool.waitForDone();
                const int automatic = enabled && saved && status == VLC_SUCCESS;
                if (ml.queries != int(enabled) || ml.releases != automatic)
                    qFatal("Incorrect saved-root startup discovery decision");
                // Entering Browse keeps the existing explicit action even
                // if the automatic startup check was disabled or failed.
                model.startNetworkDiscovery();
                model.pool.waitForDone();
                assert(ml.releases == automatic + 1);
                model.reload();
                model.pool.waitForDone();
                assert(ml.reloads == 1 && ml.queries == int(enabled) + 1);
                assert(ml.releases == 2 * automatic + 1);
            }
}
'''
with TemporaryDirectory() as work:
    path = Path(work)
    (path / "test.cpp").write_text(fixture)
    cflags = shlex.split(os.environ.get("QT_CFLAGS") or subprocess.check_output(["pkg-config", "--cflags", "Qt6Core"], text=True))
    libs = shlex.split(os.environ.get("QT_LIBS") or subprocess.check_output(["pkg-config", "--libs", "Qt6Core"], text=True))
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC", "-DQT_USE_QSTRINGBUILDER", *cflags, str(path / "test.cpp"), *libs, "-o", str(path / "check")], check=True)
    subprocess.run([str(path / "check")], check=True)
