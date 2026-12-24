#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Drive production Clear History and cache reset together in an isolated profile."""

import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[2]
src = Path(os.environ.get("HISTORY_REPO", repo))
source = (src / "modules/gui/qt/medialibrary/mlrecentmediamodel.cpp").read_text()
start = source.index("void MLRecentMediaModel::clearHistory()")
handler = source[start:source.index("\n}", start) + 2]
media = (src / "modules/gui/qt/terrikon/media_tools.cpp").read_text()
structured = "PreviewCacheClearResult clearPreviewCache()" in media
start = media.index("PreviewCacheClearResult clearPreviewCache()" if structured else "bool clearPreviewCache()")
clear = media[start:media.index("\n}", start) + 2]

fixture = r'''
#include "terrikon/preview_cache_generation.hpp"
#include "terrikon/preview_cache_legacy.hpp"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cassert>

QString path;
bool failHistory = false;
int historyCalls = 0;
namespace terrikon {
enum class PreviewCacheClearResult { Complete, Deferred, Incomplete, Failed };
QString previewCacheRoot() { return path; }
QString previewProfileRoot() { return QFileInfo(path).absolutePath(); }
'''
fixture += clear
fixture += r'''
}
#define qtr(str) QStringLiteral(str)
struct DialogErrorModel {
    unsigned errors = 0;
    static DialogErrorModel *getInstance() { static DialogErrorModel model; return &model; }
    void pushError(QString, QString) { ++errors; }
};
constexpr int VLC_SUCCESS = 0, VLC_ML_HISTORY_TYPE_GLOBAL = 42;
struct vlc_medialibrary_t {};
int vlc_ml_clear_history(vlc_medialibrary_t *, int mode)
{
    assert(mode == VLC_ML_HISTORY_TYPE_GLOBAL);
    ++historyCalls;
    return failHistory ? -1 : VLC_SUCCESS;
}
struct MediaLib {
    vlc_medialibrary_t database;
    template<class Context, class Run>
    void runOnMLThread(Context *, Run work) { work(&database); }
    template<class Result, class Context, class Run, class Done>
    void runOnMLThread(Context *, Run work, Done done)
    {
        Result result;
        work(&database, result);
        done(0, result);
    }
};
struct MLRecentMediaModel {
    MediaLib library;
    MediaLib *m_mediaLib = &library;
    void clearHistory();
};
'''
fixture += handler
fixture += r'''
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    path = dir.filePath(QStringLiteral("profile"));
    auto before = terrikon::PreviewCacheGeneration::acquire(path);
    assert(before);
    MLRecentMediaModel model;
    model.clearHistory();
    auto after = terrikon::PreviewCacheGeneration::acquire(path);
    assert(historyCalls == 1 && after && before->path() != after->path());
    assert(QFileInfo::exists(before->path()));
    assert(DialogErrorModel::getInstance()->errors == 0); // live reader is not failure
    const QString old = before->path();
    before.reset();
    assert(terrikon::PreviewCacheGeneration::collect(path));
    assert(!QFileInfo::exists(old));

    // An unverified orphan is not a normal active-reader deferral.
    auto unknown = terrikon::PreviewCacheGeneration::acquire(path);
    assert(unknown);
    const QString unknownPath = unknown->path();
    assert(QDir(unknownPath).mkpath("thumbnails-v2/0123456789abcdef/staging-unknown"));
    unknown.reset();
    after.reset();
    model.clearHistory();
    assert(historyCalls == 2 && QFileInfo::exists(unknownPath));
    assert(DialogErrorModel::getInstance()->errors == 1);
    after = terrikon::PreviewCacheGeneration::acquire(path);
    assert(after);

    failHistory = true;
    model.clearHistory();
    auto afterFailure = terrikon::PreviewCacheGeneration::acquire(path);
    assert(historyCalls == 3 && afterFailure && afterFailure->path() == after->path());
    assert(DialogErrorModel::getInstance()->errors == 2);

    // A failed rotation is also a real error, not a deferred reclaim.
    failHistory = false;
    path = dir.filePath("obstructed");
    assert(QDir().mkpath(path + "/current"));
    model.clearHistory();
    assert(historyCalls == 4 && DialogErrorModel::getInstance()->errors == 3);
}
'''
def flags(env, option):
    return shlex.split(os.environ.get(env) or subprocess.check_output(
        ["pkg-config", option, "Qt6Core"], text=True))

with TemporaryDirectory() as tmp:
    temp = Path(tmp)
    (temp / "history.cpp").write_text(fixture)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    "-DQT_USE_QSTRINGBUILDER",
                    "-I" + str(src / "modules/gui/qt"), *flags("QT_CFLAGS", "--cflags"),
                    str(temp / "history.cpp"), *flags("QT_LIBS", "--libs"),
                    "-o", str(temp / "check")], check=True)
    subprocess.run([str(temp / "check")], check=True)
print("Clear History: normal deferral is not error, unknown and failed resets reported")
