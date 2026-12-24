#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Drive the real mark mutation and shortcut feedback with local files."""

import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

qt = Path(__file__).resolve().parents[2] / "modules/gui/qt/terrikon"
actions = (qt / "terrikon_actions.cpp").read_text()
marks = (qt / "moment_marks.cpp").read_text()

case = actions[actions.index("    case ACTIONID_MARK_TOGGLE:"):
               actions.index("    case ACTIONID_MARK_NEXT:")]
methods = []
for name in ("save", "persist", "toggle"):
    begin = marks.index("bool MomentMarks::" + name + "(")
    methods.append(marks[begin:marks.index("\n}", begin) + 2])

fixture = r"""
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QVector>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <cassert>

#define qtr(s) QString::fromUtf8(s)
#define emit

struct MomentMarks {
    static constexpr double sameMoment = 1.;
    QString m_file;
    QVector<double> m_times;
    int count() const { return m_times.size(); }
    void changed() {}
    bool save(const QVector<double> &) const;
    bool persist(QVector<double>);
    bool toggle(double);
};
""" + "\n".join(methods) + r"""

struct Player { bool started = true; bool isStarted() const {return started;} };
struct Clip { QString formatTime(double) const {return "00:10";} };
struct Actions {
    enum { ACTIONID_MARK_TOGGLE };
    Player p; Player *player = &p;
    Clip clip; Clip *m_clip = &clip;
    MomentMarks marks; MomentMarks *m_marks = &marks;
    QStringList messages;
    void osd(const QString &text) { messages << text; }
    double now = 10.;
    double nowSeconds() const { return now; }
    void run() { switch (ACTIONID_MARK_TOGGLE) {
""" + case + r"""
    }}
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir tmp;
    assert(tmp.isValid());
    Actions actions;
    const auto expect = [&](const QString &text, int count) {
        actions.run();
        assert(!actions.messages.isEmpty() && actions.messages.last() == text);
        assert(actions.marks.count() == count);
        actions.messages.clear();
    };
    // No local mark file (unloaded/remote media): false must not say removed.
    expect("Could not change the mark.", 0);
    actions.marks.m_file = tmp.filePath("marks.json");
    expect("Marked 00:10", 1);
    QFile saved(actions.marks.m_file); assert(saved.open(QIODevice::ReadOnly));
    assert(QJsonDocument::fromJson(saved.readAll()).array().size() == 1);
    saved.close();
    expect("Mark removed", 0);
    // A directory cannot be atomically replaced with a regular mark file.
    actions.marks.m_file = tmp.path();
    expect("Could not change the mark.", 0);
    // Explicitly stopped: no shortcut action or notice.
    actions.p.started = false; actions.run(); assert(actions.messages.isEmpty());
}
"""

def flags(name, pkg_flag):
    return shlex.split(os.environ.get(name) or subprocess.check_output(
        ["pkg-config", pkg_flag, "Qt6Widgets"], text=True))

with TemporaryDirectory() as temp:
    source = Path(temp) / "mark_feedback.cpp"
    binary = Path(temp) / "mark_feedback"
    source.write_text(fixture)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    *flags("QT_CFLAGS", "--cflags"), str(source),
                    *flags("QT_LIBS", "--libs"), "-o", str(binary)], check=True)
    env = os.environ.copy()
    env.setdefault("QT_QPA_PLATFORM", "offscreen")
    subprocess.run([str(binary)], env=env, check=True)
print("mark shortcut feedback: PASS")
