/*****************************************************************************
 * Copyright (C) 2026 Terrikon contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *****************************************************************************/

#include "qt.hpp"
#include <vlc_demux.h>
#include <vlc_playlist.h>
#include "queue_snapshot.hpp"
#include "terrikon/library_append.hpp"
#include "util/model_recovery_snapshot.hpp"
#include "util/network_mrl.hpp"
#include "util/shared_input_item.hpp"

namespace recovery
{

static QByteArray replayableUri(const QByteArray &original, const QString &snapshot,
                                const QString &other)
{
    const QString uri = QString::fromUtf8(original);
    if (original.contains('\0') || uri.toUtf8() != original)
        return {};
    // Only the recognized network TS MRLs may bypass QUrl's scheme
    // check. They cannot reference a local queue snapshot.
    if (const auto network = terrikon::fixNetworkMrl(uri))
        return network->isEmpty() ? QByteArray() : original;
    const QUrl url = recovery::mediaUrl(uri);
    if (!url.isValid()
        || url.scheme().isEmpty()
        || (url.isLocalFile() && url.toLocalFile().contains(QChar::Null))
        || recovery::referencesSnapshot(url, snapshot)
        || recovery::referencesSnapshot(url, recovery::previousSnapshot(snapshot))
        || recovery::referencesSnapshot(url, other))
        return {};

    // Only native paths need conversion. A URI can contain escaped or
    // scheme-specific syntax which must not be rewritten by QUrl.
    if (url.isLocalFile() && !uri.startsWith(QLatin1String("file:"), Qt::CaseInsensitive))
        return url.toEncoded();
#ifdef _WIN32
    return recovery::canonicalWindowsDriveMrl(original);
#else
    return original;
#endif
}

int saveQueue(vlc_playlist_t *playlist, const QString &fileName, const QString &snapshot)
{
    QJsonArray entries;
    {
        vlc_locker<vlc_playlist_t, vlc_playlist_Lock, vlc_playlist_Unlock> lock{playlist};
        for (size_t i = 0, count = vlc_playlist_Count(playlist); i < count; ++i)
        {
            auto *item = vlc_playlist_item_GetMedia(vlc_playlist_Get(playlist, i));
            vlc_mutex_locker itemLock(&item->lock);
            const auto uri = replayableUri(item->psz_uri, snapshot, fileName);
            if (uri.isEmpty())
                continue;
            QJsonArray options;
            for (int j = 0; j < item->i_options; ++j)
                options.append(QString::fromUtf8(item->ppsz_options[j]));
            entries.append(QJsonObject{
                {QStringLiteral("uri"), QString::fromUtf8(uri)},
                {QStringLiteral("name"), QString::fromUtf8(item->psz_name)},
                {QStringLiteral("title"), item->p_meta
                    ? QString::fromUtf8(vlc_meta_Get(item->p_meta, vlc_meta_Title))
                    : QString()},
                {QStringLiteral("options"), options},
            });
        }
    }
    if (entries.isEmpty())
        return VLC_EGENERIC;
    const auto data = QJsonDocument(QJsonObject{
        {QStringLiteral("terrikonQueue"), 1},
        {QStringLiteral("items"), entries}
    }).toJson(QJsonDocument::Compact);
    QFile out(fileName);
    return data.size() <= recovery::maxSnapshotSize && out.open(QIODevice::WriteOnly)
        && out.write(data) == data.size() && out.flush() ? VLC_SUCCESS : VLC_EGENERIC;
}

static bool readLegacyQueue(vlc_object_t *obj, const QByteArray &data,
                            const QString &path, const QString &snapshot,
                            QVector<SharedInputItem> &items)
{
    if (data.contains('\0'))
        return false;
    const auto url = QUrl::fromLocalFile(path).toEncoded();
    stream_t *raw = (vlc_stream_MemoryNew)(obj,
        reinterpret_cast<uint8_t *>(const_cast<char *>(data.constData())), data.size(), true);
    if (!raw)
        return false;
    demux_t *demux = demux_New(obj, "m3u", url.constData(), raw, nullptr);
    if (!demux)
    {
        vlc_stream_Delete(raw);
        return false;
    }
    const std::unique_ptr<demux_t, decltype(&demux_Delete)> reader(demux, demux_Delete);
    const SharedInputItem root(input_item_New(url.constData(), nullptr), false);
    if (!root)
        return false;
    const std::unique_ptr<input_item_node_t, decltype(&input_item_node_Delete)>
        node(input_item_node_Create(root.get()), input_item_node_Delete);
    if (!node || !reader->pf_readdir || reader->pf_readdir(reader.get(), node.get()) != VLC_SUCCESS)
        return false;
    // The M3U importer deliberately skips invalid entries; a recovery
    // snapshot must not be overwritten after such a partial restore.
    int expected = 0;
    for (const auto &rawLine : data.split('\n'))
    {
        const auto line = rawLine.trimmed();
        if (!line.isEmpty() && !line.startsWith('#'))
            ++expected;
    }
    if (!expected || node->i_children != expected)
        return false;
    for (int i = 0; i < node->i_children; ++i)
    {
        auto *child = node->pp_children[i]->p_item;
        const auto uri = replayableUri(child->psz_uri, snapshot, path);
        if (uri.isEmpty())
            return false;
        if (uri != child->psz_uri)
            input_item_SetURI(child, uri.constData());
        items.append(SharedInputItem(child, true));
    }
    return true;
}

bool restoreQueue(vlc_object_t *obj, vlc_playlist_t *playlist,
                  const QString &path, const QString &snapshot)
{
    QFile input(path);
    if (!recovery::openSnapshot(input))
        return false;
    const auto data = input.readAll();
    if (input.error() != QFileDevice::NoError)
        return false;
    QVector<SharedInputItem> items;
    if (data.startsWith('{'))
    {
        for (const auto &value : recovery::readEntries(data))
        {
            const auto fields = value.toObject();
            const auto uri = fields.value(QStringLiteral("uri"));
            const auto name = fields.value(QStringLiteral("name"));
            const auto titleField = fields.value(QStringLiteral("title"));
            const auto options = fields.value(QStringLiteral("options"));
            if (!uri.isString() || !name.isString() || !options.isArray()
                || name.toString().contains(QChar::Null)
                || !titleField.isString() || titleField.toString().contains(QChar::Null))
                return false;
            const auto encoded = replayableUri(uri.toString().toUtf8(), snapshot, path);
            if (encoded.isEmpty())
                return false;
            const auto title = name.toString().toUtf8();
            SharedInputItem item(input_item_New(encoded.constData(), title.constData()), false);
            if (!item)
                return false;
            const auto metaTitle = titleField.toString().toUtf8();
            if (!metaTitle.isEmpty())
                input_item_SetTitle(item.get(), metaTitle.constData());
            for (const auto &option : options.toArray())
            {
                if (!option.isString() || option.toString().contains(QChar::Null)
                    || input_item_AddOption(item.get(), option.toString().toUtf8().constData(), 0)
                       != VLC_SUCCESS)
                    return false;
            }
            items.append(std::move(item));
        }
    }
    else if (!readLegacyQueue(obj, data, path, snapshot, items))
        return false;

    if (items.isEmpty())
        return false;
    QVector<input_item_t *> queue;
    queue.reserve(items.size());
    for (const auto &item : items)
        queue.append(item.get());
    vlc_locker<vlc_playlist_t, vlc_playlist_Lock, vlc_playlist_Unlock> lock{playlist};
    // The complete parsed list is inserted together. No placeholder item,
    // no URL resolver, and no call to the player to start anything. The
    // synchronous playlist notification must not enqueue folder siblings.
    const terrikon::LibraryAppend fromRecovery(playlist);
    return vlc_playlist_Append(playlist, queue.constData(), queue.size()) == VLC_SUCCESS;
}

}
