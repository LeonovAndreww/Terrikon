#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Test Qt's Linux application and desktop entry identification."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

qt = Path(os.environ["APP_ID_REPO"]) / "modules/gui/qt" if "APP_ID_REPO" in os.environ else Path(__file__).resolve().parents[2] / "modules/gui/qt"
src = (qt / "qt.cpp").read_text()
start = src.find("#ifdef Q_OS_LINUX\n    char vlc_name[]")
if start < 0:
    start = src.index('    char vlc_name[] = "vlc"')
name = src[start:src.index("    int argc = 0;", start) + len("    int argc = 0;")]
start = src.find("#ifdef Q_OS_LINUX\n    app.setDesktopFileName")
if start < 0:
    start = src.index("    app.setDesktopFileName(")
desktop = src[start:src.index("    terrikon::openMediaTasks();", start)]
code = r'''
#include <QApplication>
#include <cstring>
#include <cassert>
#define PACKAGE "vlc"
int main()
{
''' + name + r'''
    argv[argc++] = vlc_name;
    QApplication app(argc, argv);
''' + desktop + r'''
    assert(app.applicationName() == QStringLiteral("terrikon"));
    assert(app.desktopFileName() == QStringLiteral("terrikon"));
}
'''
def flags(env, option):
    return shlex.split(os.environ.get(env) or subprocess.check_output(
        ["pkg-config", option, "Qt6Widgets"], text=True))
with TemporaryDirectory() as tmp:
    p = Path(tmp)
    (p / "appid.cpp").write_text(code)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    *flags("QT_CFLAGS", "--cflags"), str(p / "appid.cpp"),
                    *flags("QT_LIBS", "--libs"), "-o", str(p / "check")], check=True)
    subprocess.run([str(p / "check")], env={**os.environ, "QT_QPA_PLATFORM": "offscreen"}, check=True)
