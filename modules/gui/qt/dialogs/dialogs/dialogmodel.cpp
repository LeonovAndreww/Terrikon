/*****************************************************************************
 * Copyright (C) 2021 VLC authors and VideoLAN
 *
 * Authors: Benjamin Arnaud <bunjee@omega.gg>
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

#include "dialogmodel.hpp"

// VLC includes
#include <vlc_dialog.h>
#include "qt.hpp"
#include <QThread>
#include <algorithm>

#include <QGuiApplication>

//=================================================================================================
// DialogErrorModel
//=================================================================================================

DialogErrorModel::DialogErrorModel(qt_intf_t * intf, QObject * parent)
    : QAbstractListModel(parent)
    , m_intf(intf)
{
    vlc_dialog_provider_set_error_callback(intf, &DialogErrorModel::onError, this);
}

DialogErrorModel::~DialogErrorModel()
{
    vlc_dialog_provider_set_error_callback(m_intf, nullptr, nullptr);

    assert(qGuiApp);
    qGuiApp->setBadgeNumber(0);
}

//-------------------------------------------------------------------------------------------------
// QAbstractItemModel implementation
//-------------------------------------------------------------------------------------------------

QVariant DialogErrorModel::data(const QModelIndex & index, int role) const /* override */
{
    int row = index.row();

    if (row < 0 || row >= m_data.count())
        return QVariant();

    switch (role)
    {
        case DIALOG_TITLE:
            return QVariant::fromValue(m_data.at(row).title);
        case DIALOG_TEXT:
            return QVariant::fromValue(m_data.at(row).text);
        default:
            return QVariant();
    }
}

int DialogErrorModel::rowCount(const QModelIndex &) const /* override */
{
    return count();
}

//-------------------------------------------------------------------------------------------------
// QAbstractItemModel reimplementation
//-------------------------------------------------------------------------------------------------

QHash<int, QByteArray> DialogErrorModel::roleNames() const /* override */
{
    return
    {
        { DialogErrorModel::DIALOG_TITLE, QByteArrayLiteral("title") },
        { DialogErrorModel::DIALOG_TEXT,  QByteArrayLiteral("text")  }
    };
}

//-------------------------------------------------------------------------------------------------
// Private functions
//-------------------------------------------------------------------------------------------------

void DialogErrorModel::onError(void * p_data,
                               const char * psz_title, const char * psz_text)
{
    auto model = static_cast<DialogErrorModel *>(p_data);

    DialogErrorModel::DialogError error { psz_title, psz_text };

    QMetaObject::invokeMethod(model, [model, error = std::move(error)]()
    {
        model->pushError(error);
    });
}

void DialogErrorModel::pushError(const QString & title, const QString& message)
{
    DialogError error;
    error.title = title;
    error.text = message;
    pushError(error);
}

void DialogErrorModel::pushError(const DialogError & error)
{
    int row = m_data.count();

    beginInsertRows(QModelIndex(), row, row);

    m_data.append(error);

    endInsertRows();

    if (lastNotificationText == error.title)
        repeatedNotificationCount += 1;
    else{
        lastNotificationText = error.title;
        repeatedNotificationCount = 1;
    }

    assert(qGuiApp);

#if QT_VERSION >= QT_VERSION_CHECK(6, 13, 0)
    const qint64 badgeNumber = qGuiApp->badgeNumber() + 1;
#else
    const int badgeNumber = qGuiApp->property("badgeNumber").toInt() + 1;
    qGuiApp->setProperty("badgeNumber", badgeNumber);
#endif

    qGuiApp->setBadgeNumber(badgeNumber);

    emit repeatedMessageCountChanged();
    emit countChanged();
}

//-------------------------------------------------------------------------------------------------
// Properties
//-------------------------------------------------------------------------------------------------

int DialogErrorModel::count() const
{
    return m_data.count();
}

QString DialogErrorModel::notificationText() const
{
    return lastNotificationText;
}

QString DialogErrorModel::notificationMessage() const
{
    return m_data.isEmpty() ? QString() : m_data.constLast().text;
}

int DialogErrorModel::repeatedMessageCount() const
{
    return repeatedNotificationCount;
}

