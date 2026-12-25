/*****************************************************************************
 * main_interface.cpp : Main interface
 ****************************************************************************
 * Copyright (C) 2006-2011 VideoLAN and AUTHORS
 *
 * Authors: Clément Stenac <zorglub@videolan.org>
 *          Jean-Baptiste Kempf <jb@videolan.org>
 *          Ilkka Ollakka <ileoo@videolan.org>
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
 * along with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "qt.hpp"

#include <vlc_configuration.h>

#include <algorithm>

#include <QQmlEngine>
#include <QJSEngine>

#include "mainctx.hpp"
#include "terrikon/video_preview.hpp"
#include "terrikon/player_aids.hpp"
#include "terrikon/setup_choices.hpp"
#include "mainctx_submodels.hpp"
#include "medialibrary/mlhelper.hpp"

#include "compositor.hpp"
#include "util/renderer_manager.hpp"
#include "util/csdbuttonmodel.hpp"

#include "util/vlchotkeyconverter.hpp"
#include "util/qt_dirs.hpp"                     // toNativeSeparators

#include "util/color_scheme_model.hpp"
#include "style/surface_style_registry.hpp"
#include "util/model_recovery_agent.hpp"

#include "widgets/native/interface_widgets.hpp"     // bgWidget, videoWidget

#include "playlist/playlist_controller.hpp"
#include "player/player_controller.hpp"

#include "dialogs/dialogs_provider.hpp"
#include "dialogs/systray/systray.hpp"

#include "videosurface.hpp"

#include "menus/menus.hpp"                            // Menu creation

#include "dialogs/toolbar/controlbar_profile_model.hpp"
#include "dialogs/help/help.hpp"

#include <QKeyEvent>

#include <QUrl>
#include <QDate>
#include <QMimeData>
#include <QClipboard>
#include <QInputDialog>

#include <QQmlProperty>

#include <QWindow>
#include <QPointer>
#include <QRunnable>
#include <QQuickRenderControl>
#include <QScreen>

#include <QOperatingSystemVersion>
#ifdef _WIN32
# include <windows.h>
#endif

#include <QStyleHints>
#include <QDir>

#ifdef _WIN32
#include <QFileInfo>
#endif

#include <vlc_interface.h>
#include <vlc_preparser.h>

#define VLC_REFERENCE_SCALE_FACTOR 96.

using  namespace vlc::playlist;

// #define DEBUG_INTF

/* Callback prototypes */
static int PopupMenuCB( vlc_object_t *p_this, const char *psz_variable,
                        vlc_value_t old_val, vlc_value_t new_val, void *param );
static int IntfShowCB( vlc_object_t *p_this, const char *psz_variable,
                       vlc_value_t old_val, vlc_value_t new_val, void *param );
static int IntfBossCB( vlc_object_t *p_this, const char *psz_variable,
                       vlc_value_t old_val, vlc_value_t new_val, void *param );
static int IntfRaiseMainCB( vlc_object_t *p_this, const char *psz_variable,
                           vlc_value_t old_val, vlc_value_t new_val,
                           void *param );

const QEvent::Type MainCtx::ToolbarsNeedRebuild =
        (QEvent::Type)QEvent::registerEventType();

namespace
{

template <typename T>
T loadVLCOption(vlc_object_t *obj, const char *name);

template <>
int loadVLCOption<int>(vlc_object_t *obj, const char *name)
{
    return var_InheritInteger(obj, name);
}

template <>
float loadVLCOption<float>(vlc_object_t *obj, const char *name)
{
    return var_InheritFloat(obj, name);
}

template <>
bool loadVLCOption<bool>(vlc_object_t *obj, const char *name)
{
    return var_InheritBool(obj, name);
}

}

