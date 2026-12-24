#!/usr/bin/env python3
"""Real local Qt fixture for legacy cache cleanup and other running copies."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[2]
src = Path(os.environ.get("PREVIEW_REPO", str(repo)))
source = (src / "modules/gui/qt/terrikon/media_tools.cpp").read_text()
structured = "PreviewCacheClearResult clearPreviewCache()" in source
a = source.index("PreviewCacheClearResult clearPreviewCache()" if structured else "bool clearPreviewCache()")
b = source.index("\n}\n", a) + 3
fixture = r'''
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <iostream>
#include <cassert>
#if __has_include("terrikon/preview_cache_legacy.hpp")
#include "terrikon/preview_cache_legacy.hpp"
#endif
namespace terrikon {
static QString profile;
QString previewProfileRoot() { return profile; }
QString previewCacheRoot() { return QDir(profile).filePath("preview-cache-v3"); }
enum class PreviewCacheClearResult { Complete, Deferred, Incomplete, Failed };
struct PreviewCacheGeneration {
    enum class CleanupStatus { Complete, Deferred, Incomplete, Failed };
    static CleanupStatus collectStatus(const QString&) { return CleanupStatus::Complete; }
    static bool rotate(const QString&) { return true; }
    static bool collect(const QString&, bool *pending = nullptr) { if (pending) *pending = false; return true; }
};
'''
fixture += source[a:b]
fixture += "\nbool clearSucceeded() { return clearPreviewCache()" + (
    " == PreviewCacheClearResult::Complete; }\n" if structured else "; }\n")
fixture += r'''
}
using namespace terrikon;
static void file(const QString &path)
{
    QFile output(path);
    assert(output.open(QIODevice::WriteOnly));
    assert(output.write("sample") == 6);
}
int main(int argc,char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 2)
    {
        std::cout << "ready" << std::endl;
        std::string go;
        std::getline(std::cin, go);
        return 0;
    }
    QTemporaryDir scanTmp;
    assert(scanTmp.isValid());
    profile = scanTmp.path();
    QDir scanRoot(profile);
    for (int i = 0; i < 70; ++i)
    {
        const QString path = QStringLiteral("cache/waveforms-v2/%1").arg(i, 16, 16, QLatin1Char('0'));
        assert(scanRoot.mkpath(path));
        file(scanRoot.filePath(path + "/track-0.f32"));
    }
    const int beforeScans = legacy_preview_cache::testInventoryCalls;
    assert(clearSucceeded());
    assert(legacy_preview_cache::testInventoryCalls - beforeScans <= 6);
    assert(QDir(scanRoot.filePath("cache/waveforms-v2")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    QTemporaryDir tmp;
    assert(tmp.isValid());
    profile = tmp.path();
    QDir root(profile);
    const QString waves = "cache/waveforms-v2/0123456789abcdef";
    const QString thumbs = "cache/thumbnails-v2/1111111111111111";
    const QString stage = "cache/thumbnails-v2/2222222222222222/staging-local";
    const QString orphan = "cache/thumbnails-v2/4444444444444444/staging-Ab1234";
    const QString retired = "cache/thumbnails-v2/retired-AB1234/entry/key";
    const QString unknown = "cache/waveforms-v2/3333333333333333";
    const QString foreign = "cache/thumbnails-v2/another-app";
    for (const auto &path : QStringList{waves, thumbs + "/key", stage, orphan, retired, unknown, foreign})
        assert(root.mkpath(path));
    file(root.filePath(waves + "/track-0.f32"));
    file(root.filePath(thumbs + "/key/index.txt"));
    file(root.filePath(thumbs + "/key/sheet-001.jpg"));
    file(root.filePath(stage + "/sheet-001.jpg"));
    file(root.filePath(orphan + "/sheet-001.jpg"));
    file(root.filePath(retired + "/sheet-001.jpg"));
    file(root.filePath(unknown + "/notes.txt"));
    file(root.filePath(foreign + "/leave.txt"));
    QProcess older;
    older.start(app.applicationFilePath(), {"child"});
    assert(older.waitForStarted() && older.waitForReadyRead());
    assert(!clearSucceeded()); // A legacy copy may still be reading/writing.
    assert(root.exists(waves) && root.exists(thumbs));
    assert(older.write("exit\n") == 5 && older.waitForFinished() && older.exitCode()==0);

    // A genuine local helper process bearing FFmpeg's executable name
    // may still own a private stage after the old GUI exits.
#ifdef Q_OS_WIN
    const QString helperPath = root.filePath("ffmpeg.exe");
#else
    const QString helperPath = root.filePath("ffmpeg");
#endif
    assert(QFile::copy(app.applicationFilePath(), helperPath));
    assert(QFile::setPermissions(helperPath, QFile::permissions(helperPath) | QFileDevice::ExeOwner));
    QProcess helper;
    helper.start(helperPath, {"child"});
    assert(helper.waitForStarted() && helper.waitForReadyRead());
    assert(!clearSucceeded()); // stage and unknown content remain.
    assert(!root.exists(waves) && !root.exists(thumbs));
    assert(root.exists(stage + "/sheet-001.jpg"));
    assert(root.exists(orphan + "/sheet-001.jpg"));
    assert(!root.exists(retired));
    assert(helper.write("exit\n") == 5 && helper.waitForFinished() && helper.exitCode()==0);
    assert(!clearSucceeded());
    assert(!root.exists(orphan)); // exact legacy stage, no producer remains
    assert(root.exists(unknown + "/notes.txt"));
    assert(root.exists(foreign + "/leave.txt"));
    // Only the fixture removes its own synthetic unrecognized/staging data.
    assert(QDir(root.filePath(stage)).removeRecursively());
    assert(QFile::remove(root.filePath(unknown + "/notes.txt")));
    assert(clearSucceeded());
    assert(!root.exists(unknown) && root.exists(foreign + "/leave.txt"));
}
'''
flags = lambda key, opt: shlex.split(os.environ[key]) if key in os.environ else shlex.split(subprocess.check_output(["pkg-config", opt, "Qt6Core"], text=True))
with TemporaryDirectory() as tmp:
    temp = Path(tmp)
    cpp = temp / "test.cpp"
    exe = temp / "preview-cache-legacy-fixture"
    header = (src / "modules/gui/qt/terrikon/preview_cache_legacy.hpp").read_text()
    signature = "inline ProcessInventory processInventory()" if "inline ProcessInventory processInventory()" in header else "inline bool noOtherPlayer()"
    header = header.replace(signature + "\n{", "inline int testInventoryCalls = 0;\n" + signature + "\n{\n    ++testInventoryCalls;", 1)
    (temp / "terrikon").mkdir()
    (temp / "terrikon/preview_cache_legacy.hpp").write_text(header)
    cpp.write_text(fixture)
    subprocess.run([os.getenv("CXX", "c++"), "-std=c++17", "-fPIC", "-Wall", "-Wextra", "-Werror", "-DQT_USE_QSTRINGBUILDER",
                    "-I" + str(temp), "-I" + str(src / "modules/gui/qt"), *flags("QT_CFLAGS", "--cflags"),
                    str(cpp), *flags("QT_LIBS", "--libs"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Legacy cache: live copy protected, recognized data removed, unrecognized content preserved")
