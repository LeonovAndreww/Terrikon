#include "util/model_recovery_snapshot.hpp"

#include <QCoreApplication>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>

#include <cassert>
#include <cstdio>

static const QByteArray oldQueue = "#EXTM3U\r\nfile:///first.mp4\r\n";
static const QByteArray newQueue = "#EXTM3U\nfile:///second.mp4\n";
static const QByteArray broken = "#EXTM3U\nfile:///incomplete";

static bool write(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        && file.write(bytes) == bytes.size() && file.flush();
}

static QByteArray read(const QString &path)
{
    QFile file(path);
    assert(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 2)
    {
        recovery::saveSnapshot(app.arguments().last(), [](const QString &staged) {
            assert(write(staged, broken));
            std::puts("staged");
            std::fflush(stdout);
            QThread::sleep(60);
            return false;
        });
        return 1;
    }

    const QTemporaryDir directory;
    assert(directory.isValid());
    const auto path = directory.filePath(QStringLiteral("очередь"));
    const auto legacy = recovery::previousSnapshot(path);
    assert(write(legacy, oldQueue));
    assert(write(path + QStringLiteral(".part"), newQueue));
    assert(recovery::snapshotToRestore(path) == legacy);
    assert(write(legacy, broken));
    assert(recovery::snapshotToRestore(path).isEmpty());
    assert(write(legacy, oldQueue));
    assert(write(path, broken));
    assert(recovery::snapshotToRestore(path) == legacy);
    assert(write(path, oldQueue));
    assert(recovery::snapshotToRestore(path) == path);
    assert(!recovery::saveSnapshot(path, [](const QString &staged) {
        assert(write(staged, newQueue));
        return false;
    }));
    assert(!recovery::saveSnapshot(path, [](const QString &staged) { return write(staged, broken); }));
    assert(read(path) == oldQueue && read(legacy) == oldQueue);

    QProcess interrupted;
    interrupted.start(app.applicationFilePath(), {path});
    assert(interrupted.waitForReadyRead(5000));
    assert(interrupted.readAllStandardOutput().trimmed() == "staged");
    interrupted.kill();
    assert(interrupted.waitForFinished(5000));
    assert(read(path) == oldQueue && recovery::snapshotToRestore(path) == path);

    assert(recovery::saveSnapshot(path, [](const QString &staged) { return write(staged, newQueue); }));
    assert(read(path) == newQueue && !QFileInfo::exists(legacy));
    assert(write(legacy, oldQueue));
    recovery::removeSnapshots(path);
    assert(!QFileInfo::exists(path) && !QFileInfo::exists(legacy));
    assert(recovery::snapshotToRestore(path).isEmpty()); // Never restore .part.
}
