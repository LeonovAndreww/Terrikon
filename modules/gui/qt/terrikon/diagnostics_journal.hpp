/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_DIAGNOSTICS_JOURNAL_HPP
#define TERRIKON_DIAGNOSTICS_JOURNAL_HPP

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

#ifdef _WIN32
# include <windows.h>
#endif

namespace terrikon::journal {

inline bool isLink(const QFileInfo &entry)
{
#ifdef _WIN32
    const auto path = QDir::toNativeSeparators(entry.absoluteFilePath());
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()));
    // Junctions and other reparse points are not all reported as symlinks.
    if (attributes != INVALID_FILE_ATTRIBUTES && attributes & FILE_ATTRIBUTE_REPARSE_POINT)
        return true;
#endif
    return entry.isSymLink();
}

enum class Folder { Safe, Missing, Unsafe };

inline Folder folderState(const QString &base, bool create)
{
    if (base.isEmpty() || !QDir::isAbsolutePath(base))
        return Folder::Unsafe;
    const auto root = QFileInfo(base);
    if (isLink(root) || (root.exists() && !root.isDir()))
        return Folder::Unsafe;
    if (!root.exists() && (!create || !QDir().mkpath(base)))
        return create ? Folder::Unsafe : Folder::Missing;
    QString path = base;
    for (const auto &name : { QStringLiteral("terrikon"), QStringLiteral("logs") })
    {
        const QDir parent(path);
        path = parent.filePath(name);
        const QFileInfo entry(path);
        if (isLink(entry))
            return Folder::Unsafe;
        if (!entry.exists() && (!create || !parent.mkdir(name)))
            return create ? Folder::Unsafe : Folder::Missing;
        const QFileInfo current(path);
        if (isLink(current) || !current.isDir())
            return Folder::Unsafe;
    }
    return Folder::Safe;
}

inline QString path(const QString &base)
{
    return base.isEmpty() ? QString() : QDir(base).filePath(QStringLiteral("terrikon/logs"));
}

// Delete only files written by the old or current journal, never recurse.
inline bool prune(const QString &base, bool clearCurrent)
{
    const auto state = folderState(base, false);
    if (state != Folder::Safe)
        return state == Folder::Missing;
    QDir dir(path(base));
    if (!dir.isReadable())
        return false;
    static const QRegularExpression oldName(QStringLiteral(
        "^[0-9]{4}-[0-9]{2}-[0-9]{2}_[0-9]{2}-[0-9]{2}-[0-9]{2}\\.log$"));
    static const QRegularExpression newName(QStringLiteral(
        "^journal-v2-[0-9]{4}-[0-9]{2}-[0-9]{2}_[0-9]{2}-[0-9]{2}-[0-9]{2}-[A-Za-z0-9]{6}\\.log$"));
    const auto entries = dir.entryInfoList({QStringLiteral("*.log")},
        QDir::Files | QDir::Hidden | QDir::System, QDir::Time);
    bool ok = true;
    unsigned kept = 0;
    for (const auto &entry : entries)
    {
        const QString name = entry.fileName();
        if (newName.match(name).hasMatch())
        {
            if (isLink(entry) || !entry.isFile())
                continue;
            if (!clearCurrent && ++kept <= 9)
                continue;
        }
        else if (!oldName.match(name).hasMatch() || isLink(entry) || !entry.isFile())
            continue;
        if (folderState(base, false) != Folder::Safe)
            return false;
        const QFileInfo current(dir.filePath(name));
        if (isLink(current) || !current.isFile())
            continue;
        if (!dir.remove(name) && QFileInfo::exists(current.absoluteFilePath()))
            ok = false;
    }
    return ok;
}

}
#endif
