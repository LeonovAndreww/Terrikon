#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the real shutdown action without opening a network connection."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = Path(os.environ.get("UPDATE_SHUTDOWN_SOURCE", root / "modules/gui/qt/dialogs/help/help.cpp")).read_text()

def body(signature, fallback):
    if signature not in source:
        return fallback
    start = source.index(signature)
    brace = source.index("{", start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]

interrupt = body("void interruptJobs()", "void interruptJobs() {}")
shutdown = body("void UpdateModel::beginShutdown()", "void UpdateModel::beginShutdown() {}")
fixture = r"""
#include <vector>
#include <cassert>
#include <cstdio>
struct Job {
    int stopped = 0;
    void stop() { ++stopped; }
};
struct UpdateModelPrivate {
    Job m_job;
    std::vector<Job> m_retired{3};
    unsigned m_generation = 11;
    bool m_stopping = false;
""" + interrupt + r"""
};
struct UpdateModel {
    UpdateModelPrivate storage;
    void beginShutdown();
};
#define Q_D(Type) auto *d = &storage
""" + shutdown + r"""
int main() {
    UpdateModel model;
    model.beginShutdown();
    assert(model.storage.m_stopping);
    assert(model.storage.m_generation == 12);
    assert(model.storage.m_job.stopped == 1);
    for (const auto &job : model.storage.m_retired)
        assert(job.stopped == 1);
    model.beginShutdown();
    assert(model.storage.m_generation == 12 && model.storage.m_job.stopped == 1);
    std::puts("PASS updater shutdown: all current/retired jobs interrupted once, generation revoked");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    file = Path(tmp) / "fixture.cpp"
    file.write_text(fixture)
    binary = Path(tmp) / "fixture"
    subprocess.run([os.getenv("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    str(file), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
