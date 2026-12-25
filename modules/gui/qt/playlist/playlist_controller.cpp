/*****************************************************************************
 * Copyright (C) 2019 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "playlist_controller.hpp"
#include "terrikon/link_resolver.hpp"
#include "dialogs/dialogs/dialogmodel.hpp"
#include "terrikon/library_append.hpp"
#include "playlist_controller_p.hpp"
#include <vlc_player.h>
#include <vlc_modules.h>
#include "queue_snapshot.hpp"
#include "util/model_recovery_snapshot.hpp"
#include "util/network_mrl.hpp"
#include <vlc_url.h>
#include <vlc_input_item.h>
#include "util/shared_input_item.hpp"
#include <algorithm>
#include <memory>
#include <QVariant>
#include <QVariantMap>
#include <QDesktopServices>
#include <QFileInfo>
#include "terrikon/windows_explorer.hpp"
#include <QHash>
#include <QSet>

namespace vlc {
  namespace playlist {

static QVector<PlaylistItem> toVec(vlc_playlist_item_t *const items[],
                                   size_t len)
{
    QVector<PlaylistItem> vec;
    for (size_t i = 0; i < len; ++i)
        vec.push_back(items[i]);
    return vec;
}

template <typename RAW, typename WRAPPER>
static QVector<RAW> toRaw(const QVector<WRAPPER> &items)
{
    QVector<RAW> vec;
    int count = items.size();
    vec.reserve(count);
    for (int i = 0; i < count; ++i)
        vec.push_back(items[i].raw());
    return vec;
}

QVector<Media> toMediaList(const QVariantList &sources)
{
    QVector<Media> mediaList;
    std::transform(sources.begin(), sources.end(),
                   std::back_inserter(mediaList), [](const QVariant& value) {
        const auto typeId = value.typeId();
        if ((typeId == QMetaType::QUrl) || (typeId == QMetaType::QString))
        {
            std::optional<QString> input;
            QUrl mrl;
            if (typeId == QMetaType::QString)
            {
                input = value.value<QString>().trimmed(); // akin to `UrlValidator::fixup()`
                if (const auto network = terrikon::fixNetworkMrl(*input))
                    return network->isEmpty() ? Media() : Media(*network, QString());
                mrl = recovery::mediaUrl(*input);
            }
            else if (typeId == QMetaType::QUrl)
            {
                mrl = value.value<QUrl>(); // use the provided QUrl as is
                if (const auto network = terrikon::fixNetworkMrl(mrl.toString(QUrl::FullyEncoded)))
                    return network->isEmpty() ? Media() : Media(*network, QString());
            }
            else
                Q_UNREACHABLE();

            if (!mrl.isValid())
                return Media(); // the input is broken (beyond repair of tolerant mode if plain text)

            if ((typeId == QMetaType::QString) && mrl.scheme().isEmpty())
            {
                // Assume input is a path (only if the input is plain text):
                assert(input);
                mrl = QString::fromUtf8(vlc::wrap_cptr(vlc_path2uri(input->toUtf8().cbegin(), nullptr)).get()); // tolerant mode

                if (!mrl.isValid())
                    return Media();
            }

            if (mrl.scheme().isEmpty()) // akin to `UrlValidator::validate()`
                return Media();

            return Media(mrl.toString(QUrl::FullyEncoded), mrl.fileName());
        }
        else if (value.canConvert<SharedInputItem>())
        {
            return Media(value.value<SharedInputItem>().get());
        }
        else if (value.canConvert<PlaylistItem>())
        {
            return Media(value.value<PlaylistItem>().inputItem());
        }
        return Media{};
    });

    // Clear invalid media:
    mediaList.removeAll(Media());

    return mediaList;
}


extern "C" { // for C callbacks

static void
on_playlist_items_reset(vlc_playlist_t *playlist,
                        vlc_playlist_item_t *const items[],
                        size_t len, void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);
    that->m_linkFallbacks.prune(playlist);
    auto vec = toVec(items, len);
    size_t totalCount = vlc_playlist_Count(playlist);

    that->callAsync([=](){
        if (that->m_playlist != playlist)
            return;
        PlaylistController* q = that->q_func();
        bool empty = vec.size() == 0;
        if (that->m_empty != empty)
        {
            that->m_empty = empty;
            emit q->isEmptyChanged(empty);
        }
        emit q->itemsReset(vec);

        if (totalCount != that->m_count)
        {
            that->m_count = totalCount;
            emit q->countChanged(totalCount);
        }
    });
}

static void
on_playlist_items_added(vlc_playlist_t *playlist, size_t index,
                        vlc_playlist_item_t *const items[], size_t len,
                        void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);
    auto vec = toVec(items, len);
    size_t totalCount = vlc_playlist_Count(playlist);
    that->callAsync([=](){
        if (that->m_playlist != playlist)
            return;
        PlaylistController* q = that->q_func();
        if (that->m_empty && vec.size() > 0)
        {
            that->m_empty = false;
            emit q->isEmptyChanged(that->m_empty);
        }
        emit q->itemsAdded(index, vec);

        if (totalCount != that->m_count)
        {
            that->m_count = totalCount;
            emit q->countChanged(totalCount);
        }
    });
}

static void
on_playlist_items_moved(vlc_playlist_t *playlist, size_t index, size_t count,
                        size_t target, void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);
    that->callAsync([=](){
        if (that->m_playlist != playlist)
            return;
        emit that->q_func()->itemsMoved(index, count, target);
    });
}

static void
on_playlist_items_removed(vlc_playlist_t *playlist, size_t index, size_t count,
                          void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);
    that->m_linkFallbacks.prune(playlist);
    size_t totalCount = vlc_playlist_Count(playlist);
    bool empty = (totalCount == 0);
    that->callAsync([=](){
        if (that->m_playlist != playlist)
            return;
        PlaylistController* q = that->q_func();
        if (that->m_empty != empty)
        {
            that->m_empty = empty;
            emit q->isEmptyChanged(empty);
        }
        emit q->itemsRemoved(index, count);
        if (totalCount != that->m_count)
        {
            that->m_count = totalCount;
            emit q->countChanged(totalCount);
        }
    });
}

static void
on_playlist_items_updated(vlc_playlist_t *playlist, size_t index,
                          vlc_playlist_item_t *const items[], size_t len,
                          void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);
    // Expansion of an input playlist replaces its original item in place.
    that->m_linkFallbacks.prune(playlist);
    auto vec = toVec(items, len);
    that->callAsync([=](){
        if (that->m_playlist != playlist)
            return;
        emit that->q_func()->itemsUpdated(index, vec);
        if (that->m_currentIndex != -1) {
            size_t currentIndex = static_cast<size_t>(that->m_currentIndex);
            if (currentIndex >= index && currentIndex < index + len)
            {
                const auto newCurrentItem = vec[currentIndex - index];
                const auto currentItem = that->m_currentItem.raw();
                // Even if vlc_playlist_item_t is the same, assign unconditionally to
                // update the data:
                that->m_currentItem = newCurrentItem;
                // its title, artwork or duration may be what has changed
                VLC_UNUSED(currentItem);
                emit that->q_func()->currentItemChanged();
            }
        }
    });
}

static void
on_playlist_playback_repeat_changed(vlc_playlist_t *playlist,
                                    enum vlc_playlist_playback_repeat repeat,
                                    void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);
    that->callAsync([=](){
        if (that->m_playlist != playlist)
            return;
        PlaylistController::PlaybackRepeat repeatMode = static_cast<PlaylistController::PlaybackRepeat>(repeat);
        if (that->m_repeat != repeatMode )
        {
            that->m_repeat = repeatMode;
            emit that->q_func()->repeatModeChanged(repeatMode);
        }
    });
}

static void
on_playlist_playback_order_changed(vlc_playlist_t *playlist,
                                   enum vlc_playlist_playback_order order,
                                   void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);
    that->callAsync([=](){
        if (that->m_playlist != playlist)
            return;
        bool isRandom = order == VLC_PLAYLIST_PLAYBACK_ORDER_RANDOM;
        if (that->m_random != isRandom)
        {
            that->m_random = isRandom;
            emit that->q_func()->randomChanged(isRandom);
        }
    });
}

static void
on_playlist_current_index_changed(vlc_playlist_t *playlist, ssize_t index,
                                 void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);


    vlc_playlist_item_t* playlistItem = nullptr;
    if (index >= 0)
        playlistItem = vlc_playlist_Get(playlist, index);
    PlaylistItem newItem{ playlistItem };

    that->callAsync([=](){
        PlaylistController* q = that->q_func();

        if (that->m_playlist != playlist)
            return;
        if (that->m_currentIndex != index)
        {
            that->m_currentIndex = index;
            emit q->currentIndexChanged(that->m_currentIndex);
        }

        // Unlike items updated callback, we should not need to unconditionally
        // set the current item to update data because this is only a current
        // index changed callback.
        if (that->m_currentItem.raw() != newItem.raw())
        {
            that->m_currentItem = newItem;
            emit q->currentItemChanged();
        }
    });
}

static void
on_playlist_has_prev_changed(vlc_playlist_t *playlist, bool has_prev,
                             void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);
    that->callAsync([=](){
        if (that->m_playlist != playlist)
            return;
        if (that->m_hasPrev != has_prev)
        {
            that->m_hasPrev = has_prev;
            emit that->q_func()->hasPrevChanged(has_prev);
        }
    });
}

static void
on_playlist_has_next_changed(vlc_playlist_t *playlist, bool has_next,
                             void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);
    that->callAsync([=](){
        if (that->m_playlist != playlist)
            return;
        if (that->m_hasNext != has_next)
        {
            that->m_hasNext = has_next;
            emit that->q_func()->hasNextChanged(has_next);
        }
    });
}

static void
on_media_stopped_action_changed(vlc_playlist_t *playlist,
                          enum vlc_playlist_media_stopped_action,
                          void *userdata)
{
    PlaylistControllerPrivate *that = static_cast<PlaylistControllerPrivate *>(userdata);
    that->callAsync([=](){
        if (that->m_playlist != playlist)
            return;
        PlaylistController::MediaStopAction action;
        {
            vlc_playlist_locker lock{playlist};
            action = static_cast<PlaylistController::MediaStopAction>(
                vlc_playlist_GetMediaStoppedAction(playlist));
        }
        if (that->m_mediaStopAction == action)
            return;
        that->m_mediaStopAction = action;
        emit that->q_func()->mediaStopActionChanged(action);
    });
}

static void on_playlist_media_opening_failed(vlc_player_t *, input_item_t *media, void *userdata)
{
    auto *that = static_cast<PlaylistControllerPrivate *>(userdata);
    auto failure = that->m_linkFallbacks.take(media);
    if (!failure.media)
        return;
    that->callAsync([failure = std::move(failure)] {
        if (auto *errors = DialogErrorModel::getInstance())
            errors->pushError(qtr("Link resolution failed"),
                failure.reason + QLatin1Char('\n')
                    + qtr("Check yt-dlp in Tools > Components."));
    });
}

} // extern "C"

static const struct vlc_player_cbs opening_callbacks = [] {
    struct vlc_player_cbs cbs {};
    cbs.on_media_opening_failed = on_playlist_media_opening_failed;
    return cbs;
}();

static const struct vlc_playlist_callbacks playlist_callbacks = []{
    struct vlc_playlist_callbacks cbs {};
    cbs.on_items_reset = on_playlist_items_reset;
    cbs.on_items_added = on_playlist_items_added;
    cbs.on_items_moved = on_playlist_items_moved;
    cbs.on_items_removed = on_playlist_items_removed;
    cbs.on_items_updated = on_playlist_items_updated;
    cbs.on_playback_repeat_changed = on_playlist_playback_repeat_changed;
    cbs.on_playback_order_changed= on_playlist_playback_order_changed;
    cbs.on_current_index_changed = on_playlist_current_index_changed;
    cbs.on_has_next_changed = on_playlist_has_next_changed;
    cbs.on_has_prev_changed = on_playlist_has_prev_changed;
    cbs.on_media_stopped_action_changed = on_media_stopped_action_changed;
    return cbs;
}();


//private API

PlaylistControllerPrivate::PlaylistControllerPrivate(PlaylistController* playlistController, vlc_playlist_t *playlist)
    : q_ptr(playlistController)
    , m_playlist(playlist)
{
    fillSortKeyTitleList();
}

PlaylistControllerPrivate::~PlaylistControllerPrivate()
{
    if (m_playlist && (m_listener || m_openingListener))
    {
        vlc_playlist_locker lock(m_playlist);
        if (m_listener)
            vlc_playlist_RemoveListener(m_playlist, m_listener);
        if (m_openingListener)
            vlc_player_RemoveListener(vlc_playlist_GetPlayer(m_playlist), m_openingListener);
    }
}

//public API

PlaylistController::PlaylistController(vlc_playlist_t *playlist, QObject *parent)
    : QObject(parent)
    , d_ptr( new PlaylistControllerPrivate(this, playlist) )
{
    Q_D(PlaylistController);
    assert(playlist);

    connect(this, &PlaylistController::itemsMoved, this, &PlaylistController::resetSortKey);
    connect(this, &PlaylistController::itemsAdded, this, &PlaylistController::resetSortKey);
    connect(this, &PlaylistController::itemsReset, this, &PlaylistController::discardSortUndoIfReplaced);
    connect(this, &PlaylistController::itemsRemoved, this, &PlaylistController::discardSortUndoIfReplaced);
    connect(this, &PlaylistController::itemsReset, this, &PlaylistController::scheduleQueuePreviewUpdate);
    connect(this, &PlaylistController::itemsAdded, this, &PlaylistController::scheduleQueuePreviewUpdate);
    connect(this, &PlaylistController::itemsMoved, this, &PlaylistController::scheduleQueuePreviewUpdate);
    connect(this, &PlaylistController::itemsRemoved, this, &PlaylistController::scheduleQueuePreviewUpdate);
    connect(this, &PlaylistController::itemsUpdated, this, &PlaylistController::scheduleQueuePreviewUpdate);
    connect(this, &PlaylistController::currentIndexChanged, this, &PlaylistController::scheduleQueuePreviewUpdate);
    connect(this, &PlaylistController::repeatModeChanged, this, &PlaylistController::scheduleQueuePreviewUpdate);
    connect(this, &PlaylistController::randomChanged, this, &PlaylistController::scheduleQueuePreviewUpdate);
    connect(this, &PlaylistController::isEmptyChanged, [this](bool isEmpty) {if (isEmpty) emit resetSortKey();});

    {
        vlc_playlist_locker locker(d->m_playlist);
        d->m_listener = vlc_playlist_AddListener(d->m_playlist, &playlist_callbacks, d, true);
        d->m_openingListener = vlc_player_AddListener(vlc_playlist_GetPlayer(d->m_playlist),
                                                      &opening_callbacks, d);
    }
    /*
     * Queue a playlistInitialized to be sent after the initial state callbacks
     * vlc_playlist_AddListener will synchronously call each callback in
     * playlist_callbacks, which will in turn queue an async call on the Qt
     * main thread
     */
    d->callAsync([this, d](){
        d->m_initialized = true;
        emit initializedChanged();
    });
}

