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

#include <algorithm>
#include <numeric>
#include "terrikon/queue_selection.hpp"
#include <cassert>
#include "medialib.hpp"
#include <vlc_cxx_helpers.hpp>

#include "util/listcache.hpp"

// MediaLibrary includes
#include "mlbasemodel.hpp"
#include "mlhelper.hpp"

#include "util/base_model_p.hpp"
#include "util/asynctask.hpp"

#include <QPointer>
#include <QQmlEngine>
#include <QTimer>


/// MLListCache

using MLListCache = ListCache<std::unique_ptr<MLItem>>;

template<>
bool MLListCache::compareItems(const ItemType& a, const ItemType& b)
{
    return a->getId() == b->getId();
}

static constexpr ssize_t COUNT_UNINITIALIZED = MLListCache::COUNT_UNINITIALIZED;

/// MLBaseModelPrivate

class MLBaseModelPrivate : public BaseModelPrivateT<std::unique_ptr<MLItem>>
{
    Q_DECLARE_PUBLIC(MLBaseModel)

private:
    using Parent = BaseModelPrivateT<std::unique_ptr<MLItem>>;

public:
    MLBaseModelPrivate(MLBaseModel* pub)
        : Parent(pub)
    {}

    QTimer m_additions;

    void validateCache() const override
    {
        Q_Q(const MLBaseModel);

        // this will cancel all queued up loadItemsTask and related ML specific operations
        q->m_itemLoader = nullptr;

        Parent::validateCache();
    }

    std::unique_ptr<ListCacheLoader<std::unique_ptr<MLItem>>> createLoader() const override
    {
        Q_Q(const MLBaseModel);
        return q->createMLLoader();
    }

    bool cachable() const override {
        Q_Q(const MLBaseModel);
        return Parent::cachable() && q->m_mediaLib;
    }

    bool loading() const override
    {
        Q_Q(const MLBaseModel);
        return Parent::loading() || !q->m_mediaLib;
    }

    bool initializeModel() override
    {
        Q_Q(MLBaseModel);
        if (m_qmlInitializing || !q->m_mediaLib)
            return false;

        if ( q->m_ml_event_handle == nullptr )
            q->m_ml_event_handle.reset( q->m_mediaLib->registerEventListener(MLBaseModel::onVlcMlEvent, q ) );

        invalidateCache();
        return true;
    }

    //this will load data until id is in the cache, then returns its position
    void getIndexFromIdImpl(MLItemId id, std::function<void (std::optional<int> index)> cb) const
    {
        Q_Q(const MLBaseModel);

        int index;
        MLItem* item = q->findInCache(id, &index);

        if (item) {
            cb(index);
        }
        else
        {
            unsigned int loaded = q->getLoadedCount();
            int count = q->getCount();
            int limit = q->getLimit();
            //item doesn't exists
            if ((limit != 0 && count >= limit) || loaded == getMaximumCount()) {
                cb(std::nullopt);
            }
            else
            {
                //load data until we have our item in cache
                QObject::connect(q, &MLBaseModel::dataChanged, q, [this, id, cb](){
                    getIndexFromIdImpl(id, cb);
                }, Qt::SingleShotConnection);

                if (m_cache)
                    m_cache->fetchMore();
            }
        }
    }

    QJSValue itemToJSValue(const MLItem* item) const {
        Q_Q(const MLBaseModel);
        if (!item)
            return QJSValue::NullValue;

        QMap<QString, QVariant> dataDict;
        const QHash<int, QByteArray> roles = q->roleNames();
        if (item) // item may fail to load
            for (int role: roles.keys())
                dataDict[roles[role]] = q->itemRoleData(item, role);
        auto jsEngine = qjsEngine(q);
        return jsEngine->toScriptValue(dataDict);
    }

