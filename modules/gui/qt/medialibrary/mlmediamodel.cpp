/******************************************************************************
 * Copyright (C) 2024 VLC authors and VideoLAN
 *
 * Author: Ash <ashutoshv191@gmail.com>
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
 ******************************************************************************/
#include "util/vlctick.hpp"

#include "mlmediamodel.hpp"
#include "mlhelper.hpp"
#include "terrikon/media_tools.hpp"
#include "terrikon/media_trash.hpp"
#include "dialogs/dialogs_provider.hpp"
#include "dialogs/dialogs/dialogmodel.hpp"
#include <QFileInfo>
#include <QPointer>
#include <QGuiApplication>
#include <QWindow>

MLMediaModel::MLMediaModel(QObject *par)
    : MLBaseModel(par)
{
}

void MLMediaModel::setMediaIsFavorite(const QModelIndex &index, bool isFavorite)
{
    assert(m_mediaLib != nullptr);

    const auto media = static_cast<MLMedia *>(item(index.row()));
    assert(media != nullptr);

    // on ML thread
    m_mediaLib->runOnMLThread(this, [id = media->getId().id, isFavorite](vlc_medialibrary_t *ml)
    {
        vlc_ml_media_set_favorite(ml, id, isFavorite);
    });

    media->setIsFavorite(isFavorite);

    emit dataChanged(index, index, { MEDIA_IS_FAVORITE });
}

QUrl MLMediaModel::getParentURL(const QModelIndex &index) {
    const auto media = static_cast<MLMedia *>(item(index.row()));
    assert(media != nullptr);
    return getParentURL(media);
}

QUrl MLMediaModel::getParentURL(const MLMedia *media) const{
    assert(media != nullptr);
    return getParentURLFromURL(media->mrl());
}

bool MLMediaModel::getPermissions(const MLMedia* media) const
{
    QString mrl = media->mrl();

    QUrl fileUrl(mrl);
    QString localPath = fileUrl.toLocalFile();

    if (localPath.isEmpty())
        return false;

    QUrl parentUrl = getParentURL(media);
    QString parentPath = parentUrl.toLocalFile();

    if (parentPath.isEmpty())
        return false;

    /* This is asked on the interface thread, for every getDataAt() (a
     * hover, a drag, a menu): the file of a network drive that does not
     * answer must not be waited for here */
    return terrikon::writableSoon(localPath, parentPath);
}

void MLMediaModel::moveFileToTrash(MLItemId id, QString mrl, QString name)
{
    const QString path = terrikon::trashableMediaPath(mrl);
    if (!id.isValid() || id.hasParent() || path.isEmpty() || !m_mediaLib)
    {
        if (auto *errors = DialogErrorModel::getInstance())
            errors->pushError(qtr("Move File to Trash"),
                              qtr("The selected file is no longer available or has changed."));
        return;
    }

    if (name.isEmpty())
        name = QFileInfo(path).fileName();

    // The menu data is the immutable selection. The modal can dispatch a
    // model reset, sort, or even destroy this model.
    const QPointer<MLMediaModel> self(this);
    const QPointer<MediaLib> library(m_mediaLib);
    quintptr owner = 0;
#ifdef _WIN32
    // Keep the real top-level window across the confirmation. Read its
    // native handle on the GUI thread only after the modal returns.
    QPointer<QWindow> ownerWindow(QGuiApplication::focusWindow());
    while (ownerWindow && ownerWindow->transientParent())
        ownerWindow = ownerWindow->transientParent();
#endif
    auto *dialogs = DialogsProvider::getInstance();
    if (!dialogs || !dialogs->questionDialog(
            qtr("Move \"%1\" to the trash?\n%2").arg(name, path),
            qtr("Move File to Trash"), true))
        return;
    if (!self || !library || self->m_mediaLib != library)
        return;
#ifdef _WIN32
    if (!ownerWindow)
    {
        ownerWindow = QGuiApplication::focusWindow();
        while (ownerWindow && ownerWindow->transientParent())
            ownerWindow = ownerWindow->transientParent();
    }
    if (ownerWindow)
        owner = ownerWindow->winId();
#endif

    struct Ctx {
        terrikon::MediaTrashResult result = terrikon::MediaTrashResult::Changed;
        bool reloadFailed = false;
    };
    library->runOnMLThread<Ctx>(library,
        [id, mrl, owner](vlc_medialibrary_t *ml, Ctx &ctx) {
            ml_unique_ptr<vlc_ml_media_t> media(vlc_ml_get_media(ml, id.id));
            if (!media)
                return;

            // Never resolve a view row again or move a different MRL if the
            // media library entry changed while confirmation was open.
            ctx.result = terrikon::moveConfirmedMediaToTrash(mrl, MLMedia(media.get()).mrl(), owner);
            if (ctx.result == terrikon::MediaTrashResult::Moved
                || ctx.result == terrikon::MediaTrashResult::GoneUnconfirmed)
            {
                const QString parent = getParentURLFromURL(mrl).toString(QUrl::FullyEncoded);
                ctx.reloadFailed = vlc_ml_reload_folder(ml, qtu(parent)) != VLC_SUCCESS;
            }
        },
        [](quint64, Ctx &ctx) {
            if (ctx.result == terrikon::MediaTrashResult::Cancelled)
                return;
            auto *errors = DialogErrorModel::getInstance();
            if (!errors)
                return;
            if (ctx.result == terrikon::MediaTrashResult::Changed)
                errors->pushError(qtr("Move File to Trash"),
                                  qtr("The selected file is no longer available or has changed."));
            else if (ctx.result == terrikon::MediaTrashResult::Failed)
                errors->pushError(qtr("Move File to Trash"),
                                  qtr("Could not confirm that the selected file was moved to the trash."));
            else if (ctx.result == terrikon::MediaTrashResult::NotMoved)
                errors->pushError(qtr("Move File to Trash"),
                                  qtr("The file is still at its original location. The move to the trash was not confirmed."));
            else if (ctx.result == terrikon::MediaTrashResult::GoneUnconfirmed)
                errors->pushError(qtr("Move File to Trash"),
                                  qtr("The file is no longer at its original location, but Windows did not confirm that it was moved to the trash."));
            else if (ctx.reloadFailed)
                errors->pushError(qtr("Move File to Trash"),
                                  qtr("The file was moved to the trash, but the media library could not be refreshed."));
        });
}