PlaylistController::~PlaylistController()
{
}

PlaylistItem PlaylistController::getCurrentItem() const
{
    Q_D(const PlaylistController);
    return d->m_currentItem;
}

void PlaylistController::append(const QVariantList& sourceList, bool startPlaying)
{
    append(toMediaList(sourceList), startPlaying);
}

void PlaylistController::append(const QVariant &source, bool startPlaying)
{
    append(QVariantList{source}, startPlaying);
}

void PlaylistController::insert(unsigned index, const QVariantList& sourceList, bool startPlaying)
{
    insert(index, toMediaList(sourceList), startPlaying);
}

void
PlaylistController::append(const QVector<Media> &media, bool startPlaying)
{
    if (media.isEmpty())
        return;
    if (startPlaying)
        appendForSelection(media, beginPlaybackSelection());
    else
    {
        m_playIntent.queueEdited();
        submitMedia(media, {}, {}, {});
    }
}

void
PlaylistController::appendForSelection(const QVector<Media> &media, Selection selection,
                                       PrepareSelected ready)
{
    submitMedia(media, selection, {}, std::move(ready));
}

void
PlaylistController::replaceAndPlay(const QVector<Media> &media, int selected,
                                   Selection selection, PrepareSelected ready)
{
    if (selected < 0 || selected >= media.size()
        || std::any_of(media.cbegin(), media.cend(), [](const Media &item) { return !item.raw(); }))
        return;
    submitMedia(media, selection, selected, std::move(ready));
}