    //FIXME: building Promise from C++ should be available to other classes
    std::tuple<QJSValue, QJSValue, QJSValue> makeJSPromise() const
    {
        Q_Q(const MLBaseModel);
        auto jsEngine = qjsEngine(q);
        QJSValue promiseRet = jsEngine->evaluate(
            //no newline at beginning of string, () surrounding is mandatory
            R"raw((function() {
    let resolve;
    let reject;
    let p = new Promise((_resolve, _reject) => {
        resolve = _resolve;
        reject = _reject;
    });
    return [p, resolve, reject];
}())
)raw");
        assert(promiseRet.isArray());
        assert(promiseRet.property(QStringLiteral("length")).toInt() == 3);
        QJSValue p = promiseRet.property(0);
        QJSValue resolve = promiseRet.property(1);
        assert(resolve.isCallable());
        QJSValue reject = promiseRet.property(2);
        assert(reject.isCallable());
        return {p, resolve, reject};
    }
};

// MLBaseModel

MLBaseModel::MLBaseModel(QObject *parent)
    : BaseModel(new MLBaseModelPrivate(this), parent)
    , m_ml_event_handle( nullptr, [this](vlc_ml_event_callback_t* cb ) {
            assert( m_mediaLib != nullptr );
            m_mediaLib->unregisterEventListener( cb );
        })
{
    Q_D(MLBaseModel);
    d->m_additions.setSingleShot(true);
    d->m_additions.setInterval(250);
    connect(&d->m_additions, &QTimer::timeout, this, &MLBaseModel::resetRequested);
    connect(this, &MLBaseModel::resetRequested, &d->m_additions, &QTimer::stop);
    connect( this, &MLBaseModel::resetRequested, this, &MLBaseModel::onResetRequested );

    connect( this, &MLBaseModel::mlChanged, this, &MLBaseModel::loadingChanged );
    connect( this, &MLBaseModel::countChanged, this, &MLBaseModel::loadingChanged );
    connect( this, &MLBaseModel::favoriteOnlyChanged, this, &MLBaseModel::resetRequested );
    // Positional queries can outlive cache reloads. A revision change makes
    // unseen row identities untrustworthy, but already captured IDs survive.
    const auto rowsChanged = [this] { ++m_playbackRowsRevision; };
    connect(this, &MLBaseModel::resetRequested, this, rowsChanged);
    connect(this, &MLBaseModel::modelAboutToBeReset, this, rowsChanged);
    connect(this, &MLBaseModel::rowsAboutToBeInserted, this, rowsChanged);
    connect(this, &MLBaseModel::rowsAboutToBeRemoved, this, rowsChanged);
    connect(this, &MLBaseModel::rowsAboutToBeMoved, this, rowsChanged);
    connect(this, &MLBaseModel::layoutAboutToBeChanged, this, rowsChanged);
    connect(this, &MLBaseModel::offsetChanged, this, rowsChanged);
    connect(this, &MLBaseModel::limitChanged, this, rowsChanged);
    connect(this, &MLBaseModel::mlChanged, this, rowsChanged);
}

/* For std::unique_ptr, see Effective Modern C++, Item 22 */
MLBaseModel::~MLBaseModel() = default;

void MLBaseModel::sortByColumn(QByteArray criteria, Qt::SortOrder order)
{
    Q_D(MLBaseModel);
    if (d->m_sortOrder == order && d->m_sortCriteria == criteria)
        return;

    d->m_sortOrder = order;
    d->m_sortCriteria = criteria;
    emit sortOrderChanged();
    emit sortCriteriaChanged();
    resetCache();
}

quint64 MLBaseModel::loadItems(const QVector<int> &indexes, MLBaseModel::ItemCallback cb)
{
    Q_D(MLBaseModel);
    if (!m_itemLoader)
        m_itemLoader = createMLLoader();

    return m_itemLoader->loadItemsTask(d->m_offset, indexes, cb);
}

quint64 MLBaseModel::loadPlaybackItems(const QVector<int> &indexes, ItemCallback cb)
{
    Q_D(MLBaseModel);
    // Use an immutable query and a task target that is independent of the
    // view's cache loader. A refresh or page switch must not cancel a click.
    auto loader = createMLLoader();
    return loader->loadItemsTask(d->m_offset, indexes, std::move(cb), m_mediaLib);
}

