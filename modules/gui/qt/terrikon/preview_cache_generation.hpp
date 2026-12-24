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
        if (generation.isEmpty())
        {
            if (QFileInfo::exists(base.filePath(QStringLiteral("current"))))
                return {};
            generation = newGeneration(base);
        }
        if (generation.isEmpty())
            return {};
        const QString path = base.filePath(generation);
        const QFileInfo info(path);
        if (!info.isDir() || isLink(info))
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
        QStringList retired;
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
                    // A previous deletion may have failed or be in progress.
                    // Do not claim physical erasure in either case.
                    if (pending)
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
                if (busy || containsThumbnailStage(old))
                {
                    if (pending)
                        *pending = true;
                    continue;
                }
                const QString trash = QStringLiteral("retired-") + uniqueName();
                // Removing stale lease files before rename is safe: every
                // acquisition must first read current while holding guard.
                leases.clear();
                if (base.rename(name, trash))
                    retired << base.filePath(trash);
                else if (pending)
                    *pending = true;
            }
        }
        bool ok = true;
        for (const QString &path : retired)
            ok = safeTree(path) && QDir(path).removeRecursively() && ok;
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
        QStringList retired;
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
                    if (preview_stage_producer::pendingIn(QDir(entry.absoluteFilePath())))
                        continue;
                    const QString trash = base.filePath(QStringLiteral("retired-") + uniqueName());
                    if (QDir().rename(entry.absoluteFilePath(), trash))
                    {
                        retired << trash;
                        --remaining;
                    }
                }
            }
        }
        bool ok = true;
        for (const QString &path : retired)
            ok = safeTree(path) && QDir(path).removeRecursively() && ok;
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
    // The namespace is owned by the preview cache. Do not remove arbitrary
    // directory links/junctions even if found inside one of our generations.
    static bool safeTree(const QString &path)
    {
        if (isLink(QFileInfo(path)))
            return false;
        for (const QFileInfo &info : QDir(path).entryInfoList(
                QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System))
        {
            if (isLink(info) || (info.isDir() && !safeTree(info.absoluteFilePath())))
                return false;
        }
        return true;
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
        QFile file(path);
        if (isLink(QFileInfo(path)) || !file.open(QIODevice::ReadOnly))
            return {};
        const QString value = QString::fromLatin1(file.read(37));
        return file.atEnd() && validName(value) ? value : QString{};
    }

    static QString newGeneration(const QDir &base)
    {
        const QString name = uniqueName();
        const QString path = base.filePath(QStringLiteral("current"));
        if (isLink(QFileInfo(path)) || !base.mkdir(name))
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