// The core counter records explicit transport from outside this controller,
// not automatic track transitions. The caller holds the playlist lock.
std::uint64_t PlaylistController::externalPlayGenerationLocked() const
{
    Q_D(const PlaylistController);
    return vlc_playlist_GetExternalPlayGeneration(d->m_playlist);
}

PlaylistController::Selection PlaylistController::beginPlaybackSelection(bool replace)
{
    Q_D(PlaylistController);
    vlc_playlist_locker lock{d->m_playlist};
    return m_playIntent.begin(replace, externalPlayGenerationLocked());
}

bool PlaylistController::acceptsPlaybackSelection(Selection selection) const
{
    Q_D(const PlaylistController);
    vlc_playlist_locker lock{d->m_playlist};
    return m_playIntent.accepts(selection, externalPlayGenerationLocked());
}

void
PlaylistController::submitMedia(const QVector<Media> &media, std::optional<Selection> selection,
                                std::optional<int> replace, PrepareSelected ready)
{
    // Resolve pages in the order requested. Ordinary appends can publish
    // resolved prefixes; a replacement must be complete before clearing.
    struct Pending {
        QVector<QVector<Media>> runs;
        QVector<bool> ready;
        QVector<qsizetype> sourceCounts;
        qsizetype next = 0;
        qsizetype outstanding = 0;
        bool fallbackLogged = false;
        int skippedPlaylistEntries = 0;
        bool playlistNoteReported = false;
    };
    auto pending = std::make_shared<Pending>();
    const auto queue = selection ? selection->queueGeneration : m_playIntent.queueGeneration();
    const bool fromLibrary = terrikon::LibraryAppend::active(getPlaylist().m_playlist);
    const auto isCurrent = [this, queue, selection, replace] {
        if (queue != m_playIntent.queueGeneration()
            || (selection && !m_playIntent.acceptsAppend(*selection)))
            return false;
        // A replacement still requires the complete live selection. An
        // ordinary append remains valid after autoplay was superseded.
        return !replace || (selection && acceptsPlaybackSelection(*selection));
    };
    if (!isCurrent())
        return;

    const bool resolve = !m_linkResolverEnabled || m_linkResolverEnabled();
    QVector<qsizetype> pages;
    for (const Media &m : media)
    {
        auto *item = m.raw();
        if (!item)
            continue;
        const bool page = resolve && item->psz_uri && terrikon::isWebPage(QUrl(QString::fromUtf8(item->psz_uri)));
        if (page || pending->runs.isEmpty() || !pending->ready.last())
        {
            pending->runs.append(QVector<Media>{});
            pending->ready.append(!page);
            pending->sourceCounts.append(0);
            if (page)
                pages.append(pending->runs.size() - 1);
        }
        pending->runs.last() << m;
        ++pending->sourceCounts.last();
    }
    pending->outstanding = pages.size();
    const auto reportPartialPlaylist = [pending] {
        if (!pending->playlistNoteReported && pending->skippedPlaylistEntries > 0
            && pending->outstanding == 0 && pending->next == pending->runs.size())
        {
            pending->playlistNoteReported = true;
            if (auto *errors = DialogErrorModel::getInstance())
                errors->pushError(qtr("Playlist partially added"),
                    qtr("Unavailable playlist entries skipped: %1").arg(pending->skippedPlaylistEntries));
        }
    };
    const auto flush = [this, pending, isCurrent, fromLibrary, selection, replace, ready, reportPartialPlaylist] {
        if (!isCurrent())
            return;
        const terrikon::LibraryAppend origin(getPlaylist().m_playlist, fromLibrary);
        if (replace)
        {
            if (pending->outstanding != 0 || pending->next != 0)
                return;
            QVector<Media> all;
            qsizetype sourceOffset = 0;
            std::optional<int> selected;
            for (qsizetype i = 0; i < pending->runs.size(); ++i)
            {
                const auto &run = pending->runs[i];
                const auto count = pending->sourceCounts[i];
                if (*replace >= sourceOffset && *replace < sourceOffset + count)
                    selected = int(all.size() + *replace - sourceOffset);
                sourceOffset += count;
                all += run;
            }
            if (!selected || *selected >= all.size())
                return;
            pending->next = pending->runs.size();
            if (appendNow(std::move(all), selected, true, selection, ready))
                reportPartialPlaylist();
        }
        else
        {
            while (pending->next < pending->runs.size() && pending->ready[pending->next])
            {
                const auto at = pending->next++;
                const bool play = selection && at == 0;
                appendNow(std::move(pending->runs[at]), play ? std::optional<int>(0) : std::nullopt,
                          false, selection, ready);
            }
            reportPartialPlaylist();
        }
    };
    for (qsizetype run : pages)
    {
        const Media page = pending->runs[run].first();
        const QUrl url(QString::fromUtf8(page.raw()->psz_uri));
        terrikon::resolveLink(this, url, [pending, flush, run, url, isCurrent, page](const terrikon::ResolvedLink &link) {
            if (!isCurrent())
                return;
            // A resolver failure is not a VLC playback failure. Many
            // extensionless HTTP radio/IPTV URLs open natively even when
            // the optional extractor is missing or cannot identify them.
            // Leave native input errors to VLC; never open Components or
            // display a speculative error for an unplayed queue entry.
            if (!link.error.isEmpty())
            {
                pending->runs[run].first().setResolverFallbackReason(link.error);
                if (!pending->fallbackLogged)
                {
                    pending->fallbackLogged = true;
                    qDebug("Terrikon: link resolver unavailable; trying original input");
                }
            }
            else if (link.error.isEmpty() && !link.passthrough)
            {
                QVector<Media> resolved;
                const auto add = [&](const QString &mrl, const QString &title, const QStringList &options) {
                    Media item(mrl, title.isEmpty() ? url.toString() : title, options);
                    input_item_CopyOptions(item.raw(), page.raw());
                    resolved.append(std::move(item));
                };
                if (link.playlist.isEmpty())
                    add(link.mrl, link.title, link.options);
                else
                    for (const auto &entry : link.playlist)
                        add(entry.mrl, entry.title, entry.options);
                pending->runs[run] = std::move(resolved);
                pending->skippedPlaylistEntries += link.skippedPlaylistEntries;
            }
            pending->ready[run] = true;
            --pending->outstanding;
            flush();
        }, isCurrent, module_exists("ytdl"));
    }
    flush();
}

