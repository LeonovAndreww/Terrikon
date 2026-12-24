/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_PREVIEW_CACHE_GENERATION_HPP
#define TERRIKON_PREVIEW_CACHE_GENERATION_HPP

#include "preview_stage_producer.hpp"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QLockFile>
#include <QSaveFile>
#include <QRegularExpression>
#include <QUuid>
#include <memory>
#include <vector>
#include <algorithm>
#include <limits>

namespace terrikon {

// All callers use the same dedicated directory beneath their actual profile.
// The lock protects the short marker/lease/rename operations, not decoding.
class PreviewCacheGeneration
{
public:
    using Ptr = std::shared_ptr<PreviewCacheGeneration>;

    static Ptr acquire(const QString &root)
    {
        if (!prepare(root))
            return {};
        QDir base(root);
        QLockFile guard(base.filePath(QStringLiteral("rotation.lock")));
        guard.setStaleLockTime(0);
        if (!guard.tryLock(100))
            return {};
        QString generation = readCurrent(base);
        QFileInfo info(base.filePath(generation));
        // A user or OS cache cleaner may have removed the directory or
        // damaged the marker. Rotate to a new UUID under the same lock;
        // never recreate an old generation or follow the invalid path.
        if (generation.isEmpty() || !info.isDir() || isLink(info))
        {
            generation = newGeneration(base);
            if (generation.isEmpty())
                return {};
            info.setFile(base.filePath(generation));
        }
        const QString path = info.absoluteFilePath();
        // A reader may arrive and leave during an unlocked size scan. Its
        // acquisition invalidates that scan before publishing its lease.
        if (!invalidateScan(base, generation))
            return {};
        auto lease = std::make_unique<QLockFile>(QDir(path).filePath(
            QStringLiteral("lease-%1.lock").arg(uniqueName())));
        lease->setStaleLockTime(0);
        if (!lease->tryLock(0))
            return {};
        return Ptr(new PreviewCacheGeneration(path, std::move(lease)));
    }

    // Successful rotation invalidates all old-generation cache keys, even if
    // another process is still writing. Physical reclaim is a separate step.
    static bool rotate(const QString &root)
    {
        if (!prepare(root))
            return false;
        QDir base(root);
        QLockFile guard(base.filePath(QStringLiteral("rotation.lock")));
        guard.setStaleLockTime(0);
        return guard.tryLock(100) && !newGeneration(base).isEmpty();
    }