MainCtx::MainCtx(qt_intf_t *_p_intf)
    : p_intf(_p_intf)
    , m_csdButtonModel {std::make_unique<CSDButtonModel>(this, this)}
{
#ifdef _WIN32
    auto *root = vlc_object_instance(p_intf);
    if (var_Create(root, TERRIKON_COMPAT_VBOX_ACTIVE, VLC_VAR_INTEGER) == VLC_SUCCESS)
    {
        var_AddCallback(root, TERRIKON_COMPAT_VBOX_ACTIVE, compatibilityVoutChanged, this);
        m_compatibilityVoutObserved = true;
        refreshCompatibilityVout();
    }
#endif
    // If `playlist-autostart` is set, and there are initial files
    // we don't bother loading main display just to unload it
    // immediately after. Instead, we directly load the player
    // page:
    if (var_InheritBool(p_intf, "playlist-autostart"))
    {
        // We can not use `vlc_playlist_GetCurrentIndex()`, because
        // playlist starts playing after the interface is added.
        // We also can not use the playlist controller because it
        // is not updated yet.
        vlc_playlist_locker lock(p_intf->p_playlist);

        if (vlc_playlist_Count(p_intf->p_playlist) > 0)
        {
            m_mainInterfaceModes |= MAININTERFACE_MODE_PLAYER;
        }
    }

    /**
     *  Configuration and settings
     *  Pre-building of interface
     **/

    settings = getSettings();

    /* Terrikon: every page saved the former default order, descending, as
     * soon as it was left, not a choice: forgotten once, so that the new
     * default (ascending) shows */
    if (!settings->value(QStringLiteral("Terrikon/sortOrderReset")).toBool())
    {
        settings->remove(QStringLiteral("sortOrder"));
        settings->setValue(QStringLiteral("Terrikon/sortOrderReset"), true);
    }

    m_colorScheme = new ColorSchemeModel(this);

    {
        char *data = config_GetUserDir(VLC_USERDATA_DIR);
        const QString styles = data ? QDir(QString::fromUtf8(data)).filePath(QStringLiteral("player-styles"))
                                    : QString();
        free(data);
        m_surfaceStyles = new SurfaceStyleRegistry(styles, this);
        const auto report = [this] {
            for (const QString &problem : m_surfaceStyles->catalog().errors())
                msg_Warn(p_intf, "player style skipped: %s", qtu(problem));
        };
        report();
        connect(m_surfaceStyles, &SurfaceStyleRegistry::changed, this, [this, report] {
            report();
            emit playerAppearanceChanged();
        });
    }

    connect(m_colorScheme, &ColorSchemeModel::currentChanged, qGuiApp, [colorScheme = m_colorScheme]() {
        QStyleHints *const styleHints = qGuiApp->styleHints();
        if (unlikely(!styleHints))
            return;

        Qt::ColorScheme scheme;
        switch (colorScheme->currentScheme())
        {
        case ColorSchemeModel::ColorScheme::Day:
            scheme = Qt::ColorScheme::Light;
            break;
        case ColorSchemeModel::ColorScheme::Night:
            scheme = Qt::ColorScheme::Dark;
            break;
        case ColorSchemeModel::ColorScheme::System:
        default:
            styleHints->unsetColorScheme();
            return;
        }

        styleHints->setColorScheme(scheme);
    });

    m_sort = new SortCtx(this);
    m_search = new SearchCtx(this);
    m_playqueuePanel = new SidePanelCtx(this);
    m_navigationPanel = new SidePanelCtx(this);

    // getOSInfo();
    QOperatingSystemVersion currentOS = QOperatingSystemVersion::current();
    switch (currentOS.type()) {
    case QOperatingSystemVersion::OSType::Windows:
        m_osName = Windows;
        break;

    default:
        m_osName = Unknown;
        break;
    }
    m_osVersion = (currentOS.majorVersion());

    loadPrefs(false);
    loadFromSettingsImpl(false);

    /* Get the available interfaces */
    m_extraInterfaces = new VLCVarChoiceModel(VLC_OBJECT(p_intf->intf), "intf-add", this);

    vlc_medialibrary_t* ml = vlc_ml_instance_get( p_intf );
    b_hasMedialibrary = (ml != NULL);
    if (b_hasMedialibrary) {
        // Defer LAN discovery until Browse or a confirmed saved network root.
        vlc_ml_defer_network_discovery(ml, true);
        m_medialib = MediaLib::createInstance(p_intf, p_intf->p_mainPlaylistController);
        connect(this, &MainCtx::folderQueuePreferencesReloaded,
                m_medialib, &MediaLib::reloadFolderQueuePreference);
    }

    /* Controlbar Profile Model Creation */
    m_controlbarProfileModel = new ControlbarProfileModel(p_intf->mainSettings, this);

    const QUrl homeUrl = QUrl::fromLocalFile(QVLCUserDir( VLC_HOME_DIR ));
    m_dialogFilepath = getSettings()->value( "filedialog-path", homeUrl ).toUrl();

    QString platformName = QGuiApplication::platformName();

    b_hasWayland = platformName.startsWith(QLatin1String("wayland"), Qt::CaseInsensitive);

    /*********************************
     * Create the Systray Management *
     *********************************/
    //postpone systray initialisation to speedup starting time
    QMetaObject::invokeMethod(this, &MainCtx::initSystray, Qt::QueuedConnection);

    /*************************************************************
     * Connect the input manager to the GUI elements it manages  *
     * Beware initSystray did some connects on input manager too *
     *************************************************************/
    /**
     * Connects on nameChanged()
     * Those connects are different because options can impeach them to trigger.
     **/
    /* Main Interface statusbar */
    /* and title of the Main Interface*/
    connect( THEMIM, &PlayerController::inputChanged, this, &MainCtx::onInputChanged );
    connect( THEMIM, &PlayerController::hasVideoOutputChanged, this, &MainCtx::onVOutChanged );

    /* END CONNECTS ON IM */

    /* VideoWidget connects for asynchronous calls */
    connect( this, &MainCtx::askToQuit, THEDP, &DialogsProvider::quit, Qt::QueuedConnection  );

    /** END of CONNECTS**/


    /************
     * Callbacks
     ************/
    libvlc_int_t* libvlc = vlc_object_instance(p_intf);
    var_AddCallback( libvlc, "intf-toggle-fscontrol", IntfShowCB, p_intf );
    var_AddCallback( libvlc, "intf-boss", IntfBossCB, p_intf );
    var_AddCallback( libvlc, "intf-show", IntfRaiseMainCB, p_intf );

    /* Register callback for the intf-popupmenu variable */
    var_AddCallback( libvlc, "intf-popupmenu", PopupMenuCB, p_intf );

    if( var_InheritBool( p_intf, "qt-privacy-ask") )
    {
        //postpone dialog call, as composition might not be ready yet
        QMetaObject::invokeMethod(this, [](){
            THEDP->firstRunDialog();
        }, Qt::QueuedConnection);
    }
    else if (m_medialib)
    {
        QMetaObject::invokeMethod(m_medialib, &MediaLib::reload, Qt::QueuedConnection);
    }

    const struct vlc_preparser_cfg cfg = []{
        struct vlc_preparser_cfg cfg{};
        cfg.types = VLC_PREPARSER_TYPE_PARSE;
        cfg.max_parser_threads = 1;
        cfg.timeout = 0;
        cfg.external_process = false;
        return cfg;
    }();
    m_network_preparser = vlc_preparser_New(VLC_OBJECT(libvlc), &cfg);

#ifdef UPDATE_CHECK
    /* Checking for Terrikon updates, at most once in qt-updates-days
     * days; a build that is not a release has nothing to compare (unless
     * pointed at a test server) */
    if( var_InheritBool( p_intf, "qt-updates-notif" ) &&
        !var_InheritBool( p_intf, "qt-privacy-ask" ) &&
        ( UpdateModel::currentRelease() > 0 || qEnvironmentVariableIsSet( "TERRIKON_UPDATE_URL" ) ) )
    {
        // Do not contact the update service until a prior launch has
        // actually presented the opt-out. Explicit Help > Check for
        // Updates is unaffected.
        // The Windows setup may have asked already.
        if (!terrikon::setupUpdateCheck()
            && !getSettings()->value(QStringLiteral("Updates/AutomaticNoticeShown"), false).toBool())
            m_automaticUpdateNotice = true;
        else
        {
            int interval = var_InheritInteger( p_intf, "qt-updates-days" );
            const QDate last = getSettings()->value( "updatedate" ).toDate();
            if( !last.isValid() || QDate::currentDate() >= last.addDays( interval ) )
            {
                /* check for update at startup; the day counts only once GitHub
                 * answered, so a check lost to a dead network or to a crash of
                 * the player is made again at the next start */
                UpdateModel *updateModel = getUpdateModel();
                connect( updateModel, &UpdateModel::updateStatusChanged, this, [this, updateModel]() {
                    const UpdateModel::Status status = updateModel->updateStatus();
                    if( status == UpdateModel::UpToDate || status == UpdateModel::NeedUpdate )
                        getSettings()->setValue( "updatedate", QDate::currentDate() );
                } );
                updateModel->checkUpdate();
            }
        }
    }
#endif

    m_threadRunner = new ThreadRunner();

    try {
        m_playlistRecoveryAgent = std::make_unique<ModelRecoveryAgent>(settings,
                                                                       QStringLiteral("Playlist"),
                                                                       p_intf->p_mainPlaylistController, p_intf);
        QMetaObject::invokeMethod(this, [this]() {
            m_playlistRecoveryAgent->prompt(p_intf);
        }, Qt::QueuedConnection);
    } catch (...) { }

    m_initialEffectiveMainInterfaceMode = getEffectiveMainInterfaceMode();
}

void MainCtx::setWaveformStyle(const QString &style)
{
    if (style == waveformStyle())
        return;
    config_PutPsz("qt-waveform-style", qtu(style));
    /* Kept for the next start too */
    config_SaveConfigFile(p_intf);
    emit waveformStyleChanged();
}

void MainCtx::setSeekThumbnails(bool on)
{
    if (on == seekThumbnails())
        return;
    config_PutInt("qt-seek-thumbnails", on);
    config_SaveConfigFile(p_intf);
    emit seekThumbnailsChanged();
}

void MainCtx::setWindowTransparentUnfocused(bool on)
{
    config_PutInt("qt-window-transparent-unfocused", on);
    emit windowTransparentUnfocusedChanged();
}

void MainCtx::setWindowContentTransparency(double transparency)
{
    config_PutFloat("qt-window-content-transparency", transparency);
    emit windowContentTransparencyChanged();
}

void MainCtx::setWindowBlur(int blur)
{
    config_PutInt("qt-window-blur", blur);
    emit windowBlurChanged();
}

void MainCtx::setWindowBlurType(int type)
{
    config_PutInt("qt-window-blur-type", type);
    emit windowBlurChanged();
}

void MainCtx::setWindowTransparency(double transparency)
{
    config_PutFloat("qt-window-transparency", transparency);
    emit windowTransparencyChanged();
}

void MainCtx::setWindowLookPreview(std::optional<WindowLook> look)
{
    const WindowLook old {windowTransparency(), windowContentTransparency(), windowBlurType(),
                          windowBlur(), windowTransparentUnfocused()};
    m_windowLookPreview = std::move(look);
    if (old.transparency != windowTransparency())
        emit windowTransparencyChanged();
    if (old.contentTransparency != windowContentTransparency())
        emit windowContentTransparencyChanged();
    if (old.blurType != windowBlurType() || old.blur != windowBlur())
        emit windowBlurChanged();
    if (old.transparentUnfocused != windowTransparentUnfocused())
        emit windowTransparentUnfocusedChanged();
}

void MainCtx::setOverlayOpacity(double opacity)
{
    config_PutFloat("qt-overlay-opacity", opacity);
    emit overlayOpacityChanged();
}