// The whole-list action can repeat its read without adopting the view's
// new sort, filter, parent or offset. The queued task retains its own MLOp.
std::function<void(MLBaseModel::ItemCallback)>
MLBaseModel::playbackItemsQuery(const QVector<int> &indexes)
{
    Q_D(MLBaseModel);
    auto loader = std::shared_ptr<MLListCacheLoader>(createMLLoader());
    const QPointer<MediaLib> library(m_mediaLib);
    return [loader, library, offset = d->m_offset, indexes](ItemCallback cb) {
        if (library)
            loader->loadItemsTask(offset, indexes, std::move(cb), library);
    };
}


void MLBaseModel::getData(const QModelIndexList &indexes, QJSValue callback)
{
    if (!callback.isCallable()) // invalid argument
        return;

    QVector<int> indx;
    std::transform(indexes.begin(), indexes.end()
                   , std::back_inserter(indx)
                   , std::mem_fn(&QModelIndex::row));

    getDataFlat(indx, callback);
}

void MLBaseModel::getDataFlat(const QVector<int> &indexes, QJSValue callback)
{
    if (!callback.isCallable()) // invalid argument
        return;

    std::shared_ptr<quint64> requestId = std::make_shared<quint64>();

    ItemCallback cb = [this, indxSize = indexes.size(), callback, requestId]
    (quint64 id, std::vector<std::unique_ptr<MLItem>> &items) mutable
    {
        auto jsEngine = qjsEngine(this);
         if (!jsEngine || *requestId != id)
            return;

        assert((int)items.size() == indxSize);

        const QHash<int, QByteArray> roles = roleNames();
        auto jsArray = jsEngine->newArray(indxSize);

        for (int i = 0; i < indxSize; ++i)
        {
            const auto &item = items[i];

            QJSValue jsitem;
            if (item) // item may fail to load
                jsitem = d_func()->itemToJSValue(item.get());
            else
                jsitem = jsEngine->newObject();


            jsArray.setProperty(i, jsitem);
        }

        callback.call({jsArray});
    };

    *requestId = loadItems(indexes, cb);
}


Q_INVOKABLE QJSValue MLBaseModel::getDataById(MLItemId id)
{
    Q_D(const MLBaseModel);

    auto [p, resolve, reject] = d->makeJSPromise();

    MLItem* item = findInCache(id, nullptr);
    if (item)
    {
        resolve.call({d->itemToJSValue(item)});
    }
    else
    {
        if (!m_itemLoader)
            m_itemLoader = createMLLoader();

        m_itemLoader->loadItemByIdTask(
            id,
            [this, resolve=std::move(resolve), reject=std::move(reject)](size_t taskId, MLListCache::ItemType&& item)
            {
                Q_UNUSED(taskId);

                if (!item)
                {
                    reject.call();
                    return;
                }

                resolve.call({d_func()->itemToJSValue(item.get())});
            }
        );
    }
    return p;
}


Q_INVOKABLE QJSValue MLBaseModel::getIndexFromId(MLItemId id)
{
    Q_D(const MLBaseModel);

    auto [p, resolve, reject] = d->makeJSPromise();
    auto cb = [resolve = resolve, reject = reject](std::optional<int> index)
    {
        if (index.has_value())
            resolve.call({*index});
        else
            reject.call(); //not present
    };

    getIndexFromId2(id, cb);
    return p;
}

void MLBaseModel::getIndexFromId2(MLItemId id, std::function<void (std::optional<int>)> cb)
{
    Q_D(const MLBaseModel);

    d->getIndexFromIdImpl(id, cb);
}

QVariant MLBaseModel::data(const QModelIndex &index, int role) const
{
    Q_D(const MLBaseModel);
    const std::unique_ptr<MLItem>* mlItem = d->item(index.row());
    if (mlItem && *mlItem)
        return itemRoleData(mlItem->get(), role);

    return {};
}

