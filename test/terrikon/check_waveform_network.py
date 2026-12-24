#!/usr/bin/env python3
"""Exercise the real waveform load decision with local files and a synthetic remote mount."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[2]
src = Path(os.environ.get("WAVEFORM_REPO", str(repo))) / "modules/gui/qt/terrikon/media_tools.cpp"
source = src.read_text()
a = source.index("static bool slowToReadThrough(")
b = source.index("\nvoid WaveformLoader::probe()", a)
implementation = source[a:b]
new = "bool allowSlow" in implementation
generation_cache = "PreviewCacheLocation" in source
fixture = r'''
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUrl>
#include <QVector>
#include <functional>
#include <memory>
#include <cassert>
#include <sys/vfs.h>
#include "terrikon/waveform_peaks.hpp"
namespace terrikon {
static QString cache;
static QString remote;
static int fixtureStatfs(const char* path, struct statfs* result)
{
    if (QString::fromLocal8Bit(path).startsWith(remote + QLatin1Char('/')))
    {
        result->f_type = 0xFF534D42;
        return 0;
    }
    return ::statfs(path, result);
}
#define statfs(...) fixtureStatfs(__VA_ARGS__)
enum class MediaTaskLane { Playback };
enum class MediaTaskScope { Waveform };
struct PreviewCacheLocation { QString directory; std::shared_ptr<void> lifetime; };
PreviewCacheLocation cacheDirFor(const QString&, const QString&) {
    return {cache, cache.isEmpty() ? nullptr : std::make_shared<int>(42)};
}
QString findTool(const QString& name) { return name; }
static std::function<void()> complete;
template<class Work, class Done, class Current, class Unavailable>
void offThreadLatest(void*, Work work, Done done, MediaTaskLane, Current current, Unavailable)
{
    complete = [result = work(), done, current] { if (current()) done(result); };
}
template<class Work, class Done, class Current, class Unavailable>
void offThreadLatest(void* context, MediaTaskScope, Work work, Done done,
                     MediaTaskLane lane, Current current, Unavailable unavailable)
{
    offThreadLatest(context, work, done, lane, current, unavailable);
}
class WaveformLoader {
public:
    QString m_path, m_cacheDir;
    std::shared_ptr<void> m_cacheLifetime;
    quint64 m_loads = 0;
    bool m_loading = false;
    QVector<QVector<float>> m_tracks;
    QVector<bool> m_loaded, m_attempted;
    int probes = 0, loadedCount = 0;
    void loadingChanged() {}
    void tracksChanged() {}
    void trackLoaded(int) { ++loadedCount; }
    void clear() { ++m_loads; m_tracks.clear(); m_loaded.clear(); m_attempted.clear(); m_loading = false; }
    void probe() { ++probes; m_loading = false; }
'''
if not generation_cache:
    fixture = fixture.replace(
        "PreviewCacheLocation cacheDirFor(const QString&, const QString&) {\n"
        "    return {cache, cache.isEmpty() ? nullptr : std::make_shared<int>(42)};\n}",
        "QString cacheDirFor(const QString&, const QString&) { return cache; }")
fixture += "void load(const QString& path, bool allowSlow = false);\n" if new else "void load(const QString& path);\n"
fixture += "};\n"
tail = r'''
}
using namespace terrikon;
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    assert(dir.isValid());
    QDir root(dir.path());
    assert(root.mkdir("network") && root.mkdir("cache"));
    cache = root.filePath("cache");
    remote = root.filePath("network");
    const QString large = QDir(remote).filePath("recording.mkv");
    const QString small = QDir(remote).filePath("song.wav");
    const QString local = root.filePath("local.mkv");
    for (const QString &name : {large, small, local})
    {
        QFile file(name);
        assert(file.open(QIODevice::WriteOnly));
        assert(file.resize(name == small ? 1024 : 49LL * 1024 * 1024));
    }
    assert(slowToReadThrough(large));
    assert(!slowToReadThrough(small) && !slowToReadThrough(local));
    WaveformLoader wave;
    wave.load(large);
    complete();
    if (wave.probes)
    {
        qCritical("Waveform loader probed the large network file by default");
        return 1;
    }
    assert(!wave.m_loading);
'''
if new:
    tail += r'''
    assert(wave.m_tracks.isEmpty());
    assert(writeWaveformPeaks(waveformCacheFile(cache, 2), {0.25f, 0.5f}));
    wave.load(large);
    complete();
    assert(!wave.probes && !wave.m_loading && wave.m_tracks.size() == 3);
    assert(wave.m_tracks[2] == QVector<float>({0.25f,0.5f}) && wave.loadedCount == 1);
    wave.load(large, true);
    complete();
    assert(wave.probes == 1);
    wave.load(small);
    complete();
    wave.load(local);
    complete();
    assert(wave.probes == 3);
    wave.load(large, true);
    auto old = complete;
    wave.clear();
    old();
    assert(wave.probes == 3);
    assert(slowToReadThrough(QDir(remote).filePath("unavailable.mkv")));
    qInfo("Slow cache-only loading, explicit opt-in, local/small file and stale completion: PASS");
'''
if new and generation_cache:
    tail += r'''
    cache.clear();
    wave.load(local);
    complete();
    assert(wave.probes == 4 && wave.m_cacheDir.isEmpty() && !wave.m_cacheLifetime);
    wave.load(large);
    complete();
    assert(wave.probes == 4 && wave.m_tracks.isEmpty());
'''
tail += "}\n"
with TemporaryDirectory() as d:
    cpp = Path(d) / "fixture.cpp"
    cpp.write_text(fixture + implementation + tail)
    binary = Path(d) / "fixture"
    flags = lambda key, opt: shlex.split(os.environ[key]) if key in os.environ else shlex.split(subprocess.check_output(["pkg-config", opt, "Qt6Core"], text=True))
    subprocess.run([os.getenv("CXX", "c++"), "-std=c++17", "-fPIC", "-I" + str(repo / "modules/gui/qt"), *flags("QT_CFLAGS", "--cflags"), str(cpp), *flags("QT_LIBS","--libs"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