void MainCtx::setPanelOpacity(double opacity)
{
    config_PutFloat("qt-panel-opacity", opacity);
    emit panelOpacityChanged();
}

bool MainCtx::glassEffects() const
{
    const auto &appearance = playerAppearance();
    return appearance.blur && !appearance.reduceTransparency && appearance.transparency > 0
        && appearance.preset != QLatin1String("mono");
}

QString MainCtx::normalizeAccentColor(const QString &value)
{
    const auto option = value.trimmed().toLower();
    if (option == QLatin1String("mono") || option == QLatin1String("default") || option == QLatin1String("system"))
        return option;
    const QColor color = QColor::fromString(option);
    return color.isValid() && color.alpha() == 255 ? color.name() : QStringLiteral("mono");
}

QString MainCtx::playerSurfacePreset() const
{
    return m_surfaceStyles->catalog().effective(playerAppearance().preset).id;
}

QVariantMap MainCtx::playerSurfaceStyle() const
{
    return m_surfaceStyles->catalog().effective(playerAppearance().preset).toVariant();
}

void MainCtx::setPlayerAppearancePreview(std::optional<PlayerAppearance> appearance)
{
    const auto previous = playerAppearance();
    m_playerAppearancePreview = std::move(appearance);
    if (previous.accent != accentColor())
        emit accentColorChanged();
    if (!(previous == playerAppearance()))
        emit playerAppearanceChanged();
}

void MainCtx::saveConfig()
{
    config_SaveConfigFile(p_intf);
}

MainCtx::~MainCtx()
{
    emit aboutToTearDown();

    /* Save states */

    m_threadRunner->destroy();

    if ( !p_intf->preferencesResetPending)
    {
        settings->beginGroup("MainWindow");
        settings->setValue( "ShowRemainingTime", m_showRemainingTime );
        settings->setValue( "PointingCursor", m_pointingCursor );
        settings->setValue( "interface-scale", QString::number( m_intfUserScaleFactor ) );

        /* Save playlist state */
        settings->setValue( "playqueue-panel-docked", m_playqueuePanel->m_docked );
        settings->setValue( "playqueue-panel-visible", m_playqueuePanel->m_visible );
        settings->setValue( "playqueue-panel-width", QString::number( m_playqueuePanel->m_width ) );

        settings->setValue( "navigation-panel-visible", m_navigationPanel->m_visible );
        settings->setValue( "navigation-panel-width", QString::number( m_navigationPanel->m_width ) );

        settings->setValue( "player-playlist-width", QString::number( m_playerPlaylistWidth ) );
        settings->setValue( "artist-albums-width", QString::number( m_artistAlbumsWidth ) );

        settings->setValue( "grid-view", m_gridView );
        /* Terrikon: its own key, so that videos are grouped by folder by
         * default even where VLC saved "no grouping" */
        settings->setValue( "video-grouping", m_grouping );

        settings->setValue( "color-scheme-index", m_colorScheme->currentIndex() );

        settings->setValue( "album-sections", m_albumSections );

        settings->setValue( "lyrics-mode", m_lyricsMode );

        /* Save the stackCentralW sizes */
        settings->endGroup();
    }
    else
    {
        settings->remove("MainWindow");
    }

    if( !p_intf->preferencesResetPending && var_InheritBool( p_intf, "save-recentplay" ) )
        getSettings()->setValue( "filedialog-path", m_dialogFilepath );
    else
        getSettings()->remove( "filedialog-path" );

#ifdef _WIN32
    if (m_compatibilityVoutObserved)
    {
        auto *root = vlc_object_instance(p_intf);
        var_DelCallback(root, TERRIKON_COMPAT_VBOX_ACTIVE, compatibilityVoutChanged, this);
        var_Destroy(root, TERRIKON_COMPAT_VBOX_ACTIVE);
    }
#endif
    /* Unregister callbacks */
    libvlc_int_t* libvlc = vlc_object_instance(p_intf);
    var_DelCallback( libvlc, "intf-boss", IntfBossCB, p_intf );
    var_DelCallback( libvlc, "intf-show", IntfRaiseMainCB, p_intf );
    var_DelCallback( libvlc, "intf-toggle-fscontrol", IntfShowCB, p_intf );
    var_DelCallback( libvlc, "intf-popupmenu", PopupMenuCB, p_intf );

    MediaLib::killInstance();
    m_medialib = nullptr;

    if (m_network_preparser)
        vlc_preparser_Delete(m_network_preparser);

    p_intf->p_mi = NULL;
}

int MainCtx::compatibilityVoutChanged(vlc_object_t *, const char *, vlc_value_t,
                                        vlc_value_t, void *opaque)
{
    auto *ctx = static_cast<MainCtx *>(opaque);
    QMetaObject::invokeMethod(ctx, &MainCtx::refreshCompatibilityVout,
                              Qt::QueuedConnection);
    return VLC_SUCCESS;
}

void MainCtx::refreshCompatibilityVout()
{
    setCompatibilityActive(terrikon::CompatibilityId::VBoxGL,
        var_GetInteger(vlc_object_instance(p_intf), TERRIKON_COMPAT_VBOX_ACTIVE) > 0);
}

void MainCtx::setCompatibilityActive(terrikon::CompatibilityId id, bool active)
{
    if (m_compatibility.setActive(id, active))
        emit compatibilityChanged();
}

bool MainCtx::compatibilityActive(terrikon::CompatibilityId id) const
{
    return m_compatibility.active(id);
}

QVariantMap MainCtx::nextCompatibilityNotice()
{
    const auto ids = m_compatibility.pendingNotices(*getSettings());
    if (ids.isEmpty())
        return {};
    return {{QStringLiteral("token"), ++m_nextCompatibilityNoticeToken},
            {QStringLiteral("ids"), ids},
            {QStringLiteral("message"), qtr("Compatibility adjustments applied: %1").arg(ids.size())}};
}