void DialogErrorModel::resetRepeatedMessageCount()
{
   if (repeatedNotificationCount != 0)
   {
       repeatedNotificationCount = 0;
       emit repeatedMessageCountChanged();
   }

   // Errors are dismissed, or error dialog is opened.
   assert(qGuiApp);
   qGuiApp->setBadgeNumber(0);
#if QT_VERSION < QT_VERSION_CHECK(6, 13, 0)
   qGuiApp->setProperty("badgeNumber", 0);
#endif
}

//=================================================================================================
// DialogModel
//=================================================================================================

using namespace Qt::StringLiterals;

VLCDialogModel::VLCDialogModel(vlc_object_t *intf, QObject *parent)
    : QObject(parent)
    , m_intf(intf)
{
    const vlc_dialog_cbs cbs = {
        [](void *data, vlc_dialog_id *id, const char *title, const char *text,
           const char *defaultUser, bool askStore) {
            static_cast<VLCDialogModel *>(data)->enqueue(id, Login, {
                {u"title"_s, QString::fromUtf8(title)}, {u"text"_s, QString::fromUtf8(text)},
                {u"defaultUser"_s, QString::fromUtf8(defaultUser)}, {u"askStore"_s, askStore},
            });
        },
        [](void *data, vlc_dialog_id *id, const char *title, const char *text,
           vlc_dialog_question_type type, const char *cancel, const char *action1, const char *action2) {
            static_cast<VLCDialogModel *>(data)->enqueue(id, Question, {
                {u"title"_s, QString::fromUtf8(title)}, {u"text"_s, QString::fromUtf8(text)},
                {u"type"_s, int(type)}, {u"cancel"_s, QString::fromUtf8(cancel)},
                {u"action1"_s, QString::fromUtf8(action1)}, {u"action2"_s, QString::fromUtf8(action2)},
            });
        },
        [](void *data, vlc_dialog_id *id, const char *title, const char *text,
           bool indeterminate, float position, const char *cancel) {
            static_cast<VLCDialogModel *>(data)->enqueue(id, Progress, {
                {u"title"_s, QString::fromUtf8(title)}, {u"text"_s, QString::fromUtf8(text)},
                {u"indeterminate"_s, indeterminate}, {u"position"_s, position},
                {u"cancel"_s, QString::fromUtf8(cancel)},
            });
        },
        [](void *data, vlc_dialog_id *id) {
            static_cast<VLCDialogModel *>(data)->cancel(id);
        },
        [](void *data, vlc_dialog_id *id, float position, const char *text) {
            static_cast<VLCDialogModel *>(data)->updateProgress(id, position, QString::fromUtf8(text));
        },
    };
    vlc_dialog_provider_set_callbacks(m_intf, &cbs, this);
}

VLCDialogModel::~VLCDialogModel()
{
    shutdown();
}

void VLCDialogModel::shutdown()
{
    if (m_stopped)
        return;
    m_stopped = true;

    // The core holds its provider lock across callbacks, including cancellation.
    // Unregister without holding m_lock, then no new replies can be registered.
    vlc_dialog_provider_set_callbacks(m_intf, nullptr, nullptr);
    for (auto pending = m_replies.cbegin(); pending != m_replies.cend(); ++pending)
        vlc_dialog_id_dismiss(pending.key());
    m_replies.clear();
    m_queue.clear();
}

void VLCDialogModel::enqueue(vlc_dialog_id *id, Kind kind, QVariantMap fields)
{
    // Core waits synchronously for these two replies. If called on the Qt
    // thread there is no event loop that can show a dialog or handle an answer.
    if (kind != Progress && QThread::currentThread() == thread())
    {
        vlc_dialog_id_dismiss(id);
        return;
    }

    quint64 serial;
    {
        QMutexLocker lock(&m_lock);
        serial = ++m_serial;
        m_replies.insert(id, {serial, false});
    }
    fields.insert(u"token"_s, QString::number(serial));
    fields.insert(u"kind"_s, int(kind));
    QMetaObject::invokeMethod(this, [this, id, serial, kind, fields = std::move(fields)] {
        {
            QMutexLocker lock(&m_lock);
            const auto reply = m_replies.value(id);
            if (reply.serial != serial || reply.cancelled)
                return;
        }

        // A progress producer can need a question/login to finish. Suspend
        // progress while waiting for a reply; keep FIFO order within each group.
        auto where = m_queue.end();
        if (kind != Progress)
            where = std::find_if(m_queue.begin(), where, [](const Request &request) {
                return request.kind == Progress;
            });
        const bool becomesCurrent = where == m_queue.begin();
        m_queue.insert(where, {id, serial, kind, fields});
        if (becomesCurrent)
            emit currentChanged();
    }, Qt::QueuedConnection);
}

