#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Ensure cancelled Qt preview children finish after the view is gone."""

import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(os.environ["REAPER_REPO"]) if "REAPER_REPO" in os.environ else Path(__file__).resolve().parents[2]
source = (repo / "modules/gui/qt/terrikon/media_tools.cpp").read_text()

def body(signature):
    start = source.index(signature)
    return source[start:source.index("\n}", start) + 2]

fixture = r'''
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <memory>
#include <utility>
#if __has_include("terrikon/gui_media_process.hpp")
#include "terrikon/gui_media_process.hpp"
using TestProcess = terrikon::GuiMediaProcess;
using terrikon::retireGuiMediaProcess;
#else
using TestProcess = QProcess;
#endif

struct ClipExporter : QObject {
    QProcess *m_meter = new TestProcess(this);
    std::shared_ptr<QTemporaryDir> m_meterTmp = std::make_shared<QTemporaryDir>();
    unsigned m_measureRequest = 0;
    bool m_samplePlanning = true, m_measureWaiting = true;
    void stopMeasuring();
};
struct WaveformLoader : QObject {
    QProcess *m_process = new TestProcess(this);
    void stop();
};
struct ThumbnailStrip : QObject {
    QProcess *m_process = new TestProcess(this);
    std::shared_ptr<void> m_cacheLifetime = std::make_shared<int>(42);
    std::shared_ptr<QTemporaryDir> m_stage = std::make_shared<QTemporaryDir>();
    bool m_densePass = true;
    QPointer<QProcess> m_denseExiting;
    void stop();
    void tryDensePass() {}
};
'''
fixture += "\n".join(body(name) for name in ("void ClipExporter::stopMeasuring()",
    "void WaveformLoader::stop()", "void ThumbnailStrip::stop()"))
fixture += r'''
template<class Owner, QProcess *Owner::*Child, void (Owner::*Stop)()>
bool check()
{
    auto *owner = new Owner;
    QPointer<QProcess> child(owner->*Child);
    child->start(QStringLiteral("/bin/sleep"), {QStringLiteral("30")});
    if (!child->waitForStarted(2000))
        qFatal("Local sleep fixture failed to start");
    (owner->*Stop)();
    delete owner;
    if (!child)
        return false;
    QElapsedTimer limit;
    limit.start();
    while (child && limit.elapsed() < 3000)
    {
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QThread::msleep(1);
    }
    return child.isNull();
}
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    bool ok = check<ClipExporter,&ClipExporter::m_meter,&ClipExporter::stopMeasuring>();
    ok &= check<WaveformLoader,&WaveformLoader::m_process,&WaveformLoader::stop>();
    ok &= check<ThumbnailStrip,&ThumbnailStrip::m_process,&ThumbnailStrip::stop>();
    if (!ok)
        qCritical("A view destroyed an active process, or an exited process was not reaped");
    return !ok;
}
'''
def flags(env, option):
    return shlex.split(os.environ.get(env) or subprocess.check_output(
        ["pkg-config", option, "Qt6Core"], text=True))

with TemporaryDirectory() as work:
    root = Path(work)
    (root / "test.cpp").write_text(fixture)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
        *flags("QT_CFLAGS", "--cflags"), "-I" + str(repo / "modules/gui/qt"), str(root / "test.cpp"),
        *flags("QT_LIBS", "--libs"), "-o", str(root / "check")], check=True)
    subprocess.run([str(root / "check")], check=True)