void MLBaseModel::addAndPlay(const QModelIndexList &list, const QStringList &options,
                             const QVariant &selectedIdentity)
{
    if (!m_mediaLib || list.isEmpty())
        return;
    const QPointer<MediaLib> library(m_mediaLib);
    const auto selection = library->beginPlaybackSelection();
    const bool strict = list.size() == 1 || selectedIdentity.isValid();
    QVariantList ids;
    ids.reserve(list.size());
    QVector<int> uncachedRows;
    QVector<qsizetype> uncachedPositions;
    for (qsizetype i = 0; i < list.size(); ++i)
    {
        const auto &index = list[i];
        if (!index.isValid() || index.model() != this)
        {
            if (i == 0 && strict)
            {
                library->playbackSelectionUnavailable(selection);
                return;
            }
            continue;
        }
        // A delegate knows its own ID even if its cache chunk was evicted.
        // Keep it rather than reading a potentially shifted positional row.
        if (i == 0 && selectedIdentity.isValid())
        {
            if (!selectedIdentity.canConvert<MLItemId>() || !selectedIdentity.value<MLItemId>().isValid())
            {
                library->playbackSelectionUnavailable(selection);
                return;
            }
            ids.push_back(selectedIdentity);
        }
        else if (const auto *item = itemCache(index.row()))
        {
            if (item->getId().isValid())
                ids.push_back(QVariant::fromValue(item->getId()));
            else if (i == 0 && strict)
            {
                library->playbackSelectionUnavailable(selection);
                return;
            }
        }
        else
        {
            // Resolve unseen rows from the same loader/query on the worker.
            // This also covers bulk selection started while scrolled down.
            uncachedRows.push_back(index.row());
            uncachedPositions.push_back(ids.size());
            ids.push_back(QVariant{});
        }
    }
    if (uncachedRows.isEmpty())
    {
        if (ids.isEmpty())
            library->playbackSelectionUnavailable(selection);
        else
            library->addAndPlay(ids, options, selection, strict);
        return;
    }

    // MediaView's explicit delegate ID means "play this song and the
    // following range", not a bulk selection of independently chosen rows.
    // Fetch its contiguous range as a single snapshot, not a mixture of
    // cached IDs and positions read after a metadata change.
    if (selectedIdentity.isValid())
    {
        QVector<int> rows;
        rows.reserve(list.size());
        for (const auto &index : list)
        {
            if (!index.isValid() || index.model() != this
                || (!rows.isEmpty() && index.row() != rows.back() + 1))
                break;
            rows.push_back(index.row());
        }
        if (rows.size() == list.size())
        {
            loadPlaybackRange(rows, 0, selectedIdentity.value<MLItemId>(),
                [library, selection, options](const QVariantList &resolved, int) {
                    if (library)
                        library->addAndPlay(resolved, options, selection, true);
                });
            return;
        }
    }

    const QPointer<MLBaseModel> model(this);
    const auto revision = m_playbackRowsRevision;
    loadPlaybackItems(uncachedRows, [model, revision, library, selection, options, strict,
                             ids = std::move(ids), uncachedPositions](quint64,
                                std::vector<std::unique_ptr<MLItem>> &items) mutable {
        if (!library || !library->acceptsPlaybackAppend(selection))
            return;
        const bool unchanged = model && model->m_mediaLib == library
            && model->m_playbackRowsRevision == revision;
        if (unchanged)
            for (size_t i = 0; i < items.size() && i < size_t(uncachedPositions.size()); ++i)
                if (items[i] && items[i]->getId().isValid())
                    ids[uncachedPositions[i]] = QVariant::fromValue(items[i]->getId());
        if (strict && (ids.isEmpty() || !ids.front().isValid()))
        {
            library->playbackSelectionUnavailable(selection);
            return;
        }
        ids.erase(std::remove_if(ids.begin(), ids.end(), [](const QVariant &id) {
            return !id.isValid();
        }), ids.end());
        if (ids.isEmpty())
            library->playbackSelectionUnavailable(selection);
        else
        {
            if (!unchanged)
                library->playbackSelectionIncomplete(selection);
            library->addAndPlay(ids, options, selection, strict);
        }
    });
}

