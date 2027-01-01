#!/usr/bin/env python3
"""An idle callback during shutdown must keep its logger and start no new thread."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SOURCE = (Path(__file__).resolve().parents[2]
          / "modules/misc/medialibrary/medialibrary.cpp").read_text()


def function(declaration):
    start = SOURCE.index(declaration + "\n{")
    opening = end = SOURCE.index("{", start)
    depth = 1
    while depth:
        end += 1
        depth += (SOURCE[end] == "{") - (SOURCE[end] == "}")
    assert end > opening
    return SOURCE[start:end + 1]


PREFIX = r"""
#include <atomic>
#include <cassert>
#include <functional>
#include <memory>

using vlc_thread_t = int;
static bool closing;
static unsigned threads, joined;
static int vlc_clone(vlc_thread_t *thread, void *(*)(void *), void *)
{
    // The members that the thread uses are being destroyed
    assert(!closing);
    *thread = ++threads;
    return 0;
}
static void vlc_join(vlc_thread_t thread, void **)
{
    assert(thread && !joined);
    ++joined;
}

namespace vlc { namespace threads {
struct mutex { bool alive = true; ~mutex() { alive = false; } };
struct mutex_locker { mutex_locker(mutex &m) { assert(m.alive); } };
} }

struct Library {
    std::function<void()> idle;
    ~Library() { idle(); }
};

struct Logger {
    bool attached = true;
    void detach() { attached = false; }
};

class MediaLibrary {
public:
    ~MediaLibrary();
    void startForgettingGone();
    static void *forgetGoneExternalMedia(void *) { return nullptr; }
    std::shared_ptr<Logger> m_logger = std::make_shared<Logger>();
    std::unique_ptr<Library> m_ml{new Library};
    vlc::threads::mutex m_mutex;
    std::atomic<bool> m_closing{false};
    std::atomic<bool> m_goneWanted{false};
    vlc_thread_t m_goneThread;
    bool m_goneStarted = false;
    std::atomic<bool> m_goneRunning{false};
};
"""

MAIN = r"""
int main()
{
    for (const bool started : {false, true})
    {
        threads = joined = 0;
        closing = false;
        auto library = new MediaLibrary;
        auto logger = library->m_logger;
        library->m_ml->idle = [library, logger] {
            assert(logger->attached);
            library->startForgettingGone();
        };
        if (started)
            library->startForgettingGone();
        library->m_goneRunning = false;
        closing = true;
        delete library;
        assert(!logger->attached);
        assert(threads == started && joined == started);
    }
}
"""

with tempfile.TemporaryDirectory() as directory:
    test = Path(directory) / "closing.cpp"
    test.write_text("\n".join([PREFIX, function("void MediaLibrary::startForgettingGone()"),
                               function("MediaLibrary::~MediaLibrary()"), MAIN]))
    runner = test.with_suffix("")
    subprocess.run(shlex.split(os.environ.get("CXX", "c++"))
                   + ["-std=c++17", "-Wall", "-Wextra", str(test), "-o", str(runner)], check=True)
    subprocess.run([str(runner)], check=True)
