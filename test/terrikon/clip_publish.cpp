/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/clip_publish.hpp"
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <cassert>
#include <thread>

using namespace terrikon;
namespace fs = std::filesystem;

static fs::path native(const QString &path)
{
#ifdef _WIN32
    return path.toStdWString();
#else
    return QFile::encodeName(path).constData();
#endif
}

static void write(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    assert(file.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    assert(file.write(bytes) == bytes.size());
    file.close();
}

static QByteArray read(const QString &path)
{
    QFile file(path);
    assert(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

int main()
{
    QTemporaryDir destination;
    assert(destination.isValid());
    const QString part = destination.filePath(QStringLiteral("part.mp4"));
    const QString output = destination.filePath(QStringLiteral("clip.mp4"));
    write(part, "finished clip");
    write(output, "existing clip");
    assert(publishNewClip(native(part), native(output)) == ClipPublish::Occupied);
    assert(read(part) == "finished clip" && read(output) == "existing clip");

    // Simulate a sharing violation while an asynchronously terminated
    // child still owns the file, then let the real Qt directory remove it.
    {
        QTemporaryDir stage(destination.filePath(QStringLiteral(".terrikon-clip-XXXXXX")));
        assert(stage.isValid());
        const QString path = stage.path();
        write(stage.filePath(QStringLiteral("clip.mp4")), "partial");
        unsigned removals = 0, waited = 0;
        removeClipStage(stage, [&](QTemporaryDir &dir) {
            return ++removals >= 3 && dir.remove();
        }, [&](unsigned delay) { waited += delay; });
        assert(removals == 3 && waited == 3 && !QFileInfo::exists(path));
        assert(read(output) == "existing clip");
    }
    {
        QString path;
        {
            auto stage = makeClipStage(destination.filePath(QStringLiteral(".terrikon-clip-XXXXXX")));
            path = stage->path();
            write(stage->filePath(QStringLiteral("clip.mp4")), "finished");
            preserveFinishedClip(*stage);
        }
        assert(QFileInfo::exists(path));
    }
    {
        QTemporaryDir stage;
        unsigned attempts = 0, waited = 0;
        removeClipStage(stage, [&](QTemporaryDir &) { ++attempts; return false; },
                        [&](unsigned delay) { waited += delay; });
        assert(attempts == 8 && waited == 127 && stage.autoRemove());
    }
#ifdef _WIN32
    {
        // Native Windows fixture: keep the partial file non-share-delete
        // until after the first deletion attempt.
        auto stage = makeClipStage(destination.filePath(QStringLiteral(".terrikon-clip-XXXXXX")));
        const auto path = stage->path();
        const auto part = stage->filePath(QStringLiteral("clip.mp4"));
        write(part, "partial");
        HANDLE file = CreateFileW(native(part).c_str(), GENERIC_READ,
                                  FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        assert(file != INVALID_HANDLE_VALUE);
        assert(!stage->remove());
        std::thread release([file] { QThread::msleep(8); CloseHandle(file); });
        stage.reset();
        release.join();
        assert(!QFileInfo::exists(path));
    }
#endif

#ifndef _WIN32
    unsigned linkCalls = 0;
    const auto unsupportedLink = [&](const fs::path &, const fs::path &) {
        ++linkCalls;
        return std::make_error_code(std::errc::operation_not_supported);
    };
    // A real atomic rename should work even on the policy fixture where
    // hard links are unavailable. A collision does not invoke another primitive.
    assert(detail::publishPosix(native(part), native(output),
                                detail::renameNoReplace, unsupportedLink)
           == ClipPublish::Occupied);
    assert(linkCalls == 0);
    const QString atomicOutput = destination.filePath(QStringLiteral("atomic.mp4"));
    assert(detail::publishPosix(native(part), native(atomicOutput),
                                detail::renameNoReplace, unsupportedLink)
           == ClipPublish::Published);
    assert(linkCalls == 0 && !QFileInfo::exists(part) &&
           read(atomicOutput) == "finished clip");

    write(part, "finished clip");
    const auto unsupportedRename = [](const fs::path &, const fs::path &) {
        return std::make_error_code(std::errc::function_not_supported);
    };
    const QString fallback = destination.filePath(QStringLiteral("fallback.mp4"));
    assert(detail::publishPosix(native(part), native(fallback),
                                unsupportedRename, detail::linkNoReplace)
           == ClipPublish::Published);
    assert(read(fallback) == "finished clip" && read(part) == "finished clip");
    assert(detail::publishPosix(native(part), native(output),
                                unsupportedRename, detail::linkNoReplace)
           == ClipPublish::Occupied);
    assert(read(output) == "existing clip");

    const auto deniedRename = [](const fs::path &, const fs::path &) {
        return std::make_error_code(std::errc::permission_denied);
    };
    const QString denied = destination.filePath(QStringLiteral("denied.mp4"));
    assert(detail::publishPosix(native(part), native(denied),
                                deniedRename, unsupportedLink) == ClipPublish::Failed);
    assert(linkCalls == 0 && !QFileInfo::exists(denied));

    QString retained;
    {
        // A finished private stage stays intact when neither atomic primitive
        // is available. The destination never becomes visible, even briefly.
        QTemporaryDir staging(destination.filePath(QStringLiteral("stage-XXXXXX")));
        assert(staging.isValid());
        retained = staging.filePath(QStringLiteral("clip.mp4"));
        write(retained, "retained complete clip");
        const QString absent = destination.filePath(QStringLiteral("absent.mp4"));
        assert(detail::publishPosix(native(retained), native(absent),
                                    unsupportedRename, unsupportedLink)
               == ClipPublish::Failed);
        assert(linkCalls == 1 && !QFileInfo::exists(absent));
        preserveFinishedClip(staging);
    }
    assert(read(retained) == "retained complete clip");
#else
    assert(QFile::remove(output));
    assert(publishNewClip(native(part), native(output)) == ClipPublish::Published);
    assert(!QFileInfo::exists(part) && read(output) == "finished clip");
#endif
}
