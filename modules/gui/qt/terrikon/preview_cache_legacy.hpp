/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QLockFile>
#include <QTemporaryDir>
#include <algorithm>
#ifdef Q_OS_LINUX
# include <unistd.h>
#endif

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

struct ProcessInventory {
    bool known = false;
    bool player = false;
    bool helper = false;
};

inline void classify(ProcessInventory &inventory, QString name, const QString &own)
{
    name = name.toLower();
    if (name.endsWith(QStringLiteral(" (deleted)")))
        name.chop(10);
    if (name.endsWith(QStringLiteral(".exe")))
        name.chop(4);
    inventory.player |= name == own || name == QStringLiteral("terrikon") ||
                        name == QStringLiteral("vlc") || name == QStringLiteral("vlc-bin");
    inventory.helper |= name == QStringLiteral("ffmpeg");
}

// Legacy releases did not hold cache leases or record helper identities.
// Use a conservative local inventory: no old player for published data,
// and no known FFmpeg producer for otherwise-recognized private stages.
// Not a cross-machine lock or protection against renamed old executables.
inline ProcessInventory processInventory()
{
    ProcessInventory inventory;
    [[maybe_unused]] const QString own = QFileInfo(QCoreApplication::applicationFilePath()).completeBaseName().toLower();
#ifdef Q_OS_WIN
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return inventory;
    PROCESSENTRY32W item{};
    item.dwSize = sizeof(item);
    if (Process32FirstW(snapshot, &item))
    {
        do
        {
            if (item.th32ProcessID != GetCurrentProcessId())
                classify(inventory, QString::fromWCharArray(item.szExeFile), own);
        } while (Process32NextW(snapshot, &item));
        inventory.known = GetLastError() == ERROR_NO_MORE_FILES;
    }
    CloseHandle(snapshot);
#elif defined(Q_OS_LINUX)
    QDir proc(QStringLiteral("/proc"));
    if (!proc.exists() || !proc.isReadable())
        return inventory;
    inventory.known = true;
    for (const QString &name : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        bool ok = false;
        const auto pid = name.toLongLong(&ok);
        if (!ok || pid == QCoreApplication::applicationPid())
            continue;
        QFile comm(proc.filePath(name + QStringLiteral("/comm")));
        const bool hasComm = comm.open(QIODevice::ReadOnly);
        if (hasComm)
            classify(inventory, QString::fromLocal8Bit(comm.read(256)).trimmed(), own);
        // comm is truncated by Linux; the executable basename is a second
        // check, without reading command lines or media paths.
        const QFileInfo executable(proc.filePath(name + QStringLiteral("/exe")));
        const QString target = executable.symLinkTarget();
        if (!target.isEmpty())
            classify(inventory, QFileInfo(target).fileName(), own);
        if (!hasComm && target.isEmpty())
        {
            // A disappearing process is normal. An inaccessible live
            // process of this user makes the inventory inconclusive.
            const QFileInfo process(proc.filePath(name));
            if (process.exists() && process.ownerId() == unsigned(geteuid()))
                inventory.known = false;
        }
    }
#endif
    return inventory;
}

inline QFileInfoList children(const QDir &dir)
{
    return dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
}

inline bool waveformEntry(const QDir &dir)
{
    const QFileInfo directory(dir.absolutePath());
    if (!directory.isDir() || link(directory))
        return false;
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
    const QFileInfo directory(dir.absolutePath());
    if (!directory.isDir() || link(directory))
        return false;
    static const QRegularExpression sheet(QStringLiteral("^sheet-[0-9]{3,5}\\.jpg$"));
    for (const auto &file : children(dir))
        if (link(file) || !file.isFile() ||
            (file.fileName() != QStringLiteral("index.txt") && !sheet.match(file.fileName()).hasMatch()))
            return false;
    return true;
}

