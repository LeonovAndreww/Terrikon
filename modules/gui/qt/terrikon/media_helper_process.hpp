/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_MEDIA_HELPER_PROCESS_HPP
#define TERRIKON_MEDIA_HELPER_PROCESS_HPP

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QVariant>
#include <atomic>
#ifdef Q_OS_WIN
# include <windows.h>
#elif defined(Q_OS_UNIX)
# include <signal.h>
# include <sys/types.h>
#endif

namespace terrikon {

// Workers own their QProcess and must cancel it on that thread. An epoch
// closes admission and makes all processes launched before shutdown stale.
inline std::atomic<qulonglong> &mediaHelperEpoch()
{
    static std::atomic<qulonglong> value{0};
    return value;
}

inline void closeMediaHelpers() { mediaHelperEpoch().fetch_or(1); }
inline void openMediaHelpers()
{
    auto value = mediaHelperEpoch().load();
    while ((value & 1) && !mediaHelperEpoch().compare_exchange_weak(value, value + 1))
        ;
}

inline bool mediaHelperStopRequested(const QProcess &process)
{
    const auto epoch = process.property("_terrikonMediaEpoch");
    const auto current = mediaHelperEpoch().load();
    return (current & 1) || (epoch.isValid() && epoch.toULongLong() != current);
}

inline bool helperPathEqual(const QString &a, const QString &b)
{
#ifdef Q_OS_WIN
    constexpr auto mode = Qt::CaseInsensitive;
#else
    constexpr auto mode = Qt::CaseSensitive;
#endif
    return QDir::cleanPath(QDir::fromNativeSeparators(a))
        .compare(QDir::cleanPath(QDir::fromNativeSeparators(b)), mode) == 0;
}

inline QString mediaSystemDirectory()
{
#ifdef Q_OS_WIN
    wchar_t buffer[32768];
    const UINT count = GetSystemDirectoryW(buffer, sizeof(buffer) / sizeof(*buffer));
    if (count && count < sizeof(buffer) / sizeof(*buffer))
        return QString::fromWCharArray(buffer, count);
#endif
    return {};
}

// Hosted libVLC, tests, renamed binaries and custom PATH installations keep
// their previous direct process behavior. The launcher mode itself accepts
// only fixed executable names and package/profile/system locations.
inline bool mediaHelperEligible(const QString &launcher, const QString &program)
{
    if (!QFileInfo(launcher).isAbsolute() || !QFileInfo(program).isAbsolute())
        return false;
    const QString player = QFileInfo(launcher).fileName();
    QString name = QFileInfo(program).fileName();
#ifdef Q_OS_WIN
    if (player.compare(QStringLiteral("terrikon.exe"), Qt::CaseInsensitive) != 0)
        return false;
    name = name.toLower();
    if (!name.endsWith(QStringLiteral(".exe")))
        return false;
    name.chop(4);
#else
    if (player != QStringLiteral("terrikon") && player != QStringLiteral("terrikon-static"))
        return false;
#endif
    if (name != QStringLiteral("ffmpeg") && name != QStringLiteral("ffprobe")
        && name != QStringLiteral("yt-dlp") && name != QStringLiteral("curl")
        && name != QStringLiteral("tar"))
        return false;
    const QString basename = QFileInfo(program).fileName();
    const bool system = name == QStringLiteral("curl") || name == QStringLiteral("tar");
    const auto matches = [&](const QString &directory) {
        return !directory.isEmpty() && helperPathEqual(program, QDir(directory).filePath(basename));
    };
#ifdef Q_OS_WIN
    if (system)
        return matches(mediaSystemDirectory());
#else
    if (matches(QStringLiteral("/usr/bin")) || matches(QStringLiteral("/usr/local/bin"))
        || matches(QStringLiteral("/bin")))
        return true;
    if (system)
        return false;
#endif
    const QString appDir = QFileInfo(launcher).absolutePath();
    const QString local = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                          + QStringLiteral("/terrikon/tools");
    return matches(appDir) || matches(QDir(appDir).filePath(QStringLiteral("tools"))) || matches(local);
}

// Store the original command for multi-pass producers; QProcess::program()
// refers to the supervisor after wrapping.
inline QString mediaHelperProgram(const QProcess &process)
{
    const QVariant original = process.property("_terrikonMediaTool");
    return original.isValid() ? original.toString() : process.program();
}

inline void startMediaHelperWithLauncher(QProcess &process, const QString &launcher,
                                         const QString &program, const QStringList &arguments)
{
    const auto epoch = mediaHelperEpoch().load();
    process.setProperty("_terrikonMediaEpoch", QVariant::fromValue(epoch));
    if (epoch & 1)
    {
        process.start(QString{}, QStringList{});
        return;
    }
    const bool supervised = mediaHelperEligible(launcher, program);
    process.setProperty("_terrikonMediaTool", program);
    process.setProperty("_terrikonSupervisedHelper", supervised);
#ifdef Q_OS_UNIX
    auto params = process.unixProcessParameters();
    params.flags |= QProcess::UnixProcessFlag::CreateNewSession;
    process.setUnixProcessParameters(params);
    process.setProperty("_terrikonMediaGroup", true);
#endif
    if (supervised)
    {
        QStringList wrapped{QStringLiteral("--internal-terrikon-media-helper"),
                            QString::number(QCoreApplication::applicationPid()),
                            QDir::toNativeSeparators(program)};
        wrapped.append(arguments);
        process.start(launcher, wrapped);
    }
    else
        process.start(program, arguments);
}

inline void startMediaHelper(QProcess &process, const QString &program, const QStringList &arguments)
{
    startMediaHelperWithLauncher(process, QCoreApplication::applicationFilePath(), program, arguments);
}

inline void startMediaHelper(QProcess &process)
{
    // Do not pass references into QProcess::start(), which changes these.
    const auto program = process.program();
    const auto arguments = process.arguments();
    startMediaHelper(process, program, arguments);
}

inline void killMediaHelper(QProcess *process)
{
    if (!process || process->state() == QProcess::NotRunning)
        return;
#ifdef Q_OS_UNIX
    if (process->processId() > 0)
    {
        if (process->property("_terrikonSupervisedHelper").toBool())
        {
            // The supervisor handles TERM by force-killing the tool's own
            // group, then exits without waiting for blocked media I/O.
            process->terminate();
            return;
        }
        if (process->property("_terrikonMediaGroup").toBool())
            ::kill(-static_cast<pid_t>(process->processId()), SIGKILL);
    }
#endif
    // Closing the Windows supervisor terminates its non-inheritable Job.
    process->kill();
}

}
#endif
