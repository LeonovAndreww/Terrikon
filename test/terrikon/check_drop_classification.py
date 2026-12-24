#!/usr/bin/env python3
"""Production drop admission/reply and classifier callback via Qt's event loop."""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
qt = root / "modules/gui/qt/terrikon"
source = (qt / "media_folders.cpp").read_text()
start = source.index("void MediaFolders::classifyDrop(")
end = source.index("\n}", start) + 2
method = source[start:end].replace("QFileInfo(url.toLocalFile())", "Classifier(url.toLocalFile())")
new = "quint64 request" in method
header = (qt / "media_tools.hpp").read_text()
start = header.index("template<class Work, class Done, class Busy>")
end = header.index("\n}", start) + 2
off_thread = header[start:end]
program = r'''
#include "media_task_limit.hpp"
#include "worker_reply.hpp"
#include <QCoreApplication>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariantList>
#include <QDebug>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <atomic>
#include <cstdlib>

using namespace terrikon;
using namespace std::chrono_literals;
static MediaTaskLimit limit;
static std::mutex gate;
static std::condition_variable resume;
static bool released = false;
static std::atomic<int> blocked{0}, exited{0};
static int refused = 0;
void showMediaTasksBusy() { ++refused; }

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
@OFF@
struct Classifier {
    explicit Classifier(QString value) : path(std::move(value)) {}
    QString path;
    bool isDir() const {
        if (path.contains("slow-")) {
            std::unique_lock lock(gate);
            ++blocked;
            resume.wait(lock, [] { return released; });
            ++exited;
        }
        return QFileInfo(path).isDir();
    }
};
struct MediaFolders : QObject {
    quint64 serial = 0;
    QStringList delivered;
    quint64 beginDrop() { return ++serial; }
    bool isCurrentDrop(quint64 request) const { return request == serial; }
    void classifyDrop(const QVariantList &urls @ARG@);
    void dropClassified(@ARGFIRST@ const QVariantList &urls, const QVariantList &) {
        delivered += urls.first().toUrl().fileName();
    }
    void drop(const QUrl &url) {
        const auto request = beginDrop();
        Q_UNUSED(request);
        classifyDrop({url} @PASS@);
    }
};
@METHOD@
void require(bool ok, const char *why) {
    if (!ok) { qCritical("%s", why); std::exit(1); }
}
template<typename Condition> bool wait(Condition condition)
{
    const auto end = std::chrono::steady_clock::now() + 2s;
    while (!condition() && std::chrono::steady_clock::now() < end) {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(5ms);
    }
    return condition();
}
void release()
{
    { std::lock_guard lock(gate); released = true; }
    resume.notify_all();
}
int main(int argc,char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    require(dir.isValid(), "temporary test directory");
    const auto url = [&](const char *name) {
        return QUrl::fromLocalFile(dir.filePath(QString::fromLatin1(name)));
    };
    MediaFolders model;
    model.drop(url("slow-first"));
    require(wait([] { return blocked==1; }), "first classifier did not block");
    model.drop(url("ordinary.mp4"));
    require(wait([&] { return !model.delivered.isEmpty() || refused; }), "second classifier no result");
    if (model.delivered != QStringList{"ordinary.mp4"}) {
        release();
        require(false,"a stalled drop blocks the later ordinary file");
    }
    require(refused == 0, "spurious busy reply for the second drop");
    model.drop(url("slow-third"));
    require(wait([] { return blocked==2; }), "second slot did not become available");
    model.drop(url("saturated.mp4"));
    require(wait([] { return refused==1; }), "missing busy report when both slots occupied");
    // Explicit chooser-disabled or subtitle drop invalidates the older worker.
    model.beginDrop();
    release();
    require(wait([] { return exited==2; }), "workers did not exit");
    const auto expire = std::chrono::steady_clock::now() + 250ms;
    while (std::chrono::steady_clock::now() < expire) {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(5ms);
    }
    require(model.delivered == QStringList{"ordinary.mp4"}, "stale classification published");
    model.drop(url("next.mp4"));
    require(wait([&] { return model.delivered.size()==2; }), "later slot not reusable");
    require(model.delivered.last()=="next.mp4", "wrong classification delivered");
    qInfo("One stalled drop, fresh file, bounded capacity, stale suppression and recovery passed");
}
'''
program = program.replace("@OFF@", off_thread).replace("@METHOD@", method)
program = program.replace("@ARG@", ", quint64 request" if new else "")
program = program.replace("@ARGFIRST@", "quint64," if new else "")
program = program.replace("@PASS@", ", request" if new else "")
def flags(name, kind):
    return shlex.split(os.environ[name]) if name in os.environ else subprocess.check_output(
        ["pkg-config", kind, "Qt6Core"], text=True).split()
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "drop.cpp"
    exe = Path(tmp) / "drop"
    source.write_text(program)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC", "-pthread",
                    "-I" + str(qt), *flags("QT_CFLAGS", "--cflags"), str(source),
                    *flags("QT_LIBS", "--libs"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