bool
PlaylistController::appendNow(QVector<Media> media, std::optional<int> start, bool replace,
                              std::optional<Selection> selection, PrepareSelected ready)
{
    Q_D(PlaylistController);
    if (Q_UNLIKELY(media.isEmpty()))
        return false;

    vlc_playlist_locker locker(d->m_playlist);
    // Recheck under the same lock as the actual mutation; external hotkeys or
    // remote controls can run between a GUI callback's check and this lock.
    if (selection && !m_playIntent.acceptsAppend(*selection))
        return false;
    if (start && (!selection || !m_playIntent.accepts(*selection, externalPlayGenerationLocked())))
    {
        if (replace)
            return false;
        start.reset();
    }
    if (start && ready)
        ready(media[*start]);
    if (replace)
    {
        m_playIntent.queueCleared();
        vlc_playlist_Clear(d->m_playlist);
    }
    const auto offset = vlc_playlist_Count(d->m_playlist);
    const auto rawMedia = toRaw<input_item_t *>(media);
    if (vlc_playlist_Append(d->m_playlist, rawMedia.constData(), rawMedia.size()) != VLC_SUCCESS)
        throw std::bad_alloc();
    for (const Media &item : media)
        d->rememberLinkFallback(item);
    if (start && vlc_playlist_GoTo(d->m_playlist, offset + *start) == VLC_SUCCESS)
        vlc_playlist_Start(d->m_playlist);
    return true;
}

