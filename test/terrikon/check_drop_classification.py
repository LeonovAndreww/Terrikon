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
def extracted(name):
    start = source.index(name)
    return source[start:source.index("\n}", start) + 2]
requests = extracted("quint64 MediaFolders::beginDrop(") + "\n" + extracted("void MediaFolders::finishDrop(")
header = (qt / "media_tools.hpp").read_text()
start = header.index("template<class Work, class Done, class Busy>")
end = header.index("\n}", start) + 2
off_thread = header[start:end]
program = r'''
#include "media_task_limit.hpp"
#include "worker_reply.hpp"
#include "queue_selection.hpp"
#include <QHash>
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
struct Controller {
    PlaylistPlayIntent intent;
    QStringList queue;
    QString playing;
    PlaylistPlayIntent::Token beginPlaybackSelection() { return intent.begin(); }
    bool acceptsPlaybackAppend(PlaylistPlayIntent::Token token) const { return intent.acceptsAppend(token); }
    void appendForSelection(const QVariantList &urls, PlaylistPlayIntent::Token token) {
        if (!intent.acceptsAppend(token)) return;
        for (const auto &url : urls) queue << url.toUrl().fileName();
        if (!urls.isEmpty() && intent.accepts(token)) playing = urls.first().toUrl().fileName();
    }
};
static Controller controller;
struct DialogErrorModel {
    static DialogErrorModel *getInstance() { static DialogErrorModel model; return &model; }
    void pushError(const QString &, const QString &) {}
};
QString qtr(const char *text) { return QString::fromUtf8(text); }
#define THEMPL (&controller)
namespace vlc::playlist { QVariantList toMediaList(const QVariantList &urls) { return urls; } }
struct UnusedMenu { void close() {} };
struct MediaFolders : QObject {
    quint64 m_dropSerial = 0;
    QHash<quint64, PlaylistPlayIntent::Token> m_pendingDrops;
    UnusedMenu *m_dropMenu = nullptr;
    QStringList delivered;
    quint64 beginDrop();
    void finishDrop(quint64 request, const QVariantList &urls, bool skippedFolders = false);
    bool isCurrentDrop(quint64 request) const { return request == m_dropSerial; }
    void classifyDrop(const QVariantList &urls, quint64 request);
    void dropClassified(quint64 request, const QVariantList &urls, const QVariantList &) {
        delivered += urls.first().toUrl().fileName();
        finishDrop(request, urls);
    }
    void drop(const QUrl &url) {
        const auto request = beginDrop();
        classifyDrop({url}, request);
    }
};
@REQUESTS@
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
    // A subtitle drop invalidates older autoplay but not the ordinary append.
    model.finishDrop(model.beginDrop(), {});
    release();
    require(wait([] { return exited==2; }), "workers did not exit");
    const auto expire = std::chrono::steady_clock::now() + 250ms;
    while (std::chrono::steady_clock::now() < expire) {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(5ms);
    }
    require(model.delivered.size() == 3 && model.delivered.contains("slow-first")
            && model.delivered.contains("slow-third"), "older classifications lost");
    require(controller.queue.size() == 3 && controller.playing == "ordinary.mp4",
            "older ordinary append lost or took over autoplay");
    model.drop(url("next.mp4"));
    require(wait([&] { return model.delivered.size()==4; }), "later slot not reusable");
    require(model.delivered.last()=="next.mp4", "wrong classification delivered");
    { std::lock_guard lock(gate); released = false; }
    model.drop(url("slow-clear"));
    require(wait([] { return blocked==3; }), "clear scenario did not block");
    controller.intent.queueCleared();
    controller.queue.clear();
    release();
    require(wait([&] { return model.delivered.size()==5; }), "clear scenario did not deliver");
    require(controller.queue.isEmpty(), "cleared queue was resurrected");
    require(model.m_pendingDrops.isEmpty(), "drop request leaked");
    qInfo("Stalled drop, newer file, subtitle, bounded capacity, stale autoplay and clear passed");
}
'''
program = program.replace("@OFF@", off_thread).replace("@METHOD@", method).replace("@REQUESTS@", requests)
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
