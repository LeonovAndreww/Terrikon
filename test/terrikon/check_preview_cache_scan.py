#!/usr/bin/env python3
"""Pause actual cache maintenance scans and exercise concurrent Qt leases."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[2]
src = Path(os.environ.get("PREVIEW_REPO", str(repo)))
header = src / "modules/gui/qt/terrikon/preview_cache_generation.hpp"
source = header.read_text()
# Instrument the real scan at the point where filesystem enumeration begins.
# No test-only delay or hook is needed in the production header.
source = source.replace('for (const auto &kind : {qMakePair(', 'previewScanCheckpoint(1);\n            for (const auto &kind : {qMakePair(', 1)
source = source.replace('static bool knownGeneration(const QDir &generation)\n    {',
                        'static bool knownGeneration(const QDir &generation)\n    {\n        previewScanCheckpoint(2);', 1)
fixture = r'''
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cassert>
static std::mutex lock;
static std::condition_variable changed;
static int wanted = 0;
static bool entered = false, resume = false;
static void previewScanCheckpoint(int phase)
{
    std::unique_lock guard(lock);
    if (phase != wanted)
        return;
    wanted = 0;
    entered = true;
    changed.notify_all();
    changed.wait(guard, [] { return resume; });
}
#include "instrumented.hpp"
using terrikon::PreviewCacheGeneration;
static void awaitScan()
{
    std::unique_lock guard(lock);
    assert(changed.wait_for(guard, std::chrono::seconds(3), [] { return entered; }));
}
static void releaseScan()
{
    {
        std::lock_guard guard(lock);
        resume = true;
    }
    changed.notify_all();
}
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    assert(tmp.isValid());
    const auto root = tmp.filePath("cache");
    QString generation;
    {
        auto lease = PreviewCacheGeneration::acquire(root);
        assert(lease);
        generation = lease->path();
        QDir dir(generation);
        for (int i = 0; i < 3; ++i)
        {
            const QString entry = QStringLiteral("waveforms-v2/%1").arg(i, 16, 16, QLatin1Char('0'));
            assert(dir.mkpath(entry));
            QFile file(dir.filePath(entry + "/track-0.f32"));
            assert(file.open(QIODevice::WriteOnly) && file.write("1234") == 4);
        }
    }
    wanted = 1;
    bool pruned = false;
    std::thread prune([&] {
        pruned = PreviewCacheGeneration::prune(root, "waveforms-v2", "0000000000000000", 1, 1);
    });
    awaitScan();
    auto reader = PreviewCacheGeneration::acquire(root);
    const bool acquired = bool(reader);
    if (reader)
        assert(reader->path() == generation);
    reader.reset(); // A short-lived reader must still invalidate the scan.
    releaseScan();
    prune.join();
    assert(acquired); // Old code held rotation.lock for the full scan.
    assert(pruned);
    assert(QDir(QDir(generation).filePath("waveforms-v2")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 3);
    assert(PreviewCacheGeneration::prune(root, "waveforms-v2", "0000000000000000", 1, 1));
    assert(QDir(QDir(generation).filePath("waveforms-v2")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 1);

    assert(PreviewCacheGeneration::rotate(root));
    wanted = 2;
    entered = resume = false;
    bool collected = false;
    std::thread collect([&] { collected = PreviewCacheGeneration::collect(root); });
    awaitScan();
    reader = PreviewCacheGeneration::acquire(root);
    const bool acquiredDuringCollect = bool(reader);
    if (reader)
        assert(reader->path() != generation);
    releaseScan();
    collect.join();
    assert(acquiredDuringCollect && collected && !QFileInfo::exists(generation));
}
'''
flags = lambda key, opt: shlex.split(os.environ[key]) if key in os.environ else shlex.split(subprocess.check_output(["pkg-config", opt, "Qt6Core"], text=True))
with TemporaryDirectory() as tmp:
    temp = Path(tmp)
    (temp / "instrumented.hpp").write_text(source)
    cpp = temp / "test.cpp"
    exe = temp / "test"
    cpp.write_text(fixture)
    subprocess.run([os.getenv("CXX", "c++"), "-std=c++17", "-fPIC", "-Wall", "-Wextra", "-Werror",
                    "-DQT_USE_QSTRINGBUILDER", "-pthread", "-I" + str(header.parent),
                    *flags("QT_CFLAGS", "--cflags"), str(cpp),
                    *flags("QT_LIBS", "--libs"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Preview scan: concurrent short-lived reader cancels eviction; old collection does not block new generation")