void
PlaylistController::insert(size_t index, const QVector<Media> &media, bool startPlaying)
{
    Q_D(PlaylistController);

    if (Q_UNLIKELY(media.isEmpty()))
        return;

    if (startPlaying)
        m_playIntent.begin();
    else
        m_playIntent.queueEdited();
    vlc_playlist_locker locker(d->m_playlist);

    auto rawMedia = toRaw<input_item_t *>(media);
    /* We can't insert an empty media. */
    assert(rawMedia.size() > 0);

    int ret = vlc_playlist_RequestInsert(d->m_playlist, index,
                                         rawMedia.constData(), rawMedia.size());
    if (ret != VLC_SUCCESS)
        throw std::bad_alloc();
    if (startPlaying)
    {
        ret = vlc_playlist_GoTo(d->m_playlist, index);
        if (ret != VLC_SUCCESS)
            return;
        vlc_playlist_Start(d->m_playlist);
    }
}

void
PlaylistController::move(const QVector<PlaylistItem> &items, size_t target,
               ssize_t indexHint)
{
    m_playIntent.queueEdited();
    Q_D(PlaylistController);
    vlc_playlist_locker locker(d->m_playlist);

    auto rawItems = toRaw<vlc_playlist_item_t *>(items);
    int ret = vlc_playlist_RequestMove(d->m_playlist, rawItems.constData(),
                                       rawItems.size(), target, indexHint);
    if (ret != VLC_SUCCESS)
        throw std::bad_alloc();
}

void
PlaylistController::remove(const QVector<PlaylistItem> &items, ssize_t indexHint)
{
    m_playIntent.queueEdited();
    Q_D(PlaylistController);
    vlc_playlist_locker locker(d->m_playlist);
    auto rawItems = toRaw<vlc_playlist_item_t *>(items);
    int ret = vlc_playlist_RequestRemove(d->m_playlist, rawItems.constData(),
                                         rawItems.size(), indexHint);
    if (ret != VLC_SUCCESS)
        throw std::bad_alloc();
}

void
PlaylistController::shuffle()
{
    m_playIntent.queueEdited();
    Q_D(PlaylistController);
    vlc_playlist_locker locker(d->m_playlist);
    vlc_playlist_Shuffle(d->m_playlist);
}

