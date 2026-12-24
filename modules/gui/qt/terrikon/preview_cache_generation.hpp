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
        std::vector<Retired> retired;
        {
            QLockFile guard(base.filePath(QStringLiteral("rotation.lock")));
            guard.setStaleLockTime(0);
            if (!guard.tryLock(100))
                return false;
            const QString current = readCurrent(base);
            if (current.isEmpty())
                return false;
            for (const QFileInfo &info : base.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            {
                const QString name = info.fileName();
                if (name.startsWith(QStringLiteral("retired-")) && validName(name.mid(8)))
                {
                    auto claim = claimRetired(base, name);
                    if (claim.lock && knownRetired(info.absoluteFilePath()))
                        retired.push_back(std::move(claim));
                    else if (pending)
                        *pending = true;
                    continue;
                }
                if (name == current || !validName(name))
                    continue;
                if (isLink(info))
                {
                    if (pending)
                        *pending = true;
                    continue;
                }
                const QDir old(info.absoluteFilePath());
                std::vector<std::unique_ptr<QLockFile>> leases;
                bool busy = false;
                for (const auto &file : old.entryInfoList({QStringLiteral("lease-*.lock")}, QDir::Files))
                {
                    if (isLink(file) ||
                        !validName(file.fileName().mid(6, file.fileName().size() - 11)))
                    {
                        busy = true;
                        break;
                    }
                    auto lease = std::make_unique<QLockFile>(file.absoluteFilePath());
                    lease->setStaleLockTime(0);
                    if (!lease->tryLock(0))
                    {
                        busy = true;
                        break;
                    }
                    leases.push_back(std::move(lease));
                }
                // A lagging helper of an abruptly terminated instance may
                // still hold a stage even after that instance's lease is stale.
                if (busy || containsThumbnailStage(old) || !knownGeneration(old))
                {
                    if (pending)
                        *pending = true;
                    continue;
                }
                const QString trash = QStringLiteral("retired-") + uniqueName();
                // Removing stale lease files before rename is safe: every
                // acquisition must first read current while holding guard.
                leases.clear();
                auto claim = claimRetired(base, trash);
                if (claim.lock && base.rename(name, trash))
                    retired.push_back(std::move(claim));
                else if (pending)
                    *pending = true;
            }
        }
        bool ok = true;
        for (const auto &entry : retired)
            ok = knownRetired(entry.path) && QDir(entry.path).removeRecursively() && ok;
        return ok;
    }

    // Soft idle bound: old entries first, only when nobody is using this
    // generation. Limit each reclamation pass to a small batch.
    static bool prune(const QString &root, const QString &requestedKind,
                      const QString &requestedEntry, int waveforms = 128, int thumbnails = 32)
    {
        if (!prepare(root))
            return false;
        QDir base(root);
        std::vector<Retired> retired;
        {
            QLockFile guard(base.filePath(QStringLiteral("rotation.lock")));
            guard.setStaleLockTime(0);
            if (!guard.tryLock(100))
                return false;
            const QString current = readCurrent(base);
            if (current.isEmpty())
                return false;
            const QString path = base.filePath(current);
            if (isLink(QFileInfo(path)))
                return false;
            QDir generation(path);
            // Recover stale leases, but any live lease means skip pruning.
            for (const auto &file : generation.entryInfoList(
                    {QStringLiteral("lease-*.lock")}, QDir::Files))
            {
                if (isLink(file) ||
                    !validName(file.fileName().mid(6, file.fileName().size() - 11)))
                    return false;
                QLockFile lease(file.absoluteFilePath());
                lease.setStaleLockTime(0);
                if (!lease.tryLock(0))
                    return true;
            }
            for (const auto &kind : {qMakePair(QStringLiteral("waveforms-v2"), waveforms),
                                    qMakePair(QStringLiteral("thumbnails-v2"), thumbnails)})
            {
                if (kind.second < 1)
                    continue;
                const QString kindPath = generation.filePath(kind.first);
                if (isLink(QFileInfo(kindPath)))
                    continue;
                QDir directory(kindPath);
                QList<QFileInfo> known;
                for (const auto &entry : directory.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
                    if (!isLink(entry) && validEntry(entry.fileName()))
                        known.append(entry);
                std::sort(known.begin(), known.end(), [](const QFileInfo &a, const QFileInfo &b) {
                    if (a.lastModified() != b.lastModified())
                        return a.lastModified() < b.lastModified();
                    return a.fileName() < b.fileName();
                });
                const bool forRequest = kind.first == requestedKind;
                const int reserve = forRequest && !directory.exists(requestedEntry) ? 1 : 0;
                auto remaining = std::clamp<qsizetype>(known.size() - kind.second + reserve, 0, 16);
                for (const auto &entry : known)
                {
                    if (remaining <= 0)
                        break;
                    if (forRequest && entry.fileName() == requestedEntry)
                        continue;
                    // Conservatively retain private stages: a child helper
                    // from an abruptly terminated player may still exist.
                    if (!knownEntry(QDir(entry.absoluteFilePath()), kind.first == QStringLiteral("waveforms-v2")))
                        continue;
                    const QString trash = QStringLiteral("retired-") + uniqueName();
                    auto claim = claimRetired(base, trash);
                    if (claim.lock && QDir().rename(entry.absoluteFilePath(), claim.path))
                    {
                        retired.push_back(std::move(claim));
                        --remaining;
                    }
                }
            }
        }
        bool ok = true;
        for (const auto &entry : retired)
            ok = knownRetired(entry.path) && QDir(entry.path).removeRecursively() && ok;
        return ok;
    }

    QString path() const { return m_path; }

private:
    PreviewCacheGeneration(QString path, std::unique_ptr<QLockFile> lease)
        : m_path(std::move(path)), m_lease(std::move(lease)) {}
    static bool isLink(const QFileInfo &info)
    {
        return info.isSymLink() || info.isJunction();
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