void MLBaseModel::loadPlaybackRange(const QVector<int> &indexes, int selected, MLItemId expected,
                                    std::function<void(const QVariantList &, int)> deliver)
{
    const QPointer<MediaLib> library(m_mediaLib);
    const QPointer<MLBaseModel> model(this);
    const auto revision = m_playbackRowsRevision;
    const auto query = playbackItemsQuery(indexes);

    // Each read of the contiguous list is one ML query. A metadata event
    // says only that an ID changed, not whether its sort or membership did.
    // Keep the original query and make at most one fresh read after a change.
    const auto playSnapshot = [selected, expected, deliver]
        (std::vector<std::unique_ptr<MLItem>> &items) {
        QVariantList ids;
        const auto start = terrikon::appendSelectedQueueIds(static_cast<int>(items.size()), selected, expected, ids,
            [&items](int i) -> std::optional<MLItemId> {
                if (!items[i] || !items[i]->getId().isValid())
                    return std::nullopt;
                return items[i]->getId();
            },
            [](const MLItemId &id) { return QVariant::fromValue(id); });
        if (!start)
            return false;
        deliver(ids, *start);
        return true;
    };
    const auto playSelected = [deliver, expected] {
        deliver({QVariant::fromValue(expected)}, 0);
    };

    query([model, revision, library, query, playSnapshot, playSelected]
          (quint64, std::vector<std::unique_ptr<MLItem>> &items) {
        if (!library)
            return;
        if (!model || model->m_mediaLib != library)
        {
            playSelected();
            return;
        }
        if (model->m_playbackRowsRevision == revision && playSnapshot(items))
            return;

        query([playSnapshot, playSelected]
              (quint64, std::vector<std::unique_ptr<MLItem>> &fresh) {
            // A subsequent event doesn't invalidate a coherent snapshot.
            // If the chosen occurrence shifted or vanished, play only the
            // original ID (MediaLib checks existence), not a different row.
            if (!playSnapshot(fresh))
                playSelected();
        });
    });
}

void MLBaseModel::playFrom(int row)
{
    const int count = rowCount();
    if (!m_mediaLib || row < 0 || row >= count)
        return;
    const QPointer<MediaLib> library(m_mediaLib);
    const auto selection = library->beginPlaybackSelection(true);
    // Capture what was displayed before a fresh positional query can see a
    // different row. A cache miss cannot safely identify the user's selection.
    const auto *selected = itemCache(row);
    if (!selected || !selected->getId().isValid())
    {
        library->playbackSelectionUnavailable(selection);
        return;
    }

    QVector<int> indx(count);
    std::iota(indx.begin(), indx.end(), 0);

    loadPlaybackRange(indx, row, selected->getId(),
        [library, selection](const QVariantList &ids, int start) {
            if (library)
                library->playFrom(ids, start, selection);
        });
}

vlc_ml_sorting_criteria_t MLBaseModel::getMLSortingCriteria() const
{
    Q_D(const MLBaseModel);
    return nameToCriteria(d->m_sortCriteria.toUtf8());
}

//-------------------------------------------------------------------------------------------------

void MLBaseModel::requestResetForAddedMedia()
{
    ++m_playbackRowsRevision;
    Q_D(MLBaseModel);
    // A scan sends individual additions. Don't restart the timer on each
    // one: a long scan should still show incremental progress.
    if (!d->m_additions.isActive())
        d->m_additions.start();
}