vlc_ml_sorting_criteria_t MLMediaModel::nameToCriteria(QByteArray name) const
{
    return QHash<QByteArray, vlc_ml_sorting_criteria_t> {
        {QByteArrayLiteral("title"), VLC_ML_SORTING_ALPHA},
        {QByteArrayLiteral("duration"), VLC_ML_SORTING_DURATION},
        {QByteArrayLiteral("insertion"), VLC_ML_SORTING_INSERTIONDATE},
    }.value(name, VLC_ML_SORTING_DEFAULT);
}

QHash<int, QByteArray> MLMediaModel::roleNames() const
{
    return {
        {MEDIA_ID, QByteArrayLiteral("id")},
        {MEDIA_TITLE, QByteArrayLiteral("title")},
        {MEDIA_TITLE_FIRST_SYMBOL, QByteArrayLiteral("title_first_symbol")},
        {MEDIA_FILENAME, QByteArrayLiteral("fileName")},
        {MEDIA_SMALL_COVER, QByteArrayLiteral("small_cover")},
        {MEDIA_DURATION, QByteArrayLiteral("duration")},
        {MEDIA_MRL, QByteArrayLiteral("mrl")},
        {MEDIA_IS_VIDEO, QByteArrayLiteral("isVideo")},
        {MEDIA_IS_FAVORITE, QByteArrayLiteral("isFavorite")},
        {MEDIA_IS_LOCAL, QByteArrayLiteral("isLocal")},
        {MEDIA_PROGRESS, QByteArrayLiteral("progress")},
        {MEDIA_PLAYCOUNT, QByteArrayLiteral("playcount")},
        {MEDIA_LAST_PLAYED_DATE, QByteArrayLiteral("last_played_date")},
        {MEDIA_IS_DELETABLE_FILE, QByteArrayLiteral("isDeletableFile")},
    };
}

QVariant MLMediaModel::itemRoleData(const MLItem *item, int role) const
{
    const auto media = static_cast<const MLMedia *>(item);
    assert(media != nullptr);

    switch(role)
    {
    case MEDIA_ID:
        return QVariant::fromValue(media->getId());
    case MEDIA_TITLE:
        return QVariant::fromValue(media->title());
    case MEDIA_TITLE_FIRST_SYMBOL:
        return QVariant::fromValue(getFirstSymbol(media->title()));
    case MEDIA_FILENAME:
        return QVariant::fromValue(media->fileName());
    case MEDIA_SMALL_COVER: // depends on the type of media
        if (const auto video = dynamic_cast<const MLVideo *>(media))
        {
            vlc_ml_thumbnail_status_t status;
            const QString thumbnail(video->smallCover(&status));
            if (status == VLC_ML_THUMBNAIL_STATUS_MISSING || status == VLC_ML_THUMBNAIL_STATUS_FAILURE)
                generateThumbnail(video);
            return QVariant::fromValue(thumbnail);
        }
        else if (const auto audio = dynamic_cast<const MLAudio *>(media))
            return QVariant::fromValue(audio->smallCover());
        else
            Q_UNREACHABLE();
    case MEDIA_DURATION:
        return QVariant::fromValue(media->duration());
    case MEDIA_MRL:
        return QVariant::fromValue(media->mrl());
    case MEDIA_IS_VIDEO:
        return QVariant::fromValue(media->type() != VLC_ML_MEDIA_TYPE_AUDIO);
    case MEDIA_IS_FAVORITE:
        return QVariant::fromValue(media->isFavorite());
    case MEDIA_IS_LOCAL:
    {
        QUrl mediaUrl(media->mrl());
        return QVariant::fromValue(mediaUrl.isLocalFile());
    }
    case MEDIA_PROGRESS:
        return QVariant::fromValue(media->progress());
    case MEDIA_PLAYCOUNT:
        return QVariant::fromValue(media->playCount());
    case MEDIA_LAST_PLAYED_DATE:
        return QVariant::fromValue( media->lastPlayedDate().toString( QLocale::system().dateFormat( QLocale::ShortFormat ) ) );
    case MEDIA_IS_DELETABLE_FILE:
        return QVariant::fromValue(getPermissions(media));
    }
    return {};
}