// Caller holds the playlist lock. Notifications may still be queued in Qt.
static bool containsOriginalSortItem(vlc_playlist_t *playlist, const QVector<uint64_t> &order)
{
    const QSet<uint64_t> saved(order.begin(), order.end());
    const size_t count = vlc_playlist_Count(playlist);
    for (size_t i = 0; i < count; ++i)
        if (saved.contains(vlc_playlist_item_GetId(vlc_playlist_Get(playlist, i))))
            return true;
    return false;
}

void
PlaylistController::sort(const QVector<vlc_playlist_sort_criterion> &criteria)
{
    Q_D(PlaylistController);
    const bool hadUndo = canUndoSort();
    {
        vlc_playlist_locker locker(d->m_playlist);
        const size_t count = vlc_playlist_Count(d->m_playlist);
        if (count < 2 || criteria.isEmpty())
            return;

        QVector<uint64_t> original;
        if (!hadUndo || !containsOriginalSortItem(d->m_playlist, d->m_orderBeforeSort))
        {
            original.reserve(count);
            for (size_t i = 0; i < count; ++i)
                original.push_back(vlc_playlist_item_GetId(vlc_playlist_Get(d->m_playlist, i)));
        }

        if (vlc_playlist_Sort(d->m_playlist, criteria.constData(), criteria.size()) != VLC_SUCCESS)
            return;
        m_playIntent.queueEdited();
        if (!original.isEmpty())
            d->m_orderBeforeSort = std::move(original);
    }

    if (!hadUndo)
        emit canUndoSortChanged();
}

bool PlaylistController::canUndoSort() const
{
    Q_D(const PlaylistController);
    return !d->m_orderBeforeSort.isEmpty();
}

void PlaylistController::discardSortUndoIfReplaced()
{
    Q_D(PlaylistController);
    if (!canUndoSort())
        return;
    {
        vlc_playlist_locker locker(d->m_playlist);
        if (containsOriginalSortItem(d->m_playlist, d->m_orderBeforeSort))
            return;
        d->m_orderBeforeSort.clear();
    }
    emit canUndoSortChanged();
}

void PlaylistController::undoSort()
{
    Q_D(PlaylistController);
    if (!canUndoSort())
        return;
    {
        vlc_playlist_locker locker(d->m_playlist);
        const size_t count = vlc_playlist_Count(d->m_playlist);
        QHash<uint64_t, size_t> live;
        live.reserve(count);
        for (size_t i = 0; i < count; ++i)
            live.insert(vlc_playlist_item_GetId(vlc_playlist_Get(d->m_playlist, i)), i);

        QVector<size_t> order;
        order.reserve(count);
        for (uint64_t id : d->m_orderBeforeSort)
        {
            const auto it = live.constFind(id);
            if (it == live.constEnd())
                continue;
            order.push_back(it.value());
            live.erase(it);
        }

        if (!order.isEmpty())
        {
            // New entries follow the old ones in their current relative order.
            for (size_t i = 0; i < count; ++i)
                if (live.contains(vlc_playlist_item_GetId(vlc_playlist_Get(d->m_playlist, i))))
                    order.push_back(i);
            if (vlc_playlist_Reorder(d->m_playlist, order.constData(), order.size()) != VLC_SUCCESS)
                return;
            m_playIntent.queueEdited();
        }
        d->m_orderBeforeSort.clear();
    }
    resetSortKey();
    emit canUndoSortChanged();
}

void PlaylistController::sort(PlaylistController::SortKey key, PlaylistController::SortOrder order)
{
    if(key != SortKey::SORT_KEY_NONE)
        setSortKey(key);
    setSortOrder(order);

    sort();
}

void PlaylistController::sort(PlaylistController::SortKey key)
{
    if (key == SortKey::SORT_KEY_NONE)
        return;

    if (getSortKey() != key)
    {
        setSortOrder(SortOrder::SORT_ORDER_ASC);
        setSortKey(key);
    }
    else
    {
        switchSortOrder();
    }

    sort();
}

void PlaylistController::sort(void)
{
    Q_D(PlaylistController);

    if (d->m_sortKey == SortKey::SORT_KEY_NONE)
        return;

    vlc_playlist_sort_criterion crit = {
        static_cast<vlc_playlist_sort_key>(d->m_sortKey),
        static_cast<vlc_playlist_sort_order>(d->m_sortOrder)
    };
    QVector<vlc_playlist_sort_criterion> criteria { crit };
    sort( criteria );
}

void PlaylistController::explore(const PlaylistItem& pItem)
{
    vlc_playlist_item_t * const playlistItem = pItem.raw();
    if( playlistItem )
    {
        input_item_t * const p_input = vlc_playlist_item_GetMedia(playlistItem);
        auto uri = vlc::wrap_cptr( input_item_GetURI(p_input) );

        if( uri && uri.get()[0] != '\0')
        {
            auto path = vlc::wrap_cptr( vlc_uri2path( uri.get() ) );

            if( !path )
                return;

            QString containingDir = QFileInfo( path.get() ).absolutePath();
            /* Terrikon: no isDir() stat here — it blocks the GUI thread on a dead
             * network mount; opening a missing folder just fails quietly */
            QUrl file = QUrl::fromLocalFile( containingDir );
            if( !file.isLocalFile() )
                return;

#ifdef _WIN32
            if (terrikon::startWindowsExplorer(QString::fromUtf8(path.get()),
                                               terrikon::ExplorerMode::Reveal))
                return;
#endif
            QDesktopServices::openUrl( file );
        }
    }
}