void VLCDialogModel::updateProgress(vlc_dialog_id *id, float position, QString text)
{
    quint64 serial;
    {
        QMutexLocker lock(&m_lock);
        const auto reply = m_replies.value(id);
        if (!reply.serial || reply.cancelled)
            return;
        serial = reply.serial;
    }
    QMetaObject::invokeMethod(this, [this, serial, position, text = std::move(text)] {
        for (auto it = m_queue.begin(); it != m_queue.end(); ++it)
        {
            if (it->serial != serial)
                continue;
            it->fields.insert(u"position"_s, position);
            it->fields.insert(u"text"_s, text);
            if (it == m_queue.begin())
                emit currentChanged();
            break;
        }
    }, Qt::QueuedConnection);
}

void VLCDialogModel::cancel(vlc_dialog_id *id)
{
    quint64 serial;
    {
        QMutexLocker lock(&m_lock);
        auto reply = m_replies.find(id);
        if (reply == m_replies.end())
            return; // The UI already took responsibility for the final reply.
        reply->cancelled = true;
        serial = reply->serial;
    }
    QMetaObject::invokeMethod(this, [this, id, serial] {
        bool cancelled;
        if (auto *reply = takeReply(id, serial, cancelled))
            vlc_dialog_id_dismiss(reply);
        remove(serial);
    }, Qt::QueuedConnection);
}

vlc_dialog_id *VLCDialogModel::takeReply(vlc_dialog_id *id, quint64 serial, bool &cancelled)
{
    QMutexLocker lock(&m_lock);
    const auto reply = m_replies.find(id);
    if (reply == m_replies.end() || reply->serial != serial)
        return nullptr;
    cancelled = reply->cancelled;
    m_replies.erase(reply);
    return id;
}

void VLCDialogModel::remove(quint64 serial)
{
    const auto it = std::find_if(m_queue.begin(), m_queue.end(), [serial](const Request &request) {
        return request.serial == serial;
    });
    if (it == m_queue.end())
        return;
    const bool wasCurrent = it == m_queue.begin();
    m_queue.erase(it);
    if (wasCurrent)
        emit currentChanged();
}

QVariantMap VLCDialogModel::current() const
{
    return m_queue.isEmpty() ? QVariantMap{} : m_queue.constFirst().fields;
}

void VLCDialogModel::finish(const QString &token, int action, const QString &user,
                            const QString &password, bool store)
{
    if (m_queue.isEmpty())
        return;
    const auto &request = m_queue.constFirst();
    if (request.fields.value(u"token"_s).toString() != token)
        return;

    const auto serial = request.serial;
    bool cancelled;
    if (auto *id = takeReply(request.id, serial, cancelled))
    {
        if (!cancelled && action == -1 && request.kind == Login)
            vlc_dialog_id_post_login(id, qtu(user), qtu(password),
                                     store && request.fields.value(u"askStore"_s).toBool());
        else if (!cancelled && (action == 1 || action == 2) && request.kind == Question)
            vlc_dialog_id_post_action(id, action);
        else
            vlc_dialog_id_dismiss(id);
    }
    remove(serial);
}

void VLCDialogModel::replyLogin(const QString &token, const QString &user,
                                const QString &password, bool store)
{
    finish(token, -1, user, password, store);
}

void VLCDialogModel::replyQuestion(const QString &token, int action)
{
    finish(token, action == 1 || action == 2 ? action : 0);
}

void VLCDialogModel::dismiss(const QString &token)
{
    finish(token, 0);
}
