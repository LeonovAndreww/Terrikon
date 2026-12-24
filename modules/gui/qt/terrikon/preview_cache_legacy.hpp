/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QLockFile>
#include <QTemporaryDir>

#ifdef Q_OS_WIN
# include <windows.h>
# include <tlhelp32.h>
#endif

namespace terrikon {
namespace legacy_preview_cache {

inline bool link(const QFileInfo &info)
{
    return info.isSymLink() || info.isJunction();
}

inline bool entryName(const QString &name)
{
    static const QRegularExpression sha(QStringLiteral("^[0-9a-f]{16}$"));
    return sha.match(name).hasMatch();
}

inline bool playerName(QString name)
{
    name = name.toLower();
    if (name.endsWith(QStringLiteral(".exe")))
        name.chop(4);
    QString own = QFileInfo(QCoreApplication::applicationFilePath()).completeBaseName().toLower();
    return name == own || name == QStringLiteral("terrikon") || name == QStringLiteral("vlc")
        || name == QStringLiteral("vlc-bin");
}

// Legacy releases did not hold a cache lease. Be conservative: never
// clean their published data while another known player is running.
// This is not a cross-machine lock or protection against renamed old apps.
inline bool noOtherPlayer()
{
#ifdef Q_OS_WIN
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return false;
    PROCESSENTRY32W item{};
    item.dwSize = sizeof(item);
    bool idle = Process32FirstW(snapshot, &item);
    if (idle)
    {
        do
        {
            if (item.th32ProcessID != GetCurrentProcessId() &&
                playerName(QString::fromWCharArray(item.szExeFile)))
            {
                idle = false;
                break;
            }
        } while (Process32NextW(snapshot, &item));
        if (idle && GetLastError() != ERROR_NO_MORE_FILES)
            idle = false;
    }
    CloseHandle(snapshot);
    return idle;
#elif defined(Q_OS_LINUX)
    QDir proc(QStringLiteral("/proc"));
    if (!proc.exists() || !proc.isReadable())
        return false;
    for (const QString &name : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        bool ok = false;
        const auto pid = name.toLongLong(&ok);
        if (!ok || pid == QCoreApplication::applicationPid())
            continue;
        QFile comm(proc.filePath(name + QStringLiteral("/comm")));
        if (comm.open(QIODevice::ReadOnly) &&
            playerName(QString::fromLocal8Bit(comm.read(256)).trimmed()))
            return false;
        // comm is truncated by Linux; the executable basename is a second
        // check, without reading command lines or media paths.
        const QFileInfo executable(proc.filePath(name + QStringLiteral("/exe")));
        if (executable.isSymLink() && playerName(QFileInfo(executable.symLinkTarget()).fileName()))
            return false;
    }
    return true;
#else
    return false; // No reliable local process inventory.
#endif
}

inline QFileInfoList children(const QDir &dir)
{
    return dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
}

inline bool waveformEntry(const QDir &dir)
{
    static const QRegularExpression track(QStringLiteral("^track-(0|[1-9][0-9]?)\\.f32$"));
    for (const auto &file : children(dir))
    {
        const auto match = track.match(file.fileName());
        if (!match.hasMatch() || match.captured(1).toInt() >= 64 || link(file) || !file.isFile())
            return false;
    }
    return true;
}

inline bool thumbnailPass(const QDir &dir)
{
    static const QRegularExpression sheet(QStringLiteral("^sheet-[0-9]{3,5}\\.jpg$"));
    for (const auto &file : children(dir))
        if (link(file) || !file.isFile() ||
            (file.fileName() != QStringLiteral("index.txt") && !sheet.match(file.fileName()).hasMatch()))
            return false;
    return true;
}

inline bool thumbnailEntry(const QDir &dir)
{
    const QStringList passes{QStringLiteral("quick"), QStringLiteral("quick-rows"),
                             QStringLiteral("key"), QStringLiteral("dense")};
    for (const auto &file : children(dir))
    {
        const QString name = file.fileName();
        if (link(file))
            return false;
        if (file.isDir() && passes.contains(name))
        {
            if (!thumbnailPass(QDir(file.absoluteFilePath())))
                return false;
        }
        else if (file.isFile() && name.endsWith(QStringLiteral(".lock")) &&
                 passes.contains(name.chopped(5)))
        {
            QLockFile lock(file.absoluteFilePath());
            lock.setStaleLockTime(0);
            if (!lock.tryLock(0))
                return false;
        }
        else
            return false; // staging, corrupt copies and unknown files stay.
    }
    return true;
}

inline bool clear(const QString &profile)
{
    if (profile.isEmpty() || !QDir::isAbsolutePath(profile) || link(QFileInfo(profile)))
        return false;
    const QFileInfo cache(QDir(profile).filePath(QStringLiteral("cache")));
    if (link(cache))
        return false;
    if (!cache.exists())
        return true;
    if (!cache.isDir())
        return false;

    bool complete = true;
    for (const auto &kind : {QStringLiteral("waveforms-v2"), QStringLiteral("thumbnails-v2")})
    {
        const QFileInfo info(QDir(cache.absoluteFilePath()).filePath(kind));
        if (link(info) || (info.exists() && !info.isDir()))
        {
            complete = false;
            continue;
        }
        if (!info.exists())
            continue;
        const QDir root(info.absoluteFilePath());
        for (const auto &entry : children(root))
        {
            if (!entryName(entry.fileName()))
                continue; // Not Terrikon's legacy cache namespace.
            if (link(entry) || !entry.isDir() || !noOtherPlayer())
            {
                complete = false;
                continue;
            }
            const bool waves = kind == QStringLiteral("waveforms-v2");
            if (!(waves ? waveformEntry(QDir(entry.absoluteFilePath()))
                        : thumbnailEntry(QDir(entry.absoluteFilePath()))))
            {
                complete = false;
                continue;
            }
            // Make old names unavailable immediately without recursively
            // touching a potentially live or unrecognized path.
            QTemporaryDir trash(root.filePath(QStringLiteral("retired-XXXXXX")));
            if (!trash.isValid() || !noOtherPlayer()
                || !QDir().rename(entry.absoluteFilePath(), trash.filePath(QStringLiteral("entry"))))
            {
                complete = false;
                continue;
            }
            const QDir moved(trash.filePath(QStringLiteral("entry")));
            if (!(waves ? waveformEntry(moved) : thumbnailEntry(moved)) || !trash.remove())
            {
                trash.setAutoRemove(false);
                complete = false;
            }
        }
    }
    return complete;
}
}
}