void MLBaseModel::onVlcMlEvent(const MLEvent &event)
{
    Q_D(MLBaseModel);
    switch(event.i_type)
    {
        case VLC_ML_EVENT_BACKGROUND_IDLE_CHANGED:
            if ( event.background_idle_changed.b_idle &&
                 (m_need_reset || d->m_additions.isActive()) )
            {
                emit resetRequested();
                m_need_reset = false;
            }
            break;
        case VLC_ML_EVENT_MEDIA_THUMBNAIL_GENERATED:
        {
            if (event.media_thumbnail_generated.b_success) {
                if (!d->m_cache)
                    break;

                ssize_t stotal = d->m_cache->queryCount();
                if (stotal == COUNT_UNINITIALIZED)
                    break;

                int row = 0;

                /* Only consider items available locally in cache */
                MLItemId itemId{event.media_thumbnail_generated.i_media_id, VLC_ML_PARENT_UNKNOWN};
                MLItem* item = findInCache(itemId, &row);
                if (item)
                {
                    vlc_ml_thumbnail_status_t status = VLC_ML_THUMBNAIL_STATUS_FAILURE;
                    QString mrl;
                    if (event.media_thumbnail_generated.b_success)
                    {
                        mrl = qfu(event.media_thumbnail_generated.psz_mrl);
                        status = event.media_thumbnail_generated.i_status;
                    }
                    thumbnailUpdated(index(row), item, mrl, status);
                }
            }
            break;
        }
    }

    if (m_mediaLib && m_mediaLib->idle() && m_need_reset)
    {
        emit resetRequested();
        m_need_reset = false;
    }
}

void MLBaseModel::onVlcMlEvent(void* data, const vlc_ml_event_t* event)
{
    auto self = static_cast<MLBaseModel*>(data);
    //MLEvent is not copiable, but lambda needs to be copiable
    auto  mlEvent = std::make_shared<MLEvent>(event);
    QMetaObject::invokeMethod(self, [self, mlEvent] () mutable {
        self->onVlcMlEvent(*mlEvent);
    });
}

MLItemId MLBaseModel::parentId() const
{
    return m_parent;
}

void MLBaseModel::setParentId(MLItemId parentId)
{
    m_parent = parentId;
    resetCache();
    m_itemLoader.reset();
    emit parentIdChanged();
}

void MLBaseModel::unsetParentId()
{
    setParentId({});
}

MediaLib* MLBaseModel::ml() const
{
    return m_mediaLib;
}

void MLBaseModel::setMl(MediaLib* medialib)
{
    Q_D(MLBaseModel);
    assert(medialib);

    if (m_mediaLib == medialib)
        return;

    m_mediaLib = medialib;
    d->initializeModel();
    mlChanged();
}

bool MLBaseModel::getFavoriteOnly() const
{
    return m_favoriteOnly;
}

void MLBaseModel::setFavoriteOnly(const bool favoriteOnly)
{
    if (m_favoriteOnly == favoriteOnly)
        return;
    m_favoriteOnly = favoriteOnly;
    emit favoriteOnlyChanged();
}

MLItem *MLBaseModel::item(int signedidx) const
{
    Q_D(const MLBaseModel);
    if (!d->m_cache)
        return nullptr;

    ssize_t count = d->m_cache->queryCount();

    if (count == 0 || signedidx < 0 || signedidx >= count)
        return nullptr;

    unsigned int idx = static_cast<unsigned int>(signedidx);

    d->m_cache->refer(idx);

    const std::unique_ptr<MLItem> *item = d->m_cache->get(idx);

    if (!item)
        /* Not in cache */
        return nullptr;

    /* Return raw pointer */
    return item->get();
}

MLItem *MLBaseModel::itemCache(int signedidx) const
{
    Q_D(const MLBaseModel);
    unsigned int idx = static_cast<unsigned int>(signedidx);

    if (!d->m_cache)
        return nullptr;

    const std::unique_ptr<MLItem> *item = d->m_cache->get(idx);

    if (!item)
        /* Not in cache */
        return nullptr;

    /* Return raw pointer */
    return item->get();
}

MLItem *MLBaseModel::findInCache(const MLItemId& id, int *index) const
{
    Q_D(const MLBaseModel);
    if (!d->m_cache)
        return nullptr;

    const auto item = d->m_cache->find([id](const auto &item)
    {
        return item->getId() == id;
    }, index);

    return item ? item->get() : nullptr;
}

