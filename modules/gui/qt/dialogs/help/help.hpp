/*****************************************************************************
 * help.hpp : Help and About dialogs
 ****************************************************************************
 * Copyright (C) 2007 the VideoLAN team
 *
 * Authors: Jean-Baptiste Kempf <jb (at) videolan.org>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifndef QVLC_HELP_DIALOG_H_
#define QVLC_HELP_DIALOG_H_ 1

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "qt.hpp"

#include "widgets/native/qvlcframe.hpp"
#include "util/singleton.hpp"

#include <QQmlEngine>

/* Auto-generated from .ui files */
#include "ui_about.h"
#include "ui_update.h"

class QEvent;

class HelpDialog : public QVLCFrame
{
    Q_OBJECT
public:
    HelpDialog( qt_intf_t * );
    virtual ~HelpDialog();

public slots:
    void close() override { toggleVisible(); }
};

class AboutDialog : public QVLCDialog
{
    Q_OBJECT
public:
    AboutDialog( qt_intf_t * );

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void showEvent ( QShowEvent * ) override;

private:
    bool b_advanced;
    Ui::aboutWidget ui;

private slots:
    void showLicense();
    void showAuthors();
    void showCredit();
};

#if defined(UPDATE_CHECK)

/* Terrikon's own updates: the latest release of LeonovAndreww/Terrikon on
 * GitHub, its installer fetched and checked against the SHA256SUMS.txt
 * published with it, then run silently over this installation. */
namespace terrikon { class UpdateInstallerGuard; }
class UpdateModelPrivate;
class UpdateModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    enum Status {
        Unchecked,
        Checking,
        UpToDate,
        NeedUpdate,
        CheckFailed,
        Downloading,
        Installing
    };
    Q_ENUM(Status)

    Q_PROPERTY(Status updateStatus READ updateStatus RESET resetStatus NOTIFY updateStatusChanged FINAL)
    Q_PROPERTY(Status updateStatusOnAcknowledgment READ updateStatusOnAcknowledgment WRITE setUpdateStatusOnAcknowledgment NOTIFY updateStatusOnAcknowledgmentChanged FINAL)
    /* Version of the release found, as "4.0.0-terrikon.3" */
    Q_PROPERTY(QString version READ getVersion NOTIFY updateStatusChanged FINAL)
    /* Version of this build, "" for a build that is not a release */
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT FINAL)
    Q_PROPERTY(QString description READ getDescription NOTIFY updateStatusChanged FINAL)
    Q_PROPERTY(QString url READ getUrl NOTIFY updateStatusChanged FINAL)
    /* Why the last check or download failed, for the user */
    Q_PROPERTY(QString error READ getError NOTIFY updateStatusChanged FINAL)
    /* A verified installer matching the current installed Windows package. */
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY updateStatusChanged FINAL)
    Q_PROPERTY(bool canDownload READ canDownload NOTIFY updateStatusChanged FINAL)
    Q_PROPERTY(double progress READ getProgress NOTIFY progressChanged FINAL)
    Q_PROPERTY(bool explicitCheck READ explicitCheck WRITE _setExplicitCheck RESET resetExplicitCheck NOTIFY explicitCheckChanged FINAL)

public:
    explicit UpdateModel(qt_intf_t * p_intf);
    ~UpdateModel();
    void beginShutdown();

    /* Release number of this build (N of 4.0.0-terrikon.N), 0 if none */
    static int currentRelease();
    /* N of a tag "v4.0.0-terrikon.N", 0 if it is not one */
    static int releaseOfTag(const QString &tag);
    /* Hash (lowercase hex) of "name" in a SHA256SUMS.txt, "" if absent */
    static QByteArray sumOf(const QByteArray &sums, const QString &name);

    static UpdateModel* create(QQmlEngine*, QJSEngine*);

    Q_INVOKABLE void checkUpdate(bool explicitCheck = false);

    /* Installs an exact verified update, or opens release notes on non-Windows. */
    Q_INVOKABLE bool download();
    Q_INVOKABLE void cancelDownload();

    Q_INVOKABLE void resetStatus();

    Status updateStatus() const;
    QString getVersion() const;
    QString currentVersion() const;
    QString getDescription() const;
    QString getUrl() const;
    QString getError() const;
    bool canInstall() const;
    bool canDownload() const;
    double getProgress() const;
    bool explicitCheck() const;
    void resetExplicitCheck();
    Status updateStatusOnAcknowledgment() const;
    void setUpdateStatusOnAcknowledgment(Status status);

signals:
    void updateStatusChanged();
    void progressChanged();
    void explicitCheckChanged();
    void updateStatusOnAcknowledgmentChanged(UpdateModel::Status);

private:
    void _setExplicitCheck(bool) const
    {
        // This method is added as a workaround for QML engine bug
        // where the property can't be reset, if it does not have
        // WRITE method. Do not use it.
        assert(false);
    }
    void setStatus(Status status, const QString &error = {});
    void install(const terrikon::UpdateInstallerGuard &installer);

    Q_DECLARE_PRIVATE(UpdateModel)
    QScopedPointer<UpdateModelPrivate> d_ptr;
};

class UpdateDialog : public QVLCFrame
{
    Q_OBJECT
public:
    UpdateDialog( qt_intf_t * );
    virtual ~UpdateDialog();

    bool event(QEvent *event) override;

private:
    Ui::updateWidget ui;
    UpdateModel* m_model = nullptr;

private slots:
    void checkOrDownload();
    void updateUI();
    void close() override { toggleVisible(); }
};
#endif

#endif