    // Only known UUID generations and lease files in the dedicated root are
    // considered. Rename while locked; remove outside the profile lock.
    static bool collect(const QString &root, bool *pending = nullptr)
    {
        if (pending)
            *pending = false;
        if (!prepare(root))
            return false;
        QDir base(root);
        {
            QLockFile guard(base.filePath(QStringLiteral("rotation.lock")));
            guard.setStaleLockTime(0);
            if (!guard.tryLock(100) || readCurrent(base).isEmpty())
                return false;
        }
        bool ok = true;
        for (const QFileInfo &info : base.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        {
            const QString name = info.fileName();
            if (name.startsWith(QStringLiteral("retired-")) && validName(name.mid(8)))
            {
                // The per-retired claim alone is sufficient once it has
                // left the generation namespace. Scan/delete without the
                // profile lock.
                auto claim = claimRetired(base, name);
                if (!claim.lock)
                {
                    if (pending)
                        *pending = true;
                    continue;
                }
                if (!QFileInfo::exists(claim.path))
                    continue;
                if (!knownRetired(claim.path))
                {
                    if (pending)
                        *pending = true;
                    continue;
                }
                ok = QDir(claim.path).removeRecursively() && ok;
                continue;
            }
            if (!validName(name))
                continue;

            std::unique_ptr<QLockFile> maintenance;
            {
                QLockFile guard(base.filePath(QStringLiteral("rotation.lock")));
                guard.setStaleLockTime(0);
                if (!guard.tryLock(100))
                    return false;
                const QString current = readCurrent(base);
                if (current.isEmpty())
                    return false;
                if (name == current)
                    continue;
                const QFileInfo old(info.absoluteFilePath());
                if (!old.exists())
                    continue;
                if (isLink(old) || !old.isDir() ||
                    !(maintenance = claimMaintenance(base, name)) ||
                    leases(QDir(old.absoluteFilePath())) != LeaseStatus::Idle)
                {
                    if (pending)
                        *pending = true;
                    continue;
                }
            }

            // Rotated generations cannot acquire new readers. The external
            // maintenance claim prevents another collector or a prune scan
            // from moving this directory while its layout is inspected.
            const QDir old(info.absoluteFilePath());
            if (containsThumbnailStage(old) || !knownGeneration(old))
            {
                if (pending)
                    *pending = true;
                continue;
            }
            Retired retired;
            {
                QLockFile guard(base.filePath(QStringLiteral("rotation.lock")));
                guard.setStaleLockTime(0);
                if (!guard.tryLock(100))
                    return false;
                const QString current = readCurrent(base);
                const QFileInfo oldInfo(old.absolutePath());
                if (current.isEmpty())
                    return false;
                if (name == current || !oldInfo.isDir() || isLink(oldInfo) ||
                    leases(old) != LeaseStatus::Idle)
                {
                    if (pending)
                        *pending = true;
                    continue;
                }
                // A cancelled or crashed prune may have left its ticket.
                if (!invalidateScan(base, name))
                    return false;
                const QString trash = QStringLiteral("retired-") + uniqueName();
                retired = claimRetired(base, trash);
                if (!retired.lock || !base.rename(name, trash))
                {
                    if (pending)
                        *pending = true;
                    continue;
                }
            }
            // Always revalidate the claimed tree before physical deletion.
            ok = knownRetired(retired.path) && QDir(retired.path).removeRecursively() && ok;
        }
        return ok;
    }

    // Soft idle storage bound: least recently accessed entries first, only
    // when nobody is using this generation. Count is a secondary metadata
    // ceiling; individual large previews and in-use entries can exceed the
    // budget until a later idle pass. Limit each pass to a small batch.
    static bool prune(const QString &root, const QString &requestedKind,
                      const QString &requestedEntry, int waveforms = 256, int thumbnails = 512,
                      qint64 waveformBytes = 256ll * 1024 * 1024,
                      qint64 thumbnailBytes = 2ll * 1024 * 1024 * 1024)
    {
        if (!prepare(root))
            return false;
        QDir base(root);
        QString current, ticket;
        std::unique_ptr<QLockFile> maintenance;
        {
            QLockFile guard(base.filePath(QStringLiteral("rotation.lock")));
            guard.setStaleLockTime(0);
            if (!guard.tryLock(100))
                return false;
            current = readCurrent(base);
            if (current.isEmpty())
                return false;
            const QFileInfo path(base.filePath(current));
            if (!path.isDir() || isLink(path))
                return false;
            maintenance = claimMaintenance(base, current);
            if (!maintenance)
                return true;
            const auto status = leases(QDir(path.absoluteFilePath()));
            if (status != LeaseStatus::Idle)
                return status == LeaseStatus::Busy;
            ticket = uniqueName();
            if (!writeScanTicket(base, current, ticket))
                return false;
        }
        const QDir generation(base.filePath(current));
        struct Candidate {
            QString path;
            QDateTime modified;
        };
        QList<Candidate> candidates;
        for (const auto &kind : {qMakePair(QStringLiteral("waveforms-v2"), waveforms),
                                qMakePair(QStringLiteral("thumbnails-v2"), thumbnails)})
        {
            if (kind.second < 1)
                continue;
            const QString kindPath = generation.filePath(kind.first);
            if (isLink(QFileInfo(kindPath)))
                continue;
            QDir directory(kindPath);
            struct Entry {
                QFileInfo info;
                qint64 bytes;
                QDateTime used;
            };
            QList<Entry> known;
            qsizetype count = 0;
            qint64 bytes = 0;
            const bool waves = kind.first == QStringLiteral("waveforms-v2");
            const qint64 budget = std::max<qint64>(0, waves ? waveformBytes : thumbnailBytes);
            for (const auto &entry : directory.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            {
                if (isLink(entry) || !validEntry(entry.fileName()))
                    continue;
                ++count;
                const QDir cache(entry.absoluteFilePath());
                // Never count/read arbitrary targets or remove an
                // unverified stage to satisfy the generated-data limit.
                if (!knownEntry(cache, waves))
                    continue;
                const qint64 size = treeBytes(cache);
                bytes += std::min(size, std::numeric_limits<qint64>::max() - bytes);
                known.append({entry, size, lastUsed(cache, entry.lastModified())});
            }
            std::sort(known.begin(), known.end(), [](const Entry &a, const Entry &b) {
                if (a.used != b.used)
                    return a.used < b.used;
                return a.info.fileName() < b.info.fileName();
            });
            const bool forRequest = kind.first == requestedKind;
            const int reserve = forRequest && !directory.exists(requestedEntry) ? 1 : 0;
            int removed = 0;
            for (const auto &entry : known)
            {
                if ((count + reserve <= kind.second && bytes <= budget) || removed == 16)
                    break;
                if (forRequest && entry.info.fileName() == requestedEntry)
                    continue;
                candidates.append({entry.info.absoluteFilePath(), entry.info.lastModified()});
                --count;
                bytes -= entry.bytes;
                ++removed;
            }
        }
        std::vector<Retired> retired;
        {
            QLockFile guard(base.filePath(QStringLiteral("rotation.lock")));
            guard.setStaleLockTime(0);
            if (!guard.tryLock(100))
                return false;
            // A reader may already have released its lease. The ticket,
            // invalidated by every acquisition, still detects that access.
            const bool ownTicket = readScanTicket(base, current) == ticket;
            if (!ownTicket)
                return true;
            if (readCurrent(base) != current)
                return invalidateScan(base, current);
            const auto status = leases(generation);
            if (status != LeaseStatus::Idle)
                return status == LeaseStatus::Busy;
            if (!invalidateScan(base, current))
                return false;

            for (const auto &candidate : candidates)
            {
                const QFileInfo entry(candidate.path);
                if (!entry.isDir() || isLink(entry) || entry.lastModified() != candidate.modified ||
                    isLink(QFileInfo(entry.absolutePath())))
                    continue;
                const QString trash = QStringLiteral("retired-") + uniqueName();
                auto claim = claimRetired(base, trash);
                if (claim.lock && QDir().rename(entry.absoluteFilePath(), claim.path))
                    retired.push_back(std::move(claim));
            }
        }
        bool ok = true;
        for (const auto &entry : retired)
            ok = knownRetired(entry.path) && QDir(entry.path).removeRecursively() && ok;
        return ok;
    }

    // Called for a media entry lookup while its generation lease is held,
    // not during frame rendering. A short interval avoids needless writes
    // when the same media is opened repeatedly.
    static bool touch(const QString &directory)
    {
        const QFileInfo dir(directory);
        if (directory.isEmpty() || !dir.isDir() || isLink(dir))
            return false;
        const QString path = QDir(directory).filePath(QStringLiteral("last-used"));
        const QFileInfo marker(path);
        if (isLink(marker) || (marker.exists() && !marker.isFile()))
            return false;
        const auto now = QDateTime::currentDateTimeUtc();
        if (marker.isFile() && marker.lastModified().isValid()
            && marker.lastModified().secsTo(now) >= 0
            && marker.lastModified().secsTo(now) < 60)
            return true;
        // The marker contains no data: its timestamp is sufficient. No
        // temporary file can be orphaned if the player is interrupted.
        QFile file(path);
        return file.open(QIODevice::ReadWrite)
            && file.setFileTime(now, QFileDevice::FileModificationTime);
    }

    QString path() const { return m_path; }

private:
    PreviewCacheGeneration(QString path, std::unique_ptr<QLockFile> lease)
        : m_path(std::move(path)), m_lease(std::move(lease)) {}
    static bool isLink(const QFileInfo &info)
    {
        return info.isSymLink() || info.isJunction();
    }
    enum class LeaseStatus { Idle, Busy, Unknown };

    static LeaseStatus leases(const QDir &generation)
    {
        for (const auto &file : generation.entryInfoList(
                {QStringLiteral("lease-*.lock")}, QDir::AllEntries | QDir::NoDotAndDotDot |
                                                  QDir::Hidden | QDir::System))
        {
            if (!file.isFile() || isLink(file) ||
                !validName(file.fileName().mid(6, file.fileName().size() - 11)))
                return LeaseStatus::Unknown;
            QLockFile lease(file.absoluteFilePath());
            lease.setStaleLockTime(0);
            if (!lease.tryLock(0))
                return lease.error() == QLockFile::LockFailedError
                    ? LeaseStatus::Busy : LeaseStatus::Unknown;
        }
        return LeaseStatus::Idle;
    }

    static std::unique_ptr<QLockFile> claimMaintenance(const QDir &base, const QString &generation)
    {
        const QString path = base.filePath(QStringLiteral("maintenance-%1.lock").arg(generation));
        if (isLink(QFileInfo(path)))
            return {};
        auto lock = std::make_unique<QLockFile>(path);
        lock->setStaleLockTime(0);
        if (!lock->tryLock(0))
            return {};
        return lock;
    }

    static QString scanTicketPath(const QDir &base, const QString &generation)
    {
        return base.filePath(QStringLiteral("maintenance-%1.ticket").arg(generation));
    }

    static QString readScanTicket(const QDir &base, const QString &generation)
    {
        const QString path = scanTicketPath(base, generation);
        const QFileInfo info(path);
        QFile file(path);
        if (!info.isFile() || isLink(info) || !file.open(QIODevice::ReadOnly))
            return {};
        const QString value = QString::fromLatin1(file.read(37));
        return file.atEnd() && validName(value) ? value : QString();
    }

    static bool invalidateScan(const QDir &base, const QString &generation)
    {
        const QString path = scanTicketPath(base, generation);
        const QFileInfo info(path);
        // Unknown objects cannot be the token of a valid maintenance
        // scan. Preserve them; a scanner will refuse to overwrite them.
        if (isLink(info) || !info.isFile())
            return true;
        return QFile::remove(path);
    }

    static bool writeScanTicket(const QDir &base, const QString &generation, const QString &ticket)
    {
        const QString path = scanTicketPath(base, generation);
        const QFileInfo info(path);
        if (isLink(info) || (info.exists() && !info.isFile()))
            return false;
        QSaveFile file(path);
        const QByteArray value = ticket.toLatin1();
        return file.open(QIODevice::WriteOnly) && file.write(value) == value.size() && file.commit();
    }

    struct Retired {
        QString path;
        std::unique_ptr<QLockFile> lock;
    };

    // The lock lives beside the directory and is held until physical
    // removal finishes outside the profile lock. A crashed collector's
    // stale lock can be recovered by a later pass.
    static Retired claimRetired(const QDir &base, const QString &name)
    {
        const QString path = base.filePath(name);
        if (isLink(QFileInfo(path)) || isLink(QFileInfo(path + QStringLiteral(".lock"))))
            return {};
        auto lock = std::make_unique<QLockFile>(path + QStringLiteral(".lock"));
        lock->setStaleLockTime(0);
        if (!lock->tryLock(0))
            return {};
        return {path, std::move(lock)};
    }

    static QFileInfoList children(const QDir &dir)
    {
        return dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    }

    static QDateTime lastUsed(const QDir &dir, const QDateTime &fallback)
    {
        const QFileInfo marker(dir.filePath(QStringLiteral("last-used")));
        return marker.isFile() && !isLink(marker) && marker.lastModified().isValid()
            ? marker.lastModified() : fallback;
    }

    static qint64 treeBytes(const QDir &dir)
    {
        qint64 total = 0;
        for (const auto &file : children(dir))
        {
            if (isLink(file))
                continue;
            const qint64 size = file.isDir() ? treeBytes(QDir(file.absoluteFilePath()))
                                              : std::max<qint64>(0, file.size());
            total += std::min(size, std::numeric_limits<qint64>::max() - total);
        }
        return total;
    }

    static bool knownPass(const QDir &dir)
    {
        static const QRegularExpression sheet(QStringLiteral("^sheet-[0-9]{3,5}\\.jpg$"));
        for (const auto &file : children(dir))
            if (isLink(file) || !file.isFile() ||
                (file.fileName() != QStringLiteral("index.txt") &&
                 file.fileName() != QStringLiteral("producer.json") &&
                 !sheet.match(file.fileName()).hasMatch()))
                return false;
        return true;
    }

    static bool knownEntry(const QDir &dir, bool waves)
    {
        if (isLink(QFileInfo(dir.absolutePath())))
            return false;
        static const QRegularExpression track(QStringLiteral("^track-(0|[1-9][0-9]?)\\.f32$"));
        const QStringList passes{QStringLiteral("quick"), QStringLiteral("quick-rows"),
                                 QStringLiteral("key"), QStringLiteral("dense")};
        for (const auto &file : children(dir))
        {
            const QString name = file.fileName();
            if (isLink(file))
                return false;
            if (name == QStringLiteral("last-used") && file.isFile())
                continue;
            if (waves)
            {
                const auto match = track.match(name);
                if (!file.isFile() || !match.hasMatch() || match.captured(1).toInt() >= 64)
                    return false;
            }
            else if (file.isDir() && passes.contains(name))
            {
                if (!knownPass(QDir(file.absoluteFilePath())))
                    return false;
            }
            else if (file.isDir() && name.startsWith(QStringLiteral("staging-")))
            {
                if (!preview_stage_producer::inactive(file.absoluteFilePath()) ||
                    !knownPass(QDir(file.absoluteFilePath())))
                    return false;
            }
            else if (file.isDir() && name.startsWith(QStringLiteral("corrupt-")))
            {
                const QDir corrupt(file.absoluteFilePath());
                const auto contents = children(corrupt);
                if (contents.size() != 1 || contents.first().fileName() != QStringLiteral("entry")
                    || isLink(contents.first()) || !contents.first().isDir()
                    || !knownPass(QDir(contents.first().absoluteFilePath())))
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
                return false;
        }
        return true;
    }

    static bool knownGeneration(const QDir &generation)
    {
        for (const auto &kind : children(generation))
        {
            const QString name = kind.fileName();
            if (isLink(kind))
                return false;
            if (kind.isFile() && name.startsWith(QStringLiteral("lease-")) &&
                    name.endsWith(QStringLiteral(".lock")) && validName(name.mid(6, name.size() - 11)))
                continue; // The caller has checked active leases.
            const bool waves = name == QStringLiteral("waveforms-v2");
            if (!kind.isDir() || (!waves && name != QStringLiteral("thumbnails-v2")))
                return false;
            for (const auto &entry : children(QDir(kind.absoluteFilePath())))
                if (!entry.isDir() || !validEntry(entry.fileName()) ||
                    !knownEntry(QDir(entry.absoluteFilePath()), waves))
                    return false;
        }
        return true;
    }

    static bool knownRetired(const QString &path)
    {
        if (isLink(QFileInfo(path)))
            return false;
        const QDir dir(path);
        for (const auto &lease : dir.entryInfoList({QStringLiteral("lease-*.lock")}, QDir::Files))
        {
            if (isLink(lease) || !validName(lease.fileName().mid(6, lease.fileName().size() - 11)))
                return false;
            QLockFile lock(lease.absoluteFilePath());
            lock.setStaleLockTime(0);
            if (!lock.tryLock(0))
                return false;
        }
        // Old generations and individual entries share the retired prefix.
        // Partial deletion is fine, but unknown names and active stages
        // prevent reclamation.
        return knownGeneration(dir) || knownEntry(dir, true) || knownEntry(dir, false);
    }

    static QString uniqueName() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
    static bool containsThumbnailStage(const QDir &generation)
    {
        const QFileInfo folder(generation.filePath(QStringLiteral("thumbnails-v2")));
        if (isLink(folder))
            return true;
        const QDir thumbnails(folder.absoluteFilePath());
        for (const auto &entry : thumbnails.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (isLink(entry) || preview_stage_producer::pendingIn(QDir(entry.absoluteFilePath())))
                return true;
        return false;
    }

    static bool validEntry(const QString &name)
    {
        if (name.size() != 16)
            return false;
        for (const QChar ch : name)
            if (!(ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
                && !(ch >= QLatin1Char('a') && ch <= QLatin1Char('f')))
                return false;
        return true;
    }

    static bool validName(const QString &name)
    {
        const QUuid id = QUuid::fromString(name);
        return !id.isNull() && id.toString(QUuid::WithoutBraces) == name;
    }

    static bool prepare(const QString &root)
    {
        return !root.isEmpty() && QDir::isAbsolutePath(root)
            && !isLink(QFileInfo(root)) && QDir().mkpath(root);
    }

    static QString readCurrent(const QDir &base)
    {
        const QString path = base.filePath(QStringLiteral("current"));
        const QFileInfo info(path);
        QFile file(path);
        if (isLink(info) || !info.isFile() || !file.open(QIODevice::ReadOnly))
            return {};
        const QString value = QString::fromLatin1(file.read(37));
        return file.atEnd() && validName(value) ? value : QString{};
    }

    static QString newGeneration(const QDir &base)
    {
        const QString name = uniqueName();
        const QString path = base.filePath(QStringLiteral("current"));
        const QFileInfo info(path);
        if (isLink(info) || (info.exists() && !info.isFile()) || !base.mkdir(name))
            return {};
        QSaveFile marker(path);
        const QByteArray bytes = name.toLatin1();
        if (!marker.open(QIODevice::WriteOnly) || marker.write(bytes) != bytes.size() || !marker.commit())
        {
            base.rmdir(name);
            return {};
        }
        return name;
    }

    QString m_path;
    std::unique_ptr<QLockFile> m_lease;
};
}
#endif