void MLMediaModel::onVlcMlEvent(const MLEvent &event)
{
    switch(event.i_type)
    {
    // common
    case VLC_ML_EVENT_MEDIA_ADDED:
        requestResetForAddedMedia();
        return;
    case VLC_ML_EVENT_MEDIA_UPDATED:
    {
        MLItemId itemId(event.modification.i_entity_id, VLC_ML_PARENT_UNKNOWN);
        updateItemInCache(itemId);
        return;
    }
    case VLC_ML_EVENT_MEDIA_DELETED:
    {
        MLItemId itemId(event.modification.i_entity_id, VLC_ML_PARENT_UNKNOWN);
        deleteItemInCache(itemId);
        return;
    }
    // audio specific
    case VLC_ML_EVENT_ALBUM_UPDATED:
        if (m_parent.id != 0 && m_parent.type == VLC_ML_PARENT_ALBUM && m_parent.id == event.modification.i_entity_id)
            emit resetRequested();
        return;
    case VLC_ML_EVENT_ALBUM_DELETED:
        if (m_parent.id != 0 && m_parent.type == VLC_ML_PARENT_ALBUM && m_parent.id == event.deletion.i_entity_id)
            emit resetRequested();
        return;
    case VLC_ML_EVENT_GENRE_DELETED:
        if (m_parent.id != 0 && m_parent.type == VLC_ML_PARENT_GENRE && m_parent.id == event.deletion.i_entity_id)
            emit resetRequested();
        return;
    default:
        MLBaseModel::onVlcMlEvent(event);
    }
}

void MLMediaModel::generateThumbnail(const MLVideo *video) const
{
    assert(video != nullptr);

    // on ML thread
    m_mediaLib->runOnMLThread(this, [id = video->getId().id](vlc_medialibrary_t *ml)
    {
        vlc_ml_media_generate_thumbnail(ml, id, VLC_ML_THUMBNAIL_SMALL, 512, 320, .15);
    });
}

// Loader related member functions
std::unique_ptr<MLListCacheLoader>
MLMediaModel::createMLLoader() const
{
    return std::make_unique<MLListCacheLoader>(m_mediaLib, std::make_shared<MLMediaModel::Loader>(*this));
}

size_t MLMediaModel::Loader::count(vlc_medialibrary_t *ml, const vlc_ml_query_params_t *queryParams) const
{
    if (m_parent.id <= 0)
        return vlc_ml_count_media(ml, queryParams);
    return vlc_ml_count_media_of(ml, queryParams, m_parent.type, m_parent.id);
}

std::vector<std::unique_ptr<MLItem>>
MLMediaModel::Loader::load(vlc_medialibrary_t *ml, const vlc_ml_query_params_t *queryParams) const
{
    ml_unique_ptr<vlc_ml_media_list_t> mediaList;

    if (m_parent.id <= 0)
        mediaList.reset(vlc_ml_list_media(ml, queryParams));
    else
        mediaList.reset(vlc_ml_list_media_of(ml, queryParams, m_parent.type, m_parent.id));

    if (mediaList == nullptr)
        return {};

    std::vector<std::unique_ptr<MLItem>> res;

    for (vlc_ml_media_t &media : ml_range_iterate<vlc_ml_media_t>(mediaList))
        if (media.i_type != VLC_ML_MEDIA_TYPE_AUDIO)
            res.emplace_back(std::make_unique<MLVideo>(&media));
        else if (media.i_type == VLC_ML_MEDIA_TYPE_AUDIO)
            res.emplace_back(std::make_unique<MLAudio>(ml, &media));
        else
            Q_UNREACHABLE();
    return res;
}

std::unique_ptr<MLItem>
MLMediaModel::Loader::loadItemById(vlc_medialibrary_t *ml, MLItemId itemId) const
{
    assert(itemId.type == VLC_ML_PARENT_UNKNOWN);
    ml_unique_ptr<vlc_ml_media_t> media(vlc_ml_get_media(ml, itemId.id));

    if (media == nullptr)
        return nullptr;

    if (media->i_type != VLC_ML_MEDIA_TYPE_AUDIO)
        return std::make_unique<MLVideo>(media.get());
    else if (media->i_type == VLC_ML_MEDIA_TYPE_AUDIO)
        return std::make_unique<MLAudio>(ml, media.get());
    else
        Q_UNREACHABLE();
    return nullptr;
}