void MainCtx::waitForAutomaticUpdateNoticeFrame(QQuickItem *notice)
{
    if (!m_automaticUpdateNotice || m_updateNoticeShown || !notice || !notice->isVisible())
        return;
    QQuickWindow *window = notice->window();
    if (!window || !window->isVisible())
        return;
    const auto submitted = QQuickRenderControl::renderWindowFor(window)
                         ? &QQuickWindow::afterFrameEnd : &QQuickWindow::frameSwapped;
    const QPointer<MainCtx> ctx(this);
    const QPointer<QQuickItem> item(notice);
    window->scheduleRenderJob(QRunnable::create([window, submitted, ctx, item] {
        // At this synchronization stage the GUI thread is blocked.
        if (!ctx || !item || !item->isVisible())
            return;
        QObject::connect(window, submitted, ctx, [ctx, item] {
            if (ctx && item && item->isVisible() && item->window()
                    && item->window()->isVisible())
                ctx->markAutomaticUpdateNoticeShown();
        }, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
    }), QQuickWindow::AfterSynchronizingStage);
    window->update();
}

void MainCtx::markAutomaticUpdateNoticeShown()
{
    if (!m_automaticUpdateNotice || m_updateNoticeShown)
        return;
    auto *settings = getSettings();
    settings->setValue(QStringLiteral("Updates/AutomaticNoticeShown"), true);
    settings->sync();
    m_updateNoticeShown = settings->status() == QSettings::NoError;
}

bool MainCtx::dismissAutomaticUpdateNotice(bool disable)
{
    if (!m_automaticUpdateNotice)
        return true;
    if (disable)
    {
        const auto previous = config_GetInt("qt-updates-notif");
        config_PutInt("qt-updates-notif", 0);
        if (config_SaveConfigFile(p_intf) != 0)
        {
            config_PutInt("qt-updates-notif", previous);
            return false;
        }
    }
    markAutomaticUpdateNoticeShown();
    m_automaticUpdateNotice = false;
    emit automaticUpdateNoticeChanged();
    return true;
}

void MainCtx::waitForCompatibilityNoticeFrame(QQuickWindow *window, int token)
{
    if (!window)
        return;

    // Arm the acknowledgement only after the new item state has synced.
    // An already queued frame from before the notice must not consume it.
    const auto submitted = QQuickRenderControl::renderWindowFor(window)
                         ? &QQuickWindow::afterFrameEnd : &QQuickWindow::frameSwapped;
    const QPointer<MainCtx> ctx(this);
    window->scheduleRenderJob(QRunnable::create([window, submitted, ctx, token] {
        QObject::connect(window, submitted, window, [ctx, token] {
            if (ctx)
                emit ctx->compatibilityNoticeFrame(token);
        }, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
    }), QQuickWindow::AfterSynchronizingStage);
    window->update();
}

void MainCtx::markCompatibilityNoticeShown(const QStringList &noticeIds, int token, int duration)
{
    auto *settings = getSettings();
    for (size_t i = 0; i < terrikon::compatibilityRules.size(); ++i)
    {
        const auto &rule = terrikon::compatibilityRules[i];
        if (!rule.notify || !noticeIds.contains(QLatin1String(rule.id)))
            continue;
        terrikon::CompatibilityState::markNoticeShown(*settings, terrikon::CompatibilityId(i));
        msg_Dbg(p_intf, "Compatibility notice shown: %s", rule.id);
    }
    settings->sync();
    QTimer::singleShot(duration, Qt::PreciseTimer, this, [this, token] {
        emit compatibilityNoticeTimeout(token);
    });
}

void MainCtx::logCompatibilityNoticeDismissed(const QStringList &noticeIds, const QString &reason)
{
    for (const auto &rule : terrikon::compatibilityRules)
        if (rule.notify && noticeIds.contains(QLatin1String(rule.id)))
            msg_Dbg(p_intf, "Compatibility notice dismissed: %s (%s)",
                    rule.id, qPrintable(reason));
}

QString MainCtx::compatibilityName(terrikon::CompatibilityId id)
{
    using Id = terrikon::CompatibilityId;
    switch (id)
    {
        case Id::VBoxGL: return qtr("GDI video output");
        case Id::Win7Raster: return qtr("Software interface rendering");
        case Id::Win7NativeChild: return qtr("Embedded video without desktop composition");
        case Id::RegexpJit: return qtr("Regular expressions without JIT");
        case Id::X11Egl: return qtr("EGL interface rendering on X11");
        case Id::WineDump: return qtr("Automatic hang dumps disabled under Wine");
        case Id::Count: return {};
    }
    return {};
}

QString MainCtx::compatibilityReason(terrikon::CompatibilityId id)
{
    using Id = terrikon::CompatibilityId;
    switch (id)
    {
        case Id::VBoxGL:
            return qtr("The VirtualBox OpenGL driver can crash on Windows 7.");
        case Id::Win7Raster:
            return qtr("On Windows 7 with desktop composition off, a GPU-rendered interface can hide video or controls.");
        case Id::Win7NativeChild:
            return qtr("With desktop composition off, the main window uses a native video surface. "
                       "In-library picture-in-picture and overlays over the video are unavailable; "
                       "playback controls stay outside the picture. The compact player window is "
                       "still available. Turning this off may open video in a separate window. "
                       "After enabling desktop composition, restart to restore normal embedding.");
        case Id::RegexpJit:
            return qtr("Qt's MinGW regular-expression JIT can crash when a worker thread exits.");
        case Id::X11Egl:
            return qtr("The X11 GLX interface can become opaque and hide video.");
        case Id::WineDump:
            return qtr("Wine can block or crash while writing a hang dump. The watchdog still writes to the log.");
        case Id::Count: return {};
    }
    return {};
}

bool MainCtx::compatibilitySupportedHere(terrikon::CompatibilityId id)
{
    using Id = terrikon::CompatibilityId;
    switch (id)
    {
#ifdef _WIN32
        case Id::WineDump:
            return GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
        case Id::VBoxGL:
        case Id::Win7Raster:
        case Id::Win7NativeChild: {
            auto os = QOperatingSystemVersion::current();
            return os.majorVersion() == 6 && os.minorVersion() == 1;
        }
# ifdef __MINGW32__
        case Id::RegexpJit: return true;
# endif
#elif !defined(__APPLE__)
        case Id::X11Egl: return QGuiApplication::platformName() == QLatin1String("xcb");
#endif
        default: return false;
    }
}

bool MainCtx::hasVLM() const {
#ifdef ENABLE_VLM
    return true;
#else
    return false;
#endif
}

bool MainCtx::useClientSideDecoration() const
{
    //don't show CSD when interface is fullscreen
    return !m_windowTitlebar;
}

bool MainCtx::hasFirstrun() const {
    return var_InheritBool(p_intf,  "qt-privacy-ask" );
}

void MainCtx::setUseGlobalShortcuts( bool useShortcuts )
{
    if (m_useGlobalShortcuts == useShortcuts)
        return;
    m_useGlobalShortcuts = useShortcuts;
    emit useGlobalShortcutsChanged(m_useGlobalShortcuts);
}

void MainCtx::setWindowSuportExtendedFrame(bool support) {
    if (m_windowSuportExtendedFrame == support)
        return;
    m_windowSuportExtendedFrame = support;
    emit windowSuportExtendedFrameChanged();
}

void MainCtx::setWindowExtendedMargin(unsigned int margin) {
    if (margin == m_windowExtendedMargin)
        return;
    m_windowExtendedMargin = margin;
    emit windowExtendedMarginChanged(margin);
}

/*****************************
 *   Main UI handling        *
 *****************************/

void MainCtx::loadPrefs(const bool callSignals)
{
    const auto loadFromVLCOption = [this, callSignals](auto &variable, const char *name
            , const std::function<void(MainCtx *)> signal)
    {
        using variableType = std::remove_reference_t<decltype(variable)>;

        const auto value =  loadVLCOption<variableType>(VLC_OBJECT(p_intf), name);
        if (value == variable)
            return;

        variable = value;
        if (callSignals && signal)
            signal(this);
    };

    bool minimalMode = false;
    /* Are we in the enhanced always-video mode or not ? */
    loadFromVLCOption(minimalMode, "qt-minimal-view", nullptr);
    setMinimalView(minimalMode);

    loadFromVLCOption(m_bgCone, "qt-bgcone", &MainCtx::bgConeToggled);

    /* Should the UI stays on top of other windows */
    loadFromVLCOption(b_interfaceOnTop, "video-on-top", [this](MainCtx *)
    {
        emit interfaceAlwaysOnTopChanged(b_interfaceOnTop);
    });

    /* Read from the options each time: a reload may have changed them */
    if (callSignals)
    {
        emit waveformStyleChanged();
        emit seekThumbnailsChanged();
        // These properties read the config directly rather than a cached
        // member. Reset (and advanced preferences) bypass their setters.
        emit windowTransparentUnfocusedChanged();
        emit windowTransparencyChanged();
        emit windowContentTransparencyChanged();
        emit windowBlurChanged(); // includes windowBlurType
        emit overlayOpacityChanged();
        emit panelOpacityChanged();
    }

    loadFromVLCOption(m_hasToolbarMenu, "qt-menubar", &MainCtx::hasToolbarMenuChanged);

    loadFromVLCOption(m_windowTitlebar, "qt-titlebar" , &MainCtx::useClientSideDecorationChanged);

    loadFromVLCOption(m_smoothScroll, "qt-smooth-scrolling", &MainCtx::smoothScrollChanged);
    QVariantMap aids;
    for (const auto &aid : terrikon::playerAids)
        aids.insert(QLatin1String(aid.property), loadVLCOption<bool>(VLC_OBJECT(p_intf), aid.option));
    if (m_playerAids != aids)
    {
        m_playerAids = std::move(aids);
        terrikon::VideoPreview::setHoverEnabled(m_playerAids.value(QStringLiteral("hoverVideoPreviews")).toBool());
        if (auto *player = p_intf->p_mainPlayerController)
            player->getAudioTracks()->setRememberEnabled(m_playerAids.value(QStringLiteral("rememberAudioTracks")).toBool());
        if (callSignals)
            emit playerAidsChanged();
    }
    loadFromVLCOption(m_showContinueWatching, "qt-show-continue-watching", &MainCtx::showContinueWatchingChanged);

    const auto previousAppearance = playerAppearance();
    // Kept as asked even when unavailable: the style can be fixed or added
    // while the player runs, and playerSurfacePreset() falls back meanwhile.
    m_playerAppearance.preset = stringOption(QStringLiteral("qt-player-surface-preset")).trimmed();
    if (m_playerAppearance.preset.isEmpty())
        m_playerAppearance.preset = SurfaceStyleCatalog::defaultId();
    if (!m_surfaceStyles->catalog().find(m_playerAppearance.preset))
        msg_Warn(p_intf, "player style \"%s\" is unavailable, using \"%s\"",
                 qtu(m_playerAppearance.preset), qtu(SurfaceStyleCatalog::defaultId()));
    m_playerAppearance.transparency = std::clamp<int64_t>(
        var_InheritInteger(p_intf, "qt-player-transparency"), 0, 100);
    m_playerAppearance.blur = var_InheritBool(p_intf, "qt-glass-effects");
    m_playerAppearance.reduceTransparency = var_InheritBool(p_intf, "qt-player-reduce-transparency");
    m_playerAppearance.accent = normalizeAccentColor(stringOption(QStringLiteral("qt-accent-color")));
    if (callSignals && previousAppearance.accent != accentColor())
        emit accentColorChanged();
    if (callSignals && !(previousAppearance == playerAppearance()))
        emit playerAppearanceChanged();

    loadFromVLCOption(m_maxVolume, "qt-max-volume", &MainCtx::maxVolumeChanged);

    loadFromVLCOption(m_pinVideoControls, "qt-pin-controls", &MainCtx::pinVideoControlsChanged);

    loadFromVLCOption(m_pinOpacity, "qt-fs-opacity", &MainCtx::pinOpacityChanged);

    loadFromVLCOption(m_safeArea, "qt-safe-area", &MainCtx::safeAreaChanged);

    loadFromVLCOption(m_mouseHideTimeout, "mouse-hide-timeout", &MainCtx::mouseHideTimeoutChanged);
}

void MainCtx::loadFromSettingsImpl(const bool callSignals)
{
    const auto loadFromSettings = [this, callSignals](auto &variable, const char *name
            , const auto defaultValue, auto obj,  auto signal)
    {
        using variableType = std::remove_reference_t<decltype(variable)>;

        const auto value = getSettings()->value(name, defaultValue).template value<variableType>();
        if (value == variable)
            return;

        variable = value;
        if (obj && callSignals && signal)
            (obj->*signal)(variable);
    };

    loadFromSettings(m_playqueuePanel->m_docked, "MainWindow/playqueue-panel-docked", true, m_playqueuePanel, &SidePanelCtx::dockedChanged);
    loadFromSettings(m_playqueuePanel->m_visible, "MainWindow/playqueue-panel-visible", false, m_playqueuePanel, &SidePanelCtx::visibleChanged);
    loadFromSettings(m_playqueuePanel->m_width, "MainWindow/playqueue-panel-width", 120, m_playqueuePanel, &SidePanelCtx::widthChanged);

    loadFromSettings(m_navigationPanel->m_visible, "MainWindow/navigation-panel-visible", true, m_navigationPanel, &SidePanelCtx::visibleChanged);
    loadFromSettings(m_navigationPanel->m_width, "MainWindow/navigation-panel-width", 120, m_navigationPanel, &SidePanelCtx::widthChanged);

    loadFromSettings(m_playerPlaylistWidth, "MainWindow/player-playlist-width", 120, this, &MainCtx::playerPlaylistWidthChanged);
    loadFromSettings(m_artistAlbumsWidth, "MainWindow/artist-albums-width", 120, this,  &MainCtx::artistAlbumsWidthChanged);

    loadFromSettings(m_gridView, "MainWindow/grid-view", true, this, &MainCtx::gridViewChanged);

    loadFromSettings(m_grouping, "MainWindow/video-grouping", GROUPING_FOLDER, this, &MainCtx::groupingChanged);

    loadFromSettings(m_showRemainingTime, "MainWindow/ShowRemainingTime", false, this, &MainCtx::showRemainingTimeChanged);
    loadFromSettings(m_pointingCursor, "MainWindow/PointingCursor", true, this, &MainCtx::pointingCursorChanged);

    loadFromSettings(m_albumSections, "MainWindow/album-sections", true, this, &MainCtx::albumSectionsChanged);

    loadFromSettings(m_lyricsMode, "MainWindow/lyrics-mode", true, this, &MainCtx::lyricsModeChanged);

    const auto colorSchemeIndex = getSettings()->value( "MainWindow/color-scheme-index", 0 ).toInt();
    m_colorScheme->setCurrentIndex(colorSchemeIndex);

    /* user interface scale factor */
    auto userIntfScaleFactor = var_InheritFloat(p_intf, "qt-interface-scale");
    if (userIntfScaleFactor == -1)
        userIntfScaleFactor = getSettings()->value( "MainWindow/interface-scale", 1.0).toDouble();
    if (m_intfUserScaleFactor != userIntfScaleFactor)
    {
        m_intfUserScaleFactor = userIntfScaleFactor;
        updateIntfScaleFactor();
    }
}

void MainCtx::reloadPrefs()
{
    loadPrefs(true);
    if (auto *player = p_intf->p_mainPlayerController)
        emit player->shortJumpSecondsChanged();
    emit folderQueuePreferencesReloaded();
}

void MainCtx::onInputChanged( bool hasInput )
{
    // An explicit return to the small player applies only to this input.
    if (m_playerFromPip)
    {
        m_playerFromPip = false;
        emit playerFromPipChanged();
    }
    if( hasInput == false )
        return;
    int autoRaise = var_InheritInteger( p_intf, "qt-auto-raise" );
    if ( autoRaise == MainCtx::RAISE_NEVER )
        return;
    if( THEMIM->hasVideoOutput() == true )
    {
        if( ( autoRaise & MainCtx::RAISE_VIDEO ) == 0 )
            return;
    }
    else if ( ( autoRaise & MainCtx::RAISE_AUDIO ) == 0 )
        return;
    emit askRaise();
}

void MainCtx::onVOutChanged( bool video )
{
    int autoRaise = var_InheritInteger( p_intf, "qt-auto-raise" );
    if ( video && ( autoRaise & MainCtx::RAISE_VIDEO ) )
        emit askRaise();
}

#ifdef KeyPress
#undef KeyPress
#endif
void MainCtx::sendHotkey(Qt::Key key , Qt::KeyboardModifiers modifiers, quint32 nativeScanCode)
{
    QKeyEvent event(QEvent::KeyPress, layoutIndependentKey(key, nativeScanCode), modifiers );
    int vlckey = qtEventToVLCKey(&event);
    var_SetInteger(vlc_object_instance(p_intf), "key-pressed", vlckey);
}

void MainCtx::sendVLCHotkey(int vlcHotkey)
{
    var_SetInteger(vlc_object_instance(p_intf), "key-pressed", vlcHotkey);
}

void MainCtx::updateIntfScaleFactor()
{
    auto newValue = m_intfUserScaleFactor;
    if (QWindow* window = p_intf->p_compositor ? p_intf->p_compositor->interfaceMainWindow() : nullptr)
    {
        QScreen* screen = window->screen();
        if (screen)
        {
            qreal dpi = screen->logicalDotsPerInch();
            newValue = m_intfUserScaleFactor * dpi / VLC_REFERENCE_SCALE_FACTOR;
        }
    }

    const int FACTOR_RESOLUTION = 100;
    if ( static_cast<int>(m_intfScaleFactor * FACTOR_RESOLUTION)
         == static_cast<int>(newValue * FACTOR_RESOLUTION) ) return;

    m_intfScaleFactor = newValue;
    emit intfScaleFactorChanged();
}

void MainCtx::onWindowVisibilityChanged(QWindow::Visibility visibility)
{
    m_windowVisibility = visibility;
}

void MainCtx::setHasAcrylicSurface(const bool v)
{
    if (m_hasAcrylicSurface == v)
        return;

    m_hasAcrylicSurface = v;
    emit hasAcrylicSurfaceChanged(v);
}

void MainCtx::incrementIntfUserScaleFactor(bool increment)
{
    if (increment)
        setIntfUserScaleFactor(m_intfUserScaleFactor + 0.1);
    else
        setIntfUserScaleFactor(m_intfUserScaleFactor - 0.1);
}

void MainCtx::setIntfUserScaleFactor(double newValue)
{
    const auto value = qBound(getMinIntfUserScaleFactor(), newValue, getMaxIntfUserScaleFactor());
    if (qFuzzyCompare(value, m_intfUserScaleFactor))
        return;
    m_intfUserScaleFactor = value;
    updateIntfScaleFactor();
}

void MainCtx::setHasToolbarMenu( bool hasToolbarMenu )
{
    if (m_hasToolbarMenu == hasToolbarMenu)
        return;

    m_hasToolbarMenu = hasToolbarMenu;

    config_PutInt("qt-menubar", (int) hasToolbarMenu);

    emit hasToolbarMenuChanged();
}

void MainCtx::setPinVideoControls(bool pinVideoControls)
{
    if (m_pinVideoControls == pinVideoControls)
        return;

    m_pinVideoControls = pinVideoControls;
    emit pinVideoControlsChanged();
}

void MainCtx::setPinOpacity(float pinOpacity)
{
    if (m_pinOpacity == pinOpacity)
        return;

    m_pinOpacity = pinOpacity;

    emit pinOpacityChanged();
}

inline void MainCtx::initSystray()
{
    bool b_systrayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
    bool b_systrayWanted = var_InheritBool( p_intf, "qt-system-tray" );

    if( var_InheritBool( p_intf, "qt-start-minimized") )
    {
        if( b_systrayAvailable )
        {
            b_systrayWanted = true;
            b_hideAfterCreation = true;
        }
        else
            msg_Err( p_intf, "cannot start minimized without system tray bar" );
    }

    if( b_systrayAvailable && b_systrayWanted )
        m_systray = std::make_unique<VLCSystray>(this);
}

ThreadRunner* MainCtx::threadRunner() const
{
    return m_threadRunner;
}

QUrl MainCtx::folderMRL(const QString &fileMRL) const
{
    return folderMRL(QUrl::fromUserInput(fileMRL));
}

QUrl MainCtx::folderMRL(const QUrl &fileMRL) const
{
    if (fileMRL.isLocalFile())
    {
        const QString f = fileMRL.toLocalFile();
        return QUrl::fromLocalFile(QFileInfo(f).absoluteDir().absolutePath());
    }

    return {};
}

QString MainCtx::displayMRL(const QUrl &mrl) const
{
    return urlToDisplayString(mrl);
}

void MainCtx::setPlayerPlaylistWidth( double factor )
{
    if (factor > 0.0)
    {
        m_playerPlaylistWidth = factor;
        emit playerPlaylistWidthChanged(factor);
    }
}

void MainCtx::setbgCone(bool bgCone)
{
    if (m_bgCone == bgCone)
        return;

    m_bgCone = bgCone;

    emit bgConeToggled();
}

void MainCtx::setMinimalView(bool enable)
{
    if (m_mainInterfaceModes.testFlag(MAININTERFACE_MODE_MINIMAL) == enable)
        return;

    m_mainInterfaceModes.setFlag(MAININTERFACE_MODE_MINIMAL, enable);
    emit mainInterfaceModesChanged(m_mainInterfaceModes);
}

void MainCtx::setPlayerView(bool enable)
{
    if (m_mainInterfaceModes.testFlag(MAININTERFACE_MODE_PLAYER) == enable)
        return;

    m_mainInterfaceModes.setFlag(MAININTERFACE_MODE_PLAYER, enable);
    emit mainInterfaceModesChanged(m_mainInterfaceModes);
}

void MainCtx::setShowRemainingTime( bool show )
{
    m_showRemainingTime = show;
    emit showRemainingTimeChanged(show);
}

bool MainCtx::pipOnMinimizeVideo() const
{
    return getSettings()->value( "MainWindow/PipOnMinimizeVideo", true ).toBool();
}

bool MainCtx::pipOnMinimizeMusic() const
{
    return getSettings()->value( "MainWindow/PipOnMinimizeMusic", true ).toBool();
}

void MainCtx::setPipOnMinimizeVideo( bool on )
{
    getSettings()->setValue( "MainWindow/PipOnMinimizeVideo", on );
    emit pipOnMinimizeChanged();
}

void MainCtx::setPipOnMinimizeMusic( bool on )
{
    getSettings()->setValue( "MainWindow/PipOnMinimizeMusic", on );
    emit pipOnMinimizeChanged();
}

void MainCtx::setPointingCursor( bool on )
{
    if (on == m_pointingCursor)
        return;
    m_pointingCursor = on;
    getSettings()->setValue( "MainWindow/PointingCursor", on );
    emit pointingCursorChanged(on);
}

void MainCtx::setGridView(bool asGrid)
{
    m_gridView = asGrid;
    emit gridViewChanged( asGrid );
}

void MainCtx::setGrouping(Grouping grouping)
{
    m_grouping = grouping;

    emit groupingChanged(grouping);
}

void MainCtx::setAlbumSections(bool enabled)
{
    if (m_albumSections == enabled)
        return;

    m_albumSections = enabled;
    emit albumSectionsChanged(enabled);
}

void MainCtx::setLyricsMode(bool enabled)
{
    if (m_lyricsMode == enabled)
        return;

    m_lyricsMode = enabled;
    emit lyricsModeChanged(enabled);
}

void MainCtx::setInterfaceAlwaysOnTop( bool on_top )
{
    if (b_interfaceOnTop == on_top)
        return;

    b_interfaceOnTop = on_top;
    emit interfaceAlwaysOnTopChanged(on_top);
}

bool MainCtx::hasEmbededVideo() const
{
    return m_videoSurfaceProvider && m_videoSurfaceProvider->hasVideoEmbed();
}

void MainCtx::setVideoSurfaceProvider(VideoSurfaceProvider* videoSurfaceProvider)
{
    if (m_videoSurfaceProvider)
        disconnect(m_videoSurfaceProvider, &VideoSurfaceProvider::hasVideoEmbedChanged, this, &MainCtx::hasEmbededVideoChanged);
    m_videoSurfaceProvider = videoSurfaceProvider;
    if (m_videoSurfaceProvider)
        connect(m_videoSurfaceProvider, &VideoSurfaceProvider::hasVideoEmbedChanged,
                this, &MainCtx::hasEmbededVideoChanged,
                Qt::QueuedConnection);
    emit hasEmbededVideoChanged(m_videoSurfaceProvider && m_videoSurfaceProvider->hasVideoEmbed());
}

VideoSurfaceProvider* MainCtx::getVideoSurfaceProvider() const
{
    return m_videoSurfaceProvider;
}

/************************************************************************
 * Events stuff
 ************************************************************************/

void MainCtx::onWindowClose( QWindow* )
{
    PlaylistController* playlistController = p_intf->p_mainPlaylistController;
    PlayerController* playerController = p_intf->p_mainPlayerController;

    if (m_videoSurfaceProvider)
        m_videoSurfaceProvider->onWindowClosed();
    //We need to make sure that noting is playing anymore otherwise the vout will be closed
    //after the main interface, and it requires (at least with OpenGL) that the OpenGL context
    //from the main window is still valid.
    //vlc_window_ReportClose is currently stubbed
    if (playerController && playerController->hasVideoOutput()) {
        connect(playerController, &PlayerController::playingStateChanged, [this](PlayerController::PlayingState state){
            if (state == PlayerController::PLAYING_STATE_STOPPED) {
                emit askToQuit();
            }
        });
        playlistController->stop();
    }
    else
    {
        emit askToQuit(); /* ask THEDP to quit, so we have a unique method */
    }
}

void MainCtx::toggleToolbarMenu()
{
    setHasToolbarMenu(!m_hasToolbarMenu);
}

void MainCtx::toggleInterfaceFullScreen()
{
    emit setInterfaceFullScreen( m_windowVisibility != QWindow::FullScreen );
}

void MainCtx::emitBoss()
{
    emit askBoss();
}

void MainCtx::emitShow()
{
    emit askShow();
}

void MainCtx::emitRaise()
{
    emit askRaise();
}

VLCVarChoiceModel* MainCtx::getExtraInterfaces()
{
    return m_extraInterfaces;
}

bool MainCtx::pasteFromClipboard()
{
    assert(qApp);
    const QClipboard *const clipboard = qApp->clipboard();
    if (Q_UNLIKELY(!clipboard))
        return false;
    const QMimeData *mimeData = clipboard->mimeData(QClipboard::Selection);
    if (!mimeData || !mimeData->hasUrls())
        mimeData = clipboard->mimeData(QClipboard::Clipboard);

    if (Q_UNLIKELY(!mimeData))
        return false;

    QList<QUrl> urlList = mimeData->urls();
    QString text = mimeData->text();

    if (urlList.count() > 1 || text.contains('\n'))
    {
        // NOTE: The reason that mime data for `text/uri-list` is not used
        //       directly as the placeholder of the input dialog instead of
        //       re-constructing is to decode the urls in the list.
        QString placeholder;

        if (urlList.isEmpty())
        {
            placeholder = std::move(text);
        }
        else
        {
            for (const auto& i : urlList)
                placeholder += i.toString(QUrl::PrettyDecoded) + '\n';
            placeholder.chop(1);
        }

        bool ok = false;
        const QString ret = QInputDialog::getMultiLineText(nullptr,
                                                           qtr("Paste from clipboard"),
                                                           qtr("Do you want to enqueue the following URLs into the play queue?"),
                                                           placeholder,
                                                           &ok);
        if (!ok)
            return false;

        for (const auto& i : QStringView(ret).split('\n'))
        {
            if (i.length() > 0)
                THEMPL->append(i.trimmed().toString(), false);
        }

        return true;
    }
    else if ((urlList.count() == 1) || mimeData->hasText())
    {
        THEDP->openUrlDialog();
        return true;
    }

    return false;
}

/*****************************************************************************
 * PopupMenuCB: callback triggered by the intf-popupmenu playlist variable.
 *  We don't show the menu directly here because we don't want the
 *  caller to block for a too long time.
 *****************************************************************************/
static int PopupMenuCB( vlc_object_t *, const char *,
                        vlc_value_t, vlc_value_t new_val, void *param )
{
    qt_intf_t *p_intf = (qt_intf_t *)param;

    if( p_intf->pf_show_dialog )
    {
        p_intf->pf_show_dialog( p_intf->intf, INTF_DIALOG_POPUPMENU,
                                new_val.b_bool, NULL );
    }

    return VLC_SUCCESS;
}

/*****************************************************************************
 * IntfShowCB: callback triggered by the intf-toggle-fscontrol libvlc variable.
 *****************************************************************************/
static int IntfShowCB( vlc_object_t *, const char *,
                       vlc_value_t, vlc_value_t, void *param )
{
    qt_intf_t *p_intf = (qt_intf_t *)param;
    p_intf->p_mi->emitShow();

    return VLC_SUCCESS;
}

/*****************************************************************************
 * IntfRaiseMainCB: callback triggered by the intf-show-main libvlc variable.
 *****************************************************************************/
static int IntfRaiseMainCB( vlc_object_t *, const char *,
                            vlc_value_t, vlc_value_t, void *param )
{
    qt_intf_t *p_intf = (qt_intf_t *)param;
    p_intf->p_mi->emitRaise();

    return VLC_SUCCESS;
}

/*****************************************************************************
 * IntfBossCB: callback triggered by the intf-boss libvlc variable.
 *****************************************************************************/
static int IntfBossCB( vlc_object_t *, const char *,
                       vlc_value_t, vlc_value_t, void *param )
{
    qt_intf_t *p_intf = (qt_intf_t *)param;
    p_intf->p_mi->emitBoss();

    return VLC_SUCCESS;
}

bool MainCtx::acrylicActive() const
{
    return m_acrylicActive;
}

void MainCtx::setAcrylicActive(bool newAcrylicActive)
{
    if (m_acrylicActive == newAcrylicActive)
        return;

    m_acrylicActive = newAcrylicActive;
    emit acrylicActiveChanged();
}

bool MainCtx::preferHotkeys() const
{
    return m_preferHotkeys;
}

void MainCtx::setPreferHotkeys(bool enable)
{
    if (m_preferHotkeys == enable)
        return;

    m_preferHotkeys = enable;

    emit preferHotkeysChanged();
}

QWindow *MainCtx::intfMainWindow() const
{
    if (p_intf->p_compositor)
        return p_intf->p_compositor->interfaceMainWindow();
    else
        return nullptr;
}

bool MainCtx::videoSurfaceCanHaveFractionalPosition() const
{
    assert(p_intf->p_compositor);
    if (p_intf->p_compositor->type() == vlc::Compositor::DummyCompositor)
        return true; // Does not matter, there is no video embedding in this case.

    // We can avoid dynamic cast here, since we early return if the type is not `CompositorVideo`:
    const auto videoCompositor = static_cast<vlc::CompositorVideo*>(p_intf->p_compositor.get());
    return videoCompositor->supportsFractionalPositioning();
}

QVariant MainCtx::settingValue(const QString &key, const QVariant &defaultValue) const
{
    return settings->value(key, defaultValue);
}

void MainCtx::setSettingValue(const QString &key, const QVariant &value)
{
    settings->setValue(key, value);
}

void MainCtx::setAttachedToolTip(QObject *toolTip)
{
    // See QQuickToolTipAttachedPrivate::instance(bool create)
    assert(toolTip);

    // Prevent possible invalid down-casting:
    assert(toolTip->inherits("QQuickToolTip"));

    QQmlEngine* const engine = qmlEngine(toolTip);
    assert(engine);
    assert(engine->objectOwnership(toolTip) == QQmlEngine::ObjectOwnership::JavaScriptOwnership);

    // Dynamic internal property:
#if QT_VERSION < QT_VERSION_CHECK(6, 12, 0)
    static const char* const name = "_q_QQuickToolTip";
#else
    static const char* const name = "_q_shared_QQuickToolTip";
#endif

    if (const auto obj = engine->property(name).value<QObject *>())
    {
        if (engine->objectOwnership(obj) == QQmlEngine::ObjectOwnership::CppOwnership)
            obj->deleteLater();
    }

    // setProperty() will return false, so there is no
    // need to check the return value:
    engine->setProperty(name, QVariant::fromValue(toolTip));

    // Check if the attached tooltip is actually the
    // one that is set
#ifndef NDEBUG
    QMetaObject::invokeMethod(toolTip, [toolTip]() {
        const auto engine = qmlEngine(toolTip);
        if (Q_UNLIKELY(!engine)) // Very unlikely, if not impossible
            return;
        QQmlComponent component(engine);
        component.setData(QByteArrayLiteral("import QtQuick; import QtQuick.Templates as T; Item { }"), {});
        QObject* const obj = component.create();
        assert(obj);
        // Consider disabling setting of custom attached
        // tooltip if the following assertion fails:
        if (QQmlProperty::read(obj, QStringLiteral("T.ToolTip.toolTip"), qmlContext(obj)).value<QObject*>() != toolTip)
            qmlWarning(obj) << "Could not set self as custom ToolTip!";
        obj->deleteLater();
    }, Qt::QueuedConnection);
#endif
}

QString MainCtx::volumeSliderColors() const
{
    const auto sliderColors = var_InheritString(p_intf, "qt-slider-colours");

    if (Q_UNLIKELY(!sliderColors))
        return {};

    return QString::fromUtf8(vlc::wrap_cptr(sliderColors).get());
}

MainCtx::MainInterfaceMode MainCtx::getEffectiveMainInterfaceMode() const {
    //priority applies across modes
    if (m_mainInterfaceModes & MainCtx::MAININTERFACE_MODE_MINIMAL)
        return MAININTERFACE_MODE_MINIMAL;
    else if (m_mainInterfaceModes & MAININTERFACE_MODE_PLAYER)
        return MAININTERFACE_MODE_PLAYER;
    else if (m_mainInterfaceModes & MAININTERFACE_MODE_MAINDISPLAY)
        return MAININTERFACE_MODE_MAINDISPLAY;
    else
        return MAININTERFACE_MODE_INVALID;
}

double MainCtx::dp(const double px, const double scale)
{
    return std::round(px * scale);
}

double MainCtx::dp(const double px) const
{
    return dp(px, m_intfScaleFactor);
}

bool MainCtx::useXmasCone() const
{
    /* The seasonal icons are VLC cones; Terrikon has its own icon */
    return false;
}

bool WindowStateHolder::holdFullscreen(QWindow *window, Source source, bool hold)
{
    QVariant prop = window->property("__windowFullScreen");
    bool ok = false;
    unsigned fullscreenCounter = prop.toUInt(&ok);
    if (!ok)
        fullscreenCounter = 0;

    if (hold)
        fullscreenCounter |= source;
    else
        fullscreenCounter &= ~source;

    Qt::WindowStates oldflags = window->windowStates();
    Qt::WindowStates newflags;

    if( fullscreenCounter != 0 )
        newflags = oldflags | Qt::WindowFullScreen;
    else
        newflags = oldflags & ~Qt::WindowFullScreen;

    window->setProperty("__windowFullScreen", QVariant::fromValue(fullscreenCounter));

    if( newflags != oldflags )
    {
        window->setWindowStates( newflags );
    }

    return fullscreenCounter != 0;
}

bool WindowStateHolder::holdOnTop(QWindow *window, Source source, bool hold)
{
    QVariant prop = window->property("__windowOnTop");
    bool ok = false;
    unsigned onTopCounter = prop.toUInt(&ok);
    if (!ok)
        onTopCounter = 0;

    if (hold)
        onTopCounter |= source;
    else
        onTopCounter &= ~source;

#ifdef _WIN32
    if (!window->handle()) // do not call hold on top if there is no platform window
        return false;
#endif

    if( onTopCounter != 0 )
    {
#ifdef _WIN32
        // Qt::WindowStaysOnTopHint is broken on Windows: QTBUG-133034, QTBUG-132522.
        // Reported to be fixed by Qt 6.9, but needs additional checking if the solution does not interfere with `CSDWin32EventHandler`.
        SetWindowPos(reinterpret_cast<HWND>(window->winId()), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
#else
        window->setFlag(Qt::WindowStaysOnTopHint, true);
#endif
    }
    else
    {
#ifdef _WIN32
        // Qt::WindowStaysOnTopHint is broken on Windows: QTBUG-133034, QTBUG-132522.
        // Reported to be fixed by Qt 6.9, but needs additional checking if the solution does not interfere with `CSDWin32EventHandler`.
        SetWindowPos(reinterpret_cast<HWND>(window->winId()), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
#else
        window->setFlag(Qt::WindowStaysOnTopHint, false);
#endif
    }

    window->setProperty("__windowOnTop", QVariant::fromValue(onTopCounter));

    return onTopCounter != 0;
}

double MainCtx::artistAlbumsWidth() const
{
    return dp(m_artistAlbumsWidth);
}

void MainCtx::setArtistAlbumsWidth(double newArtistAlbumsWidth)
{
    double unscaledValue = newArtistAlbumsWidth / getIntfScaleFactor();
    if (qFuzzyCompare(m_artistAlbumsWidth, unscaledValue))
        return;

    m_artistAlbumsWidth = unscaledValue;
    emit artistAlbumsWidthChanged( dp(m_artistAlbumsWidth) );
}

#ifdef UPDATE_CHECK
void MainCtx::stopUpdateWork()
{
    if (m_updateModel)
        m_updateModel->beginShutdown();
}

UpdateModel* MainCtx::getUpdateModel() const
{
    if (!m_updateModel)
    {
        m_updateModel = std::make_unique<UpdateModel>(p_intf);

        connect(m_updateModel.get(), &UpdateModel::updateStatusChanged, this, [this](){
            // No-op, modern update pane opens itself automatically when status changes.
            // However, the old update dialog is used as fallback in case for any reason
            // the modern pane is not available.

            const auto openLegacyDialogIfNecessary = [&]() {
                // Fallback:

                if (Q_LIKELY(p_intf &&
                             p_intf->p_compositor &&
                             p_intf->p_compositor->quickWindow() &&
                             p_intf->p_compositor->quickWindow()->contentItem()))
                {
                    const auto target = p_intf->p_compositor->quickWindow()->contentItem();
                    QMetaObject::invokeMethod(target, [target]() {
                        const auto updatePaneLoader = target->findChild<QQuickItem*>(QStringLiteral("updatePaneLoader"));
                        const auto updateButtonLoader = target->findChild<QQuickItem*>(QStringLiteral("updateButtonLoader"));
                        if ((!updatePaneLoader || (updatePaneLoader->property("status").toInt() != 1 /* Loader.Ready */)) &&
                            (!updateButtonLoader || (updateButtonLoader->property("status").toInt() != 1 /* Loader.Ready */)))
                        {
                            qDebug("No acknowledgement from the modern update loader, falling back to the old update dialog.");
                            THEDP->updateDialog(DialogsProvider::Show);
                        }
                    }, Qt::QueuedConnection);
                }
                else
                {
                    qDebug("Compositor is not available, falling back to the old update dialog.");
                    THEDP->updateDialog();
                }
            };

            if (m_updateModel->explicitCheck())
            {
                if (m_updateModel->updateStatus() != UpdateModel::Unchecked)
                    openLegacyDialogIfNecessary();
            }
            else
            {
                if (m_updateModel->updateStatus() == m_updateModel->updateStatusOnAcknowledgment())
                    return; // already dismissed with the same status

                switch (m_updateModel->updateStatus())
                {
                case UpdateModel::UpToDate:
                case UpdateModel::Unchecked:
                case UpdateModel::Checking:
                    break;
                case UpdateModel::NeedUpdate:
                    qWarning() << "Need update";
                    [[fallthrough]];
                default:
                    openLegacyDialogIfNecessary();
                }
            }
        });
    }

    return m_updateModel.get();
}
#endif
