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
a = source.index("bool clearPreviewCache()")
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
struct PreviewCacheGeneration {
    static bool rotate(const QString&) { return true; }
    static bool collect(const QString&, bool *pending = nullptr) { if (pending) *pending = false; return true; }
};
'''
fixture += source[a:b]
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
    QTemporaryDir tmp;
    assert(tmp.isValid());
    profile = tmp.path();
    QDir root(profile);
    const QString waves = "cache/waveforms-v2/0123456789abcdef";
    const QString thumbs = "cache/thumbnails-v2/1111111111111111";
    const QString stage = "cache/thumbnails-v2/2222222222222222/staging-local";
    const QString unknown = "cache/waveforms-v2/3333333333333333";
    const QString foreign = "cache/thumbnails-v2/another-app";
    for (const auto &path : {waves, thumbs + "/key", stage, unknown, foreign})
        assert(root.mkpath(path));
    file(root.filePath(waves + "/track-0.f32"));
    file(root.filePath(thumbs + "/key/index.txt"));
    file(root.filePath(thumbs + "/key/sheet-001.jpg"));
    file(root.filePath(stage + "/sheet-001.jpg"));
    file(root.filePath(unknown + "/notes.txt"));
    file(root.filePath(foreign + "/leave.txt"));
    QProcess older;
    older.start(app.applicationFilePath(), {"child"});
    assert(older.waitForStarted() && older.waitForReadyRead());
    assert(!clearPreviewCache()); // A legacy copy may still be reading/writing.
    assert(root.exists(waves) && root.exists(thumbs));
    assert(older.write("exit\n") == 5 && older.waitForFinished() && older.exitCode()==0);
    assert(!clearPreviewCache()); // stage and unknown content remain.
    assert(!root.exists(waves) && !root.exists(thumbs));
    assert(root.exists(stage + "/sheet-001.jpg"));
    assert(root.exists(unknown + "/notes.txt"));
    assert(root.exists(foreign + "/leave.txt"));
    // Only the fixture removes its own synthetic unrecognized/staging data.
    assert(QDir(root.filePath(stage)).removeRecursively());
    assert(QFile::remove(root.filePath(unknown + "/notes.txt")));
    assert(clearPreviewCache());
    assert(!root.exists(unknown) && root.exists(foreign + "/leave.txt"));
}
'''
flags = lambda key, opt: shlex.split(os.environ[key]) if key in os.environ else shlex.split(subprocess.check_output(["pkg-config", opt, "Qt6Core"], text=True))
with TemporaryDirectory() as tmp:
    cpp = Path(tmp) / "test.cpp"
    exe = Path(tmp) / "test"
    cpp.write_text(fixture)
    subprocess.run([os.getenv("CXX", "c++"), "-std=c++17", "-fPIC", "-Wall", "-Wextra", "-Werror",
                    "-I" + str(src / "modules/gui/qt"), *flags("QT_CFLAGS", "--cflags"),
                    str(cpp), *flags("QT_LIBS", "--libs"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("Legacy cache: live copy protected, recognized data removed, unrecognized content preserved")
