/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/crash_dump_preference.hpp"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cassert>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace terrikon::crashDumpPreference;
    QTemporaryDir a, b;
    assert(a.isValid() && b.isValid());
    assert(enabled(a.path()) == true);
    assert(enabled(b.path()) == true);
    assert(setEnabled(a.path(), false));
    assert(enabled(a.path()) == false);
    assert(QFileInfo(path(a.path())).size() == 0);
    assert(enabled(b.path()) == true);
    assert(setEnabled(a.path(), false)); // idempotent
    assert(setEnabled(a.path(), true));
    assert(enabled(a.path()) == true);
    assert(setEnabled(a.path(), true));
    assert(!QFileInfo::exists(path(a.path())));
    assert(!setEnabled(QString(), false));
    assert(!setEnabled(a.filePath(QStringLiteral("absent")), false));

    // Never overwrite or delete an unexpected file at the marker path.
    QFile unexpected(path(a.path()));
    assert(unexpected.open(QIODevice::WriteOnly));
    assert(unexpected.write("fixture") == 7);
    unexpected.close();
    assert(!enabled(a.path()).has_value());
    assert(!setEnabled(a.path(), true));
    assert(!setEnabled(a.path(), false));
    assert(unexpected.open(QIODevice::ReadOnly));
    assert(unexpected.readAll() == "fixture");
    unexpected.close();
    assert(unexpected.remove());
    assert(QDir().mkpath(path(a.path())));
    assert(!enabled(a.path()).has_value());
    assert(!setEnabled(a.path(), false));
    assert(!setEnabled(a.path(), true));
    assert(QFileInfo(path(a.path())).isDir());
}