int PlaylistController::serialize(const QString &fileName, const QString &snapshot)
{
    Q_D(PlaylistController);
    return recovery::saveQueue(d->m_playlist, fileName, snapshot);
}

bool PlaylistController::restoreSnapshot(qt_intf_t *intf, const QString &path,
                                         const QString &snapshot)
{
    Q_D(PlaylistController);
    if (!recovery::restoreQueue(VLC_OBJECT(intf), d->m_playlist, path, snapshot))
        return false;
    m_playIntent.queueCleared();
    return true;
}

int PlaylistController::currentIndex() const
{
    Q_D(const PlaylistController);
    return d->m_currentIndex;
}

void PlaylistController::scheduleQueuePreviewUpdate()
{
    if (m_queuePreviewUpdatePending)
        return;

    m_queuePreviewUpdatePending = true;
    QMetaObject::invokeMethod(this, [this] {
        m_queuePreviewUpdatePending = false;
        emit queuePreviewChanged();
    }, Qt::QueuedConnection);
}

QVariantList PlaylistController::playlistOrderPreview() const
{
    Q_D(const PlaylistController);
    auto *playlist = d->m_playlist;
    vlc_playlist_locker lock{playlist};
    const size_t first = vlc_playlist_GetCurrentIndex(playlist) + 1;
    const size_t count = vlc_playlist_Count(playlist);
    constexpr size_t limit = 3;

    QVariantList result;
    for (size_t index = first; index < count && index - first < limit; ++index)
    {
        const PlaylistItem item(vlc_playlist_Get(playlist, index));
        result.append(QVariantMap{
            {QStringLiteral("title"), item.getTitle()},
            {QStringLiteral("artist"), item.getArtist()},
            {QStringLiteral("duration"), QVariant::fromValue(item.getDuration())},
        });
    }
    return result;
}

QString PlaylistController::orderedNextTitle() const
{
    Q_D(const PlaylistController);
    auto *playlist = d->m_playlist;
    vlc_playlist_locker lock{playlist};
    if (vlc_playlist_GetPlaybackOrder(playlist) != VLC_PLAYLIST_PLAYBACK_ORDER_NORMAL
        || !vlc_playlist_HasNext(playlist))
        return {};

    const size_t count = vlc_playlist_Count(playlist);
    const size_t successor = vlc_playlist_GetCurrentIndex(playlist) + 1;
    // Match manual Next: only Repeat All can wrap; Repeat One is for EOF.
    const size_t index = successor < count ? successor : 0;
    auto *media = vlc_playlist_item_GetMedia(vlc_playlist_Get(playlist, index));
    return QString::fromUtf8(vlc::wrap_cptr(input_item_GetTitleFbName(media)).get());
}