void MLBaseModel::updateItemInCache(const MLItemId&)
{
    // MEDIA_UPDATED does not identify changed fields. Unseen positions in
    // a partial selection cannot safely be reused after sorting/filtering.
    ++m_playbackRowsRevision;
    Q_D(MLBaseModel);
    // Imports can report a metadata update immediately after an addition.
    // The pending full reload will also pick up the updated item.
    if (d->m_additions.isActive())
        return;

    // we can't safely update the item in the cache because our view may have a filter
    // and the update may cause the item filtered state to change requiring it to enter/leave
    // the cache
    emit resetRequested();
    return;
}

void MLBaseModel::deleteItemInCache(const MLItemId& mlid)
{
    ++m_playbackRowsRevision;
    Q_D(MLBaseModel);
    if (!d->m_cache)
    {
        emit resetRequested();
        return;
    }
    d->m_cache->deleteItem([mlid](const MLListCache::ItemType& item){
        return item->getId() == mlid;
    });
}


void MLBaseModel::insertItemInCache(std::unique_ptr<MLItem> mlItem, int position)
{
    Q_D(MLBaseModel);
    if (!d->m_cache)
    {
        emit resetRequested();
        return;
    }
    d->m_cache->insertItem(std::move(mlItem), position);
}

void MLBaseModel::insertItemListInCache(std::vector<std::unique_ptr<MLItem>>&& items, int position)
{
    Q_D(MLBaseModel);
    if (!d->m_cache)
    {
        emit resetRequested();
        return;
    }
    d->m_cache->insertItemList(items.begin(), items.end(), position);
}

void MLBaseModel::moveRangeInCache(int first, int last, int to)
{
    Q_D(MLBaseModel);
    if (!d->m_cache)
    {
        emit resetRequested();
        return;
    }
    d->m_cache->moveRange(first, last, to);
}

void MLBaseModel::deleteRangeInCache(int first, int last)
{
    Q_D(MLBaseModel);
    if (!d->m_cache)
    {
        emit resetRequested();
        return;
    }
    d->m_cache->deleteRange(first, last);
}

//-------------------------------------------------------------------------------------------------

MLListCacheLoader::MLListCacheLoader(MediaLib* medialib, std::shared_ptr<MLListCacheLoader::MLOp> op, QObject* parent)
    : QObject(parent)
    , m_medialib(medialib)
    , m_op(op)
{
}

void MLListCacheLoader::cancelTask(size_t taskId)
{
    m_medialib->cancelMLTask(this, taskId);
}

size_t MLListCacheLoader::countTask(std::function<void(size_t taskId, size_t count)> cb)
{
    struct Ctx {
        size_t count;
    };

    return m_medialib->runOnMLThread<Ctx>(this,
        //ML thread
        [op = m_op]
        (vlc_medialibrary_t* ml, Ctx& ctx) {
            auto query = op->getQueryParams();
            ctx.count = op->count(ml, &query);
        },
        //UI thread
        [cb](quint64 taskId, Ctx& ctx)
        {
            cb(taskId,  ctx.count);
        });
}

size_t MLListCacheLoader::loadTask(size_t offset, size_t limit,
    std::function<void (size_t, std::vector<ItemType>&)> cb)
{
    struct Ctx {
        std::vector<MLListCacheLoader::ItemType> list;
    };

    return m_medialib->runOnMLThread<Ctx>(this,
        //ML thread
        [op = m_op, offset, limit]
        (vlc_medialibrary_t* ml, Ctx& ctx)
        {
            auto query = op->getQueryParams(offset, limit);
            ctx.list = op->load(ml, &query);
        },
        //UI thread
        [cb](quint64 taskId, Ctx& ctx)
        {
            cb(taskId, ctx.list);
        });
}

size_t MLListCacheLoader::countAndLoadTask(size_t offset, size_t limit,
    std::function<void (size_t, size_t, std::vector<ItemType>&)> cb)
{
    struct Ctx {
        size_t maximumCount;
        std::vector<ItemType> list;
    };

    return m_medialib->runOnMLThread<Ctx>(this,
        //ML thread
        [offset, limit, op = m_op]
        (vlc_medialibrary_t* ml, Ctx& ctx) {
            auto query = op->getQueryParams(offset, limit);
            ctx.list = op->load(ml, &query);
            ctx.maximumCount = op->count(ml, &query);
        },
        //UI thread
        [cb](quint64 taskId, Ctx& ctx) {
            cb(taskId,  ctx.maximumCount, ctx.list);
        });
}

