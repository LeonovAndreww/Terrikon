#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Drive the production Clear History handler with an isolated cache."""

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

fixture = r'''
#include "terrikon/preview_cache_generation.hpp"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cassert>

QString path;
bool failHistory = false;
int historyCalls = 0;
namespace terrikon {
bool clearPreviewCache() { return PreviewCacheGeneration::rotate(path); }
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
    failHistory = true;
    model.clearHistory();
    auto afterFailure = terrikon::PreviewCacheGeneration::acquire(path);
    assert(historyCalls == 2 && afterFailure && afterFailure->path() == after->path());
    assert(DialogErrorModel::getInstance()->errors == 1);
}
'''
def flags(env, option):
    return shlex.split(os.environ.get(env) or subprocess.check_output(
        ["pkg-config", option, "Qt6Core"], text=True))

with TemporaryDirectory() as tmp:
    path = Path(tmp)
    (path / "history.cpp").write_text(fixture)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    "-I" + str(repo / "modules/gui/qt"), *flags("QT_CFLAGS", "--cflags"),
                    str(path / "history.cpp"), *flags("QT_LIBS", "--libs"),
                    "-o", str(path / "check")], check=True)
    subprocess.run([str(path / "check")], check=True)
