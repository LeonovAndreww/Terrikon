#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the production updater's isolated temporary staging on local Qt."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

qt = Path(__file__).resolve().parents[2] / "modules/gui/qt"
source = (qt / "dialogs/help/help.cpp").read_text()
start = source.index("class UpdateStaging")
implementation = source[start:source.index("\n};", start) + 3]
code = r'''
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <QRegularExpression>
#include <cassert>
#ifndef _WIN32
#include <sys/stat.h>
#endif
'''
code += implementation + r'''
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir root;
    assert(root.isValid());
    const QDir parent(root.path());
    const QString name = QStringLiteral("Terrikon-4.0.0-terrikon.8-win64-normal-setup.exe");
    const QString legacyFile = parent.filePath(QStringLiteral("ordinary-file"));
    QFile unrelated(legacyFile);
    assert(unrelated.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    assert(unrelated.write("keep") == 4);
    unrelated.close();
    const QString otherRoot = parent.filePath(QStringLiteral("second"));
    assert(parent.mkdir("second"));
    QString first, second, alive;
    {
#ifndef _WIN32
        const mode_t mask = umask(0022);
#endif
        UpdateStaging a(parent, name);
        UpdateStaging b(parent, name);
#ifndef _WIN32
        umask(mask);
#endif
        assert(a.isValid() && b.isValid());
        first = a.filePath(name);
        second = b.filePath(name);
        assert(first != second);
        assert(QFileInfo(first).absolutePath() != QFileInfo(second).absolutePath());
        assert(QRegularExpression("Terrikon-update-[a-f0-9]{32}").match(
            QFileInfo(QFileInfo(first).absolutePath()).fileName()).hasMatch());
#ifndef _WIN32
        const auto permissions = QFileInfo(QFileInfo(first).absolutePath()).permissions();
        assert(permissions.testFlag(QFileDevice::ReadGroup) && permissions.testFlag(QFileDevice::ExeGroup));
#endif
        for (const auto &path : {first,second,a.filePath(".installer-handoff")})
        {
            QFile file(path);
            assert(file.open(QIODevice::WriteOnly | QIODevice::NewOnly));
            assert(file.write("fixture") == 7);
        }
        b.setAutoRemove(false);
        alive = QFileInfo(second).absolutePath();
        UpdateStaging invalid(parent, "../ordinary-file");
        assert(!invalid.isValid());
    }
    assert(!QFileInfo::exists(QFileInfo(first).absolutePath()));
    assert(QFileInfo::exists(second) && QFileInfo::exists(alive));
    assert(QFileInfo::exists(otherRoot) && QFileInfo::exists(legacyFile));
    assert(unrelated.open(QIODevice::ReadOnly) && unrelated.readAll() == "keep");
}
'''
def flags(env, option):
    return shlex.split(os.environ.get(env) or subprocess.check_output(
        ["pkg-config", option, "Qt6Core"], text=True))
with TemporaryDirectory() as tmp:
    d = Path(tmp)
    (d / "stage.cpp").write_text(code)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    *flags("QT_CFLAGS", "--cflags"), str(d / "stage.cpp"),
                    *flags("QT_LIBS", "--libs"), "-o", str(d / "check")], check=True)
    subprocess.run([str(d / "check")], check=True)
