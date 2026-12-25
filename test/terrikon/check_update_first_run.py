#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check startup scheduling and persistence without contacting an update service."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(os.environ.get("UPDATE_REPO", Path(__file__).resolve().parents[2]))
source = (repo / "modules/gui/qt/maininterface/mainctx.cpp").read_text()
start = source.index("    /* Checking for Terrikon updates")
end = source.index("\n#endif", start)
startup = source[start:end]
if "void MainCtx::markAutomaticUpdateNoticeShown()" in source:
    start = source.index("void MainCtx::markAutomaticUpdateNoticeShown()")
    end = source.index("void MainCtx::waitForCompatibilityNoticeFrame", start)
    actions = source[start:end]
else:
    actions = """
void MainCtx::markAutomaticUpdateNoticeShown() {}
bool MainCtx::dismissAutomaticUpdateNotice(bool) { return false; }
"""
program = r'''
#include <QCoreApplication>
#include <QDate>
#include <QSettings>
#include <QTemporaryDir>
#include <cassert>
#include <cstring>
struct UpdateModel {
    static inline int requests = 0;
    enum Status { UpToDate, NeedUpdate };
    static int currentRelease() { return 8; }
    Status updateStatus() { return UpToDate; }
    void updateStatusChanged() {}
    void checkUpdate() { ++requests; }
};
static bool configured = true, privacyAsk = false, failSave = false;
bool var_InheritBool(void*, const char* name) {
    return std::strcmp(name, "qt-updates-notif") == 0 ? configured : privacyAsk;
}
int var_InheritInteger(void*, const char*) { return 7; }
int config_GetInt(const char*) { return configured; }
void config_PutInt(const char*, int value) { configured = value; }
int config_SaveConfigFile(void*) { return failSave ? -1 : 0; }
class MainCtx {
public:
    QSettings settings;
    explicit MainCtx(const QString &path) : settings(path, QSettings::IniFormat) {}
    QSettings *getSettings() { return &settings; }
    UpdateModel *getUpdateModel() { return &model; }
    void startup() {
''' + startup + r'''
    }
    void markAutomaticUpdateNoticeShown();
    bool dismissAutomaticUpdateNotice(bool disable);
    void automaticUpdateNoticeChanged() {}
    void *p_intf = nullptr;
    bool m_automaticUpdateNotice = false, m_updateNoticeShown = false;
    UpdateModel model;
    template<class... Args> void connect(Args&&...) {}
};
''' + actions + r'''
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    assert(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("profile.ini"));
    {
        MainCtx first(path);
        first.startup();
        assert(first.m_automaticUpdateNotice && UpdateModel::requests == 0);
        // Closing before any rendered frame must not consume the notice.
    }
    {
        MainCtx first(path);
        first.startup();
        assert(first.m_automaticUpdateNotice && UpdateModel::requests == 0);
        first.markAutomaticUpdateNoticeShown();
        assert(first.m_updateNoticeShown && UpdateModel::requests == 0);
    }
    {
        MainCtx next(path);
        next.startup();
        assert(!next.m_automaticUpdateNotice && UpdateModel::requests == 1);
        next.settings.setValue("updatedate", QDate::currentDate());
        next.startup();
        assert(UpdateModel::requests == 1); // existing cadence unchanged
    }
    const QString other = dir.filePath(QStringLiteral("other.ini"));
    {
        MainCtx first(other);
        first.startup();
        assert(first.m_automaticUpdateNotice);
        failSave = true;
        assert(!first.dismissAutomaticUpdateNotice(true));
        assert(configured && first.m_automaticUpdateNotice);
        failSave = false;
        assert(first.dismissAutomaticUpdateNotice(true));
        assert(!configured && !first.m_automaticUpdateNotice);
    }
    {
        MainCtx next(other);
        next.startup();
        assert(!next.m_automaticUpdateNotice && UpdateModel::requests == 1);
    }
    configured = true;
    privacyAsk = true;
    MainCtx privacy(dir.filePath(QStringLiteral("privacy.ini")));
    privacy.startup();
    assert(!privacy.m_automaticUpdateNotice && UpdateModel::requests == 1);
}
'''
with TemporaryDirectory() as td:
    test = Path(td) / "test.cpp"
    test.write_text(program)
    cflags = shlex.split(os.environ.get("QT_CFLAGS") or subprocess.check_output(
        ["pkg-config", "--cflags", "Qt6Core"], text=True))
    libs = shlex.split(os.environ.get("QT_LIBS") or subprocess.check_output(
        ["pkg-config", "--libs", "Qt6Core"], text=True))
    out = Path(td) / "check"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC", "-Wall",
                    "-Wextra", "-Werror", *cflags, str(test), *libs, "-o", str(out)], check=True)
    subprocess.run([str(out)], check=True)
print("PASS first visible notice, deferred automatic check, opt-out, failed save, cadence")
