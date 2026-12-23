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

#ifndef DIALOGMODEL_HPP
#define DIALOGMODEL_HPP

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

// VLC includes
#include <vlc_common.h>
#include <vlc_dialog.h>

// Qt includes
#include <QAbstractListModel>
#include <QQmlEngine>
#include <QMutex>
#include <QHash>
#include <QVariantMap>

#include "qt.hpp"
#include "util/singleton.hpp"


class DialogErrorModel : public QAbstractListModel, public QMLSingleton<DialogErrorModel>
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)
    Q_PROPERTY(QString notificationText READ notificationText NOTIFY countChanged FINAL)
    Q_PROPERTY(QString notificationMessage READ notificationMessage NOTIFY countChanged FINAL)
    Q_PROPERTY(int repeatedMessageCount READ repeatedMessageCount NOTIFY repeatedMessageCountChanged FINAL)

public: // Enums
    enum DialogRoles
    {
        DIALOG_TITLE = Qt::UserRole + 1,
        DIALOG_TEXT
    };
    Q_ENUM(DialogRoles)

private:
    struct DialogError
    {
        QString title;
        QString text;
    };
    QString lastNotificationText;
    int repeatedNotificationCount = 0;

private:
    explicit DialogErrorModel(qt_intf_t* intf, QObject * parent = nullptr);
    virtual ~DialogErrorModel();
    friend class QMLSingleton<DialogErrorModel>;

public: // QAbstractItemModel implementation
    QVariant data(const QModelIndex & index, int role = Qt::DisplayRole) const override;

    int rowCount(const QModelIndex & parent = QModelIndex()) const override;

public: // QAbstractItemModel reimplementation
    QHash<int, QByteArray> roleNames() const override;

public slots:
    ///manually push an error
    void pushError(const QString & title, const QString& message);

private: // Functions
    void pushError(const DialogError & error);

    static void onError(void * p_data, const char * psz_title, const char * psz_text);

signals:
    void modelChanged();

    void countChanged();
    void repeatedMessageCountChanged();

public: // Properties
    int count() const;
    QString notificationText() const;
    QString notificationMessage() const;
    int repeatedMessageCount() const;
    Q_INVOKABLE void resetRepeatedMessageCount();

private: // Variables
    QList<DialogError> m_data;
    qt_intf_t* m_intf = nullptr;

};

// Own the core callback's reference to each dialog until answered, cancelled
// or shut down. Changing QML views does not change this ownership.
class VLCDialogModel : public QObject, public QMLSingleton<VLCDialogModel>
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QVariantMap current READ current NOTIFY currentChanged FINAL)

public:
    enum Kind { Login, Question, Progress };
    Q_ENUM(Kind)

    QVariantMap current() const;
    Q_INVOKABLE void replyLogin(const QString &token, const QString &user,
                                const QString &password, bool store);
    Q_INVOKABLE void replyQuestion(const QString &token, int action);
    Q_INVOKABLE void dismiss(const QString &token);
    void shutdown();

signals:
    void currentChanged();

private:
    explicit VLCDialogModel(vlc_object_t *intf, QObject *parent = nullptr);
    ~VLCDialogModel();

    void enqueue(vlc_dialog_id *, Kind, QVariantMap);
    void updateProgress(vlc_dialog_id *, float, QString);
    void cancel(vlc_dialog_id *);
    vlc_dialog_id *takeReply(vlc_dialog_id *, quint64 serial, bool &cancelled);
    void remove(quint64 serial);
    void finish(const QString &token, int action, const QString &user = {},
                const QString &password = {}, bool store = false);

    struct Reply {
        quint64 serial = 0;
        bool cancelled = false;
    };
    struct Request {
        vlc_dialog_id *id;
        quint64 serial;
        Kind kind;
        QVariantMap fields;
    };
    vlc_object_t *m_intf;
    QMutex m_lock;
    // Modified by callbacks and the Qt thread; no QML object is accessed here.
    QHash<vlc_dialog_id *, Reply> m_replies;
    quint64 m_serial = 0;
    // Presentation queue, accessed only from the Qt thread.
    QList<Request> m_queue;
    bool m_stopped = false;

    friend class QMLSingleton<VLCDialogModel>;
};

#endif // DIALOGMODEL_HPP