quint64 MLListCacheLoader::loadItemsTask(size_t offset, const QVector<int> &indexes, MLBaseModel::ItemCallback cb,
                                        const QObject *taskOwner)
{
    struct Ctx
    {
        std::vector<std::unique_ptr<MLItem>> items;
    };

    return m_medialib->runOnMLThread<Ctx>(taskOwner ? taskOwner : this,
        //ML thread
        [offset, op = m_op, indexes](vlc_medialibrary_t* ml, Ctx& ctx)
        {
            if (indexes.isEmpty())
                return;

            ctx.items.resize(indexes.size());

            // negative indexes cannot be loaded, their items stay null
            QVector<int> sortedIndexes;
            for (const int index : indexes)
            {
                if (index >= 0)
                    sortedIndexes.push_back(index);
            }
            if (sortedIndexes.isEmpty())
                return;
            std::sort(sortedIndexes.begin(), sortedIndexes.end());

            struct Range
            {
                int low, high; // [low, high] (all inclusive)
            };

            QVector<Range> ranges;
            ranges.push_back(Range {sortedIndexes[0], sortedIndexes[0]});
            const int MAX_DIFFERENCE = 4;
            for (const auto index : sortedIndexes)
            {
                if ((index - ranges.back().high) < MAX_DIFFERENCE)
                    ranges.back().high = index;
                else
                    ranges.push_back(Range {index, index});
            }

            vlc_ml_query_params_t queryParam = op->getQueryParams();
            for (const auto range : ranges)
            {
                queryParam.i_offset = offset + range.low;
                queryParam.i_nbResults = range.high - range.low + 1;
                auto data = op->load(ml, &queryParam);
                for (int i = 0; i < indexes.size(); ++i)
                {
                    const auto targetIndex = indexes[i];
                    // the list may have shrunk since the request was made
                    if (targetIndex >= range.low && targetIndex <= range.high
                        && static_cast<size_t>(targetIndex - range.low) < data.size())
                    {
                        ctx.items[i] = std::move(data[targetIndex - range.low]);
                    }
                }
            }
        },
        // UI thread
        [cb](quint64 id, Ctx &ctx) {
            cb(id, ctx.items);
        });
}


size_t MLListCacheLoader::loadItemByIdTask(MLItemId itemId, std::function<void (size_t, ItemType&&)> cb) const
{
    struct Ctx {
        ItemType item;
    };
    return m_medialib->runOnMLThread<Ctx>(this,
        //ML thread
        [itemId, op = m_op](vlc_medialibrary_t* ml, Ctx& ctx) {
            ctx.item = op->loadItemById(ml, itemId);
        },
        //UI thread
        [cb](qint64 taskId, Ctx& ctx) {
            // also when nothing was found: the caller's promise is rejected
            // then, not left waiting for ever
            cb(taskId, std::move(ctx.item));
        });
}

MLListCacheLoader::MLOp::MLOp(MLItemId parentId, QString searchPattern, vlc_ml_sorting_criteria_t sort, bool sort_desc, bool fav_only)
    : m_parent(parentId)
    , m_searchPattern(searchPattern.toUtf8())
    , m_sort(sort)
    , m_sortDesc(sort_desc)
    , m_favoriteOnly(fav_only)
{
}

vlc_ml_query_params_t MLListCacheLoader::MLOp::getQueryParams(size_t offset, size_t limit) const
{
    vlc_ml_query_params_t params = vlc_ml_query_params_create();
    if (!m_searchPattern.isNull())
        params.psz_pattern = m_searchPattern.constData();
    params.i_nbResults = limit;
    params.i_offset = offset;
    params.i_sort = m_sort;
    params.b_desc = m_sortDesc;
    params.b_favorite_only = m_favoriteOnly;
    return params;
}
