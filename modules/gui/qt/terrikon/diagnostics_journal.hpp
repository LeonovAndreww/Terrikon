/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_DIAGNOSTICS_JOURNAL_HPP
#define TERRIKON_DIAGNOSTICS_JOURNAL_HPP

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>
#include <system_error>
#include <thread>
#include <utility>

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

inline Folder folderState(const QString &base, bool create,
                          const QString &kind = QStringLiteral("logs"))
{
    if (base.isEmpty() || !QDir::isAbsolutePath(base))
        return Folder::Unsafe;
    const auto root = QFileInfo(base);
    if (isLink(root) || (root.exists() && !root.isDir()))
        return Folder::Unsafe;
    if (!root.exists() && (!create || !QDir().mkpath(base)))
        return create ? Folder::Unsafe : Folder::Missing;
    QString path = base;
    for (const auto &name : { QStringLiteral("terrikon"), kind })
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


inline QString dumpPath(const QString &base)
{
    return base.isEmpty() ? QString() : QDir(base).filePath(QStringLiteral("terrikon/crashes"));
}

// Only completed files with the exact names written by either Terrikon
// dump writer belong to retention. Manual journal clearing is hang-only.
inline bool pruneDumps(const QString &base, bool clearHangOnly)
{
    const auto kind = QStringLiteral("crashes");
    const auto state = folderState(base, false, kind);
    if (state != Folder::Safe)
        return state == Folder::Missing;
    QDir dir(dumpPath(base));
    if (!dir.isReadable())
        return false;
    static const QRegularExpression hangName(QStringLiteral(
        "\\Ahang-[0-9]{8}-[0-9]{6}\\.dmp\\z"));
    static const QRegularExpression crashName(QStringLiteral(
        "\\Aterrikon-[0-9]{8}-[0-9]{6}-[0-9]{3}-[0-9]+(?:-threads)?\\.dmp\\z"));
    bool ok = true;
    unsigned kept = 0;
    for (const auto &entry : dir.entryInfoList({QStringLiteral("*.dmp")},
             QDir::Files | QDir::Hidden | QDir::System, QDir::Time))
    {
        const bool hang = hangName.match(entry.fileName()).hasMatch();
        const bool crash = !clearHangOnly && crashName.match(entry.fileName()).hasMatch();
        if ((!hang && !crash) || isLink(entry) || !entry.isFile())
            continue;
        if (!clearHangOnly && ++kept <= 10)
            continue;
        if (folderState(base, false, kind) != Folder::Safe)
            return false;
        const QFileInfo current(dir.filePath(entry.fileName()));
        if (isLink(current) || !current.isFile())
            continue;
        if (!dir.remove(entry.fileName()) && QFileInfo::exists(current.absoluteFilePath()))
            ok = false;
    }
    return ok;
}

// DbgHelp can take longer than the observer's sampling interval. Keep
// the observer alive while the one permitted dump is being written. The
// owner joins the task before releasing diagnostic state.
class HangDumpTask
{
public:
    ~HangDumpTask()
    {
        if (m_worker.joinable())
            m_worker.join();
    }

    bool attempted() const { return m_attempted; }

    template <typename Fn>
    bool start(Fn &&write)
    {
        if (m_attempted)
            return false;
        m_attempted = true;
        try
        {
            m_worker = std::thread(std::forward<Fn>(write));
            return true;
        }
        catch (const std::system_error &)
        {
            return false;
        }
    }

private:
    std::thread m_worker;
    bool m_attempted = false;
};

// Both observer and GUI must have been scheduled for an actual stall.
// A long observer gap (suspend, clock jump or descheduling) invalidates
// the old observation; allow a full new hang interval after resumption.
class Watchdog
{
public:
    enum class Event { None, Frozen, Recovered };
    struct Observation { Event event = Event::None; qint64 duration = 0; };
    Observation observe(qint64 now, qint64 heartbeat, bool enabled)
    {
        const bool observerGap = m_last == 0 || now < m_last || now - m_last > 3000;
        if (observerGap)
            m_observedSince = now;
        if (observerGap || !enabled || heartbeat == 0)
        {
            m_frozen = false;
            m_epoch = now;
            m_last = now;
            return {};
        }
        m_last = now;
        const qint64 since = std::max(heartbeat, m_epoch);
        const qint64 late = now - since;
        if (!m_frozen && late > 4000)
        {
            m_frozen = true;
            m_since = since;
            return {Event::Frozen, late};
        }
        if (m_frozen && late < 1000)
        {
            m_frozen = false;
            return {Event::Recovered, now - m_since};
        }
        return {};
    }
    // Independent of the GUI beat: the observer may have been running
    // normally while the first frame (and the first heartbeat) were absent.
    bool observedFor(qint64 duration) const
    {
        return m_last != 0 && m_last - m_observedSince >= duration;
    }

private:
    qint64 m_last = 0;
    qint64 m_observedSince = 0;
    qint64 m_epoch = 0;
    qint64 m_since = 0;
    bool m_frozen = false;
};

}
#endif