inline bool thumbnailEntry(const QDir &dir, bool allowStages)
{
    const QFileInfo directory(dir.absolutePath());
    if (!directory.isDir() || link(directory))
        return false;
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
        else if (file.isDir() && allowStages &&
                 QRegularExpression(QStringLiteral("^staging-[A-Za-z0-9]{6}$")).match(name).hasMatch())
        {
            if (!thumbnailPass(QDir(file.absoluteFilePath())))
                return false;
        }
        else if (file.isDir() &&
                 QRegularExpression(QStringLiteral("^corrupt-[A-Za-z0-9]{6}$")).match(name).hasMatch())
        {
            const auto contents = children(QDir(file.absoluteFilePath()));
            if (!contents.isEmpty() &&
                (contents.size() != 1 || contents.first().fileName() != QStringLiteral("entry")
                 || link(contents.first()) || !contents.first().isDir()
                 || !thumbnailPass(QDir(contents.first().absoluteFilePath()))))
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
        const bool waves = kind == QStringLiteral("waveforms-v2");
        const auto recognized = [waves](const QDir &entry, bool allowStages) {
            return waves ? waveformEntry(entry) : thumbnailEntry(entry, allowStages);
        };
        static const QRegularExpression retiredName(QStringLiteral("^retired-[A-Za-z0-9]{6}$"));
        QFileInfoList candidates;
        for (const auto &entry : children(root))
            if (entryName(entry.fileName()) || retiredName.match(entry.fileName()).hasMatch())
                candidates.append(entry);

        // Inventory twice per bounded batch, not once per entry. The
        // second check is immediately before withdrawing verified names.
        constexpr qsizetype batchSize = 32;
        for (qsizetype offset = 0; offset < candidates.size(); offset += batchSize)
        {
            const auto before = processInventory();
            if (!before.known || before.player)
            {
                complete = false;
                break;
            }
            QFileInfoList verified;
            const auto end = std::min(offset + batchSize, candidates.size());
            for (qsizetype i = offset; i < end; ++i)
            {
                const auto &entry = candidates.at(i);
                if (link(entry) || !entry.isDir())
                {
                    complete = false;
                    continue;
                }
                if (retiredName.match(entry.fileName()).hasMatch())
                {
                    const auto contents = children(QDir(entry.absoluteFilePath()));
                    if (!contents.isEmpty() &&
                        (contents.size() != 1 || contents.first().fileName() != QStringLiteral("entry")
                         || link(contents.first()) || !contents.first().isDir()
                         || !recognized(QDir(contents.first().absoluteFilePath()), !before.helper)))
                    {
                        complete = false;
                        continue;
                    }
                }
                else if (!recognized(QDir(entry.absoluteFilePath()), !before.helper))
                {
                    complete = false;
                    continue;
                }
                verified.append(entry);
            }
            if (verified.isEmpty())
                continue;
            const auto after = processInventory();
            if (!after.known || after.player)
            {
                complete = false;
                break;
            }
            for (const auto &entry : verified)
            {
                const QFileInfo current(entry.absoluteFilePath());
                if (link(current) || !current.isDir())
                {
                    complete = false;
                    continue;
                }
                if (retiredName.match(entry.fileName()).hasMatch())
                {
                    const QDir retired(entry.absoluteFilePath());
                    const auto contents = children(retired);
                    if ((!contents.isEmpty() &&
                         (contents.size() != 1 || contents.first().fileName() != QStringLiteral("entry")
                          || link(contents.first()) || !contents.first().isDir()
                          || !recognized(QDir(contents.first().absoluteFilePath()), !after.helper)))
                        || !QDir(retired.absolutePath()).removeRecursively())
                        complete = false;
                    continue;
                }
                if (!recognized(QDir(entry.absoluteFilePath()), !after.helper))
                {
                    complete = false;
                    continue;
                }
                QTemporaryDir trash(root.filePath(QStringLiteral("retired-XXXXXX")));
                if (!trash.isValid() ||
                    !QDir().rename(entry.absoluteFilePath(), trash.filePath(QStringLiteral("entry"))))
                {
                    complete = false;
                    continue;
                }
                const QDir moved(trash.filePath(QStringLiteral("entry")));
                if (!recognized(moved, !after.helper) || !trash.remove())
                {
                    trash.setAutoRemove(false);
                    complete = false;
                }
            }
        }
    }
    return complete;
}
}
}
