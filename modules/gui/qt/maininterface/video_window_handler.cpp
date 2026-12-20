/*****************************************************************************
 * Copyright (C) 2020 VLC authors and VideoLAN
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
#include "video_window_handler.hpp"
#include "mainctx.hpp"
#include "window_geometry.hpp"

#include <QApplication>
#include <QScreen>

#include <vlc_window.h>
#include "compositor.hpp"
#include "terrikon/compact_player.hpp"

VideoWindowHandler::VideoWindowHandler(qt_intf_t* intf, QObject *parent)
    : QObject(parent)
    , m_intf(intf)
{
    /* Does the interface resize to video size or the opposite */
    m_autoresize = var_InheritBool( m_intf, "qt-video-autoresize" );

    assert(qGuiApp);
    m_hasWayland = qGuiApp->platformName().startsWith(QLatin1String("wayland"));

    connect( this, &VideoWindowHandler::askVideoToResize,
             this, &VideoWindowHandler::setVideoSize, Qt::QueuedConnection );
    connect( this, &VideoWindowHandler::askVideoSetFullScreen,
             this, &VideoWindowHandler::setVideoFullScreen, Qt::QueuedConnection );
    connect( this, &VideoWindowHandler::askVideoOnTop,
             this, &VideoWindowHandler::setVideoOnTop, Qt::QueuedConnection );
}

void VideoWindowHandler::setWindow(QWindow* window)
{
    if (m_window == window)
        return;
    if (m_window)
    {
        WindowStateHolder::holdOnTop(m_window, WindowStateHolder::VIDEO, false);
        WindowStateHolder::holdFullscreen(m_window, WindowStateHolder::VIDEO, false);
    }

    m_window = window;
}

void VideoWindowHandler::disable()
{
    emit askVideoSetFullScreen( false );
    emit askVideoOnTop( false );
}

void VideoWindowHandler::requestResizeVideo( unsigned i_width, unsigned i_height )
{
    if (!m_window)
        return;
    emit askVideoToResize( i_width, i_height, m_window->windowStates() );
}

void VideoWindowHandler::requestVideoWindowed( )
{
   emit askVideoSetFullScreen( false );
}

void VideoWindowHandler::requestVideoFullScreen(const char * )
{
    emit askVideoSetFullScreen( true );
}

void VideoWindowHandler::requestVideoState(  unsigned i_arg )
{
    bool on_top = (i_arg & VLC_WINDOW_STATE_ABOVE) != 0;
    emit askVideoOnTop( on_top );
}

void VideoWindowHandler::setVideoSize(unsigned int w, unsigned int h, Qt::WindowStates currentStates)
{
    // This slot is queued: a resize requested by the video output can
    // arrive after the GUI was unloaded on exit. The window may still
    // exist then (Platform and DirectComposition keep it for the vout),
    // so check the GUI state before looking at the window at all.
    if (!m_window)
        return;
    if (!m_guiLoaded)
    {
        msg_Dbg( m_intf, "Video size %ux%u ignored: the interface is unloaded", w, h );
        return;
    }
    Qt::WindowStates states = m_window->windowStates();

    // This slot is queued, so by the time it is called
    // the window states reflect the final states.
    // `qt-video-autoresize` should not apply during state
    // transition, that was also the behavior in VLC 3.
    // Otherwise, when getting disengaged from fullscreen
    // the interface/video would forget its old (overridden)
    // size.

    // Do not resize when transitioning between states:
    if (currentStates != states)
        return;

    // Terrikon: nor the small picture-in-picture window, which keeps its
    // own size (Escape there also leaves the video's full screen, and the
    // core then asks for the video's size). Leaving it restores the window.
    if (const auto compact = terrikon::CompactPlayer::instance(); compact && compact->active())
    {
        msg_Dbg( m_intf, "Video size %ux%u ignored in picture in picture", w, h );
        return;
    }

    if (!m_autoresize || states != Qt::WindowNoState || !w || !h)
        return;

    auto *screen = m_window->screen();
    if (!screen || !screen->availableGeometry().isValid())
        return;
    const QRect work = screen->availableGeometry();
    const auto frame = m_window->frameMargins();

    // The pinned controls live outside the video area. Use the loader since
    // the video surface itself may not exist yet. Ignore stale layout sizes.
    assert(m_intf->p_compositor);
    const auto quickWindow = m_intf->p_compositor->quickWindow();
    if (!quickWindow)
        return;
    QSize controls(0, 0);
    if (const auto loader = quickWindow->contentItem()->findChild<QQuickItem*>(QStringLiteral("playerSpecializationLoader")))
    {
        const auto extra = m_window->size() - loader->size().toSize();
        if (extra.width() >= 0 && extra.height() >= 0)
            controls = extra;
    }

    const auto limit = WindowGeometry::clientLimit(work, frame).boundedTo(m_window->maximumSize());
    const auto size = WindowGeometry::videoClientSize(w, h, m_window->devicePixelRatio(), controls, limit);
    const auto wanted = WindowGeometry::fit(work, frame, size, m_window->minimumSize(),
                                            m_window->maximumSize(), m_window->geometry().topLeft());
    if (m_hasWayland)
        m_window->resize(wanted.size()); // The compositor decides where to place top-level windows.
    else
        m_window->setGeometry(wanted);

    const QRect actual = m_window->frameGeometry();
    msg_Dbg(m_intf, "Video autoresize: frame %d,%d %dx%d; work area %d,%d %dx%d; DPR %.2f",
            actual.x(), actual.y(), actual.width(), actual.height(),
            work.x(), work.y(), work.width(), work.height(), m_window->devicePixelRatio());
}

void VideoWindowHandler::setVideoFullScreen( bool fs )
{
    if (!m_window)
        return;
    m_videoFullScreen = fs;
    if( fs )
    {
        int numscreen = var_InheritInteger( m_intf, "qt-fullscreen-screennumber" );

        auto screenList = QApplication::screens();
        if ( numscreen >= 0 && numscreen < screenList.count() )
        {
            QRect screenres = screenList[numscreen]->geometry();
            m_lastWinScreen = m_window->screen();
            if( !m_hasWayland )
                m_window->setScreen(screenList[numscreen]);

            /* To be sure window is on proper-screen in xinerama */
            if( !screenres.contains( m_window->position() ) )
            {
                m_window->setPosition(screenres.x(), screenres.y() );
            }
        }
        WindowStateHolder::holdFullscreen(m_window,  WindowStateHolder::VIDEO, true);
    }
    else
    {
        WindowStateHolder::holdFullscreen(m_window,  WindowStateHolder::VIDEO, false);

        if( m_lastWinScreen != NULL && !m_hasWayland )
            m_window->setScreen(m_lastWinScreen);
    }
}


/* Slot to change the video always-on-top flag.
 * Emit askVideoOnTop() to invoke this from other thread. */
void VideoWindowHandler::setVideoOnTop( bool on_top )
{
    if (!m_window)
        return;
    WindowStateHolder::holdOnTop(m_window, WindowStateHolder::VIDEO, on_top);
}