void PlaylistController::play()
{
    m_playIntent.begin();
    Q_D(PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    vlc_playlist_Start( d->m_playlist );
}

void PlaylistController::pause()
{
    m_playIntent.begin();
    Q_D(PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    vlc_playlist_Pause( d->m_playlist );
}

void PlaylistController::stop()
{
    m_playIntent.begin();
    Q_D(PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    vlc_playlist_Stop( d->m_playlist );
}

void PlaylistController::next()
{
    m_playIntent.begin();
    Q_D(PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    vlc_playlist_Next( d->m_playlist );
}

void PlaylistController::prev()
{
    m_playIntent.begin();
    Q_D(PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    vlc_playlist_Prev( d->m_playlist );
}

void PlaylistController::prevOrReset()
{
    m_playIntent.begin();
    Q_D(PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    bool seek = false;
    vlc_player_t* player = vlc_playlist_GetPlayer( d->m_playlist );
    Q_ASSERT(player);
    if( !vlc_player_IsStarted(player) || vlc_player_GetTime(player) < VLC_TICK_FROM_MS(10) )
    {
        int ret = vlc_playlist_Prev( d->m_playlist );
        if (ret == VLC_SUCCESS)
            vlc_playlist_Start( d->m_playlist );
    }
    else
        seek = true;
    if (seek)
        vlc_player_JumpPos( player, 0.f );
}

void PlaylistController::togglePlayPause()
{
    m_playIntent.begin();
    Q_D(PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    vlc_player_t* player = vlc_playlist_GetPlayer( d->m_playlist );
    if ( vlc_player_IsStarted(player) )
        vlc_player_TogglePause( player );
    else
        vlc_playlist_Start( d->m_playlist );
}

void PlaylistController::toggleRandom()
{
    Q_D(PlaylistController);
    vlc_playlist_playback_order new_order;
    vlc_playlist_locker lock{ d->m_playlist };
    if ( d->m_random )
        new_order = VLC_PLAYLIST_PLAYBACK_ORDER_NORMAL;
    else
        new_order = VLC_PLAYLIST_PLAYBACK_ORDER_RANDOM;
    vlc_playlist_SetPlaybackOrder( d->m_playlist, new_order );
    config_PutInt( "random", new_order );
}

void PlaylistController::toggleRepeatMode()
{
    Q_D(PlaylistController);
    vlc_playlist_playback_repeat new_repeat;
    /* Toggle Normal -> Loop -> Repeat -> Normal ... */
    switch ( d->m_repeat ) {
    case PlaybackRepeat::PLAYBACK_REPEAT_NONE:
        new_repeat = VLC_PLAYLIST_PLAYBACK_REPEAT_ALL;
        break;
    case PlaybackRepeat::PLAYBACK_REPEAT_ALL:
        new_repeat = VLC_PLAYLIST_PLAYBACK_REPEAT_CURRENT;
        break;
    case PlaybackRepeat::PLAYBACK_REPEAT_CURRENT:
    default:
        new_repeat = VLC_PLAYLIST_PLAYBACK_REPEAT_NONE;
        break;
    }
    {
        vlc_playlist_locker lock{ d->m_playlist };
        vlc_playlist_SetPlaybackRepeat( d->m_playlist, new_repeat );
    }
    config_PutInt( "repeat", new_repeat );
}

void PlaylistController::clear()
{
    m_playIntent.queueCleared();
    Q_D(PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    vlc_playlist_Clear( d->m_playlist );
}

void PlaylistController::goTo(uint index, bool startPlaying)
{
    Q_D(PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    size_t count = vlc_playlist_Count( d->m_playlist );
    if (count == 0 || index > count-1)
        return;
    m_playIntent.begin();
    vlc_playlist_GoTo( d->m_playlist, index );
    if (startPlaying)
        vlc_playlist_Start( d->m_playlist );
}

bool PlaylistController::isRandom() const
{
    Q_D(const PlaylistController);
    return d->m_random;
}

void PlaylistController::setRandom(bool random)
{
    Q_D(const PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    vlc_playlist_SetPlaybackOrder( d->m_playlist, random ? VLC_PLAYLIST_PLAYBACK_ORDER_RANDOM : VLC_PLAYLIST_PLAYBACK_ORDER_NORMAL );
}

Playlist PlaylistController::getPlaylist() const
{
    Q_D(const PlaylistController);
    return Playlist(d->m_playlist);
}

void PlaylistController::resetSortKey()
{
    Q_D(PlaylistController);
    d->m_sortKey = SortKey::SORT_KEY_NONE;
    emit sortKeyChanged();
}

PlaylistController::PlaybackRepeat PlaylistController::getRepeatMode() const
{
    Q_D(const PlaylistController);
    return d->m_repeat;
}

void PlaylistController::setRepeatMode(PlaylistController::PlaybackRepeat mode)
{
    Q_D(const PlaylistController);
    vlc_playlist_locker lock{ d->m_playlist };
    vlc_playlist_SetPlaybackRepeat( d->m_playlist, static_cast<vlc_playlist_playback_repeat>(mode) );
}

PlaylistController::MediaStopAction PlaylistController::getMediaStopAction() const
{
    Q_D(const PlaylistController);
    return d->m_mediaStopAction;
}

void PlaylistController::setMediaStopAction(PlaylistController::MediaStopAction action)
{
    Q_D(PlaylistController);
    {
        vlc_playlist_locker lock{d->m_playlist};
        vlc_playlist_SetMediaStoppedAction(d->m_playlist, static_cast<vlc_playlist_media_stopped_action>(action));
        if (action != MEDIA_STOPPED_CONTINUE)
            vlc_player_SetPlayAndPause(vlc_playlist_GetPlayer(d->m_playlist), false);
    }

    // A menu change must affect autoplay now, not one queued event later.
    if (d->m_mediaStopAction != action)
    {
        d->m_mediaStopAction = action;
        emit mediaStopActionChanged(action);
    }
}

bool PlaylistController::isEmpty() const
{
    Q_D(const PlaylistController);
    return d->m_empty;
}

int PlaylistController::count() const
{
    Q_D(const PlaylistController);
    assert(d->m_count <= (size_t)INT_MAX);
    return d->m_count;
}

void PlaylistController::setSortKey(SortKey sortKey)
{
    Q_D(PlaylistController);

    if (sortKey == d->m_sortKey)
        return;

    d->m_sortKey = sortKey;
    emit sortKeyChanged();
}

void PlaylistController::setSortOrder(SortOrder sortOrder)
{
    Q_D(PlaylistController);

    SortOrder order = d->m_sortOrder;
    if(sortOrder == order)
        return;

    d->m_sortOrder = sortOrder;
    emit sortOrderChanged();
}

void PlaylistController::switchSortOrder()
{
    Q_D(PlaylistController);

    SortOrder order = d->m_sortOrder;
    if (order == SortOrder::SORT_ORDER_ASC)
        order = SortOrder::SORT_ORDER_DESC;
    else if (order == SortOrder::SORT_ORDER_DESC)
        order = SortOrder::SORT_ORDER_ASC;
    else
        return;

    d->m_sortOrder = order;
    emit sortOrderChanged();
}

PlaylistController::SortKey PlaylistController::getSortKey() const
{
    Q_D(const PlaylistController);
    return d->m_sortKey;
}

PlaylistController::SortOrder PlaylistController::getSortOrder() const
{
    Q_D(const PlaylistController);
    return d->m_sortOrder;
}

bool PlaylistController::hasNext() const
{
    Q_D(const PlaylistController);
    return d->m_hasNext;
}

bool PlaylistController::hasPrev() const
{
    Q_D(const PlaylistController);
    return d->m_hasPrev;
}

QVariantList PlaylistController::getSortKeyTitleList() const
{
    Q_D(const PlaylistController);

    return d->sortKeyTitleList;
}

bool PlaylistController::isInitialized() const
{
    Q_D(const PlaylistController);
    return d->m_initialized;
}

  } // namespace playlist
} // namespace vlc
