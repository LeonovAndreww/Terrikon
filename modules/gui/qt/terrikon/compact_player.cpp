/*****************************************************************************
 * compact_player.cpp: picture in picture for the main window
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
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

#include "qt.hpp"
#include "compact_player.hpp"
#include "maininterface/mainctx.hpp"
#include "player/player_controller.hpp"
#include "diagnostics.hpp"

#include <QCoreApplication>
#include <QScreen>
#ifdef _WIN32
# include <QLibrary>
# include <windows.h>
#endif

#include <algorithm>

namespace terrikon {

CompactPlayer *CompactPlayer::s_instance = nullptr;

CompactPlayer::~CompactPlayer()
{
    if (s_instance == this)
        s_instance = nullptr;
}

CompactPlayer::CompactPlayer(MainCtx *ctx, QObject *parent)
    : QObject(parent)
    , m_ctx(ctx)
{
    s_instance = this;
    /* The window size is saved once the event loop is over; quitting from
     * picture in picture must not make the small window the remembered one */
    connect(qApp, &QCoreApplication::aboutToQuit, this, &CompactPlayer::leave);
}

void CompactPlayer::toggle()
{
    if (m_active)
        leave();
    else
        enter();
}

/* Rounded or square corners for the small window. Only Windows 11 rounds
 * window corners; earlier versions ignore the request and stay square. */
static void setWindowCorners(QWindow *window, int preference)
{
#ifdef _WIN32
    using SetAttribute = HRESULT (WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    static const auto setAttribute = reinterpret_cast<SetAttribute>(
        QLibrary::resolve(QStringLiteral("dwmapi"), "DwmSetWindowAttribute"));
    if (!setAttribute || !window)
        return;
    const DWORD cornerPreference = 33; /* DWMWA_WINDOW_CORNER_PREFERENCE */
    setAttribute(reinterpret_cast<HWND>(window->winId()), cornerPreference,
                 &preference, sizeof(preference));
#else
    Q_UNUSED(window);
    Q_UNUSED(preference);
#endif
}

enum { CORNERS_DEFAULT = 0, CORNERS_SQUARE = 1, CORNERS_ROUND = 2 };

/* In the diagnostics log: window troubles are reported as "it came back
 * small", and the log has to tell from what */
static void note(Diagnostics::PictureInPicture action, int restore)
{
    if (Diagnostics *diagnostics = Diagnostics::instance())
        diagnostics->pictureInPicture(action, restore);
}

unsigned CompactPlayer::fullscreenSources(const QWindow *window)
{
    /* Kept by WindowStateHolder::holdFullscreen() */
    return window->property("__windowFullScreen").toUInt();
}

CompactPlayer::Restore CompactPlayer::restoreFor(Qt::WindowStates states, unsigned holds)
{
    if (holds & WindowStateHolder::VIDEO)
        return Restore::VideoFullScreen;
    if (holds & WindowStateHolder::INTERFACE)
        return Restore::InterfaceFullScreen;
    /* Nobody asked for full screen: Qt also calls so a maximized window
     * covering the whole monitor (Windows with the task bar hidden) */
    if (states & (Qt::WindowMaximized | Qt::WindowFullScreen))
        return Restore::Maximized;
    return Restore::Normal;
}

void CompactPlayer::enter()
{
    QWindow *window = m_ctx->intfMainWindow();
    // Native video children cannot be overlaid by the compact controls.
    // Reject before changing geometry, visibility, or the loaded view.
    if (m_active || !window || m_ctx->nativeVideoChild())
        return;

    m_restore = restoreFor(window->windowStates(), fullscreenSources(window));
    m_minimalView = m_ctx->isMinimalView();
    m_onTop = m_ctx->isInterfaceAlwaysOnTop();

    /* A maximized or full screen window ignores a new geometry. Full screen
     * is left through whoever holds it, so its own state follows: the video
     * one shows windowed in the player then, and comes back on leaving. */
    const unsigned holds = fullscreenSources(window);
    if (holds & WindowStateHolder::VIDEO)
    {
        WindowStateHolder::holdFullscreen(window, WindowStateHolder::VIDEO, false);
        m_ctx->getIntf()->p_mainPlayerController->setFullscreen(false);
    }
    if (holds & WindowStateHolder::INTERFACE)
        emit m_ctx->setInterfaceFullScreen(false);
    if (window->windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen))
        window->showNormal();
    /* After showNormal(): the size from before maximizing, the one to
     * restore later */
    m_geometry = window->geometry();

    QScreen *screen = window->screen();
    const QRect area = screen ? screen->availableGeometry() : QRect(0, 0, 1280, 720);
    const int width = std::max(minimumWidth, int(area.width() * screenShare));
    const int height = width * 9 / 16;
    m_minimumSize = window->minimumSize();
    window->setMinimumSize(QSize(minimumWidth / 2, minimumHeight));
    window->setGeometry(area.right() - screenMargin - width,
                        area.bottom() - screenMargin - height,
                        width, height);

    m_ctx->setMinimalView(true);
    m_ctx->setInterfaceAlwaysOnTop(true);
    setWindowCorners(window, var_InheritBool(m_ctx->getIntf(), "qt-pip-rounded")
                             ? CORNERS_ROUND : CORNERS_SQUARE);
    /* Keys (arrows, space, frame steps) must reach it right away */
    window->requestActivate();

    note(Diagnostics::PictureInPicture::Enter, int(m_restore));
    m_active = true;
    m_entered.start();
    /* Maximized from the task bar or with Win+Up: the big window is wanted,
     * not the small one stretched over the screen */
    m_stateWatch = connect(window, &QWindow::visibilityChanged, this, [this](QWindow::Visibility visibility) {
        if (!m_active || (visibility != QWindow::Maximized && visibility != QWindow::FullScreen))
            return;
        /* Entering goes through the state of before (maximized say) */
        if (m_entered.isValid() && m_entered.elapsed() < 700)
            return;
        QWindow *window = m_ctx->intfMainWindow();
        m_restore = restoreFor(window->windowStates(), fullscreenSources(window));
        if (m_restore == Restore::Normal)
            m_restore = Restore::Maximized;
        QMetaObject::invokeMethod(this, &CompactPlayer::leave, Qt::QueuedConnection);
    });
    emit activeChanged();
}

void CompactPlayer::enterFromMinimized(Qt::WindowStates before)
{
    QWindow *window = m_ctx->intfMainWindow();
    // Native video children cannot be overlaid by the compact controls.
    // Reject before changing geometry, visibility, or the loaded view.
    if (m_active || !window || m_ctx->nativeVideoChild())
        return;
    const unsigned holds = fullscreenSources(window);
    /* Full screen nobody asked for is a maximized window over the whole
     * monitor: going back to it would make the window a real full screen
     * one */
    if (holds == 0)
        before &= ~Qt::WindowFullScreen;
    before &= ~Qt::WindowMinimized;
    /* Through the state of before, so that the window leaves the minimized
     * one the way Windows expects; on the way back to the screen it can be
     * restored already (seen under Wine), so the state to go back to is
     * the one from before minimizing */
    const Restore restore = restoreFor(before, holds);
    window->setWindowStates(before);
    window->show();
    enter();
    if (m_active && m_restore == Restore::Normal && restore != Restore::Normal)
    {
        m_restore = restore;
        note(Diagnostics::PictureInPicture::Restore, int(m_restore));
    }
}

void CompactPlayer::leave()
{
    QWindow *window = m_ctx->intfMainWindow();
    if (!m_active || !window)
        return;
    disconnect(m_stateWatch);

    m_ctx->setInterfaceAlwaysOnTop(m_onTop);
    m_ctx->setMinimalView(m_minimalView);
    setWindowCorners(window, CORNERS_DEFAULT);

    note(Diagnostics::PictureInPicture::Exit, int(m_restore));
    window->setMinimumSize(m_minimumSize);
    window->setGeometry(m_geometry);
    switch (m_restore)
    {
    case Restore::Maximized:
        window->showMaximized();
        break;
    case Restore::InterfaceFullScreen:
        emit m_ctx->setInterfaceFullScreen(true);
        break;
    case Restore::VideoFullScreen:
    {
        /* Through the video output, as F or a double click would; with the
         * video gone meanwhile there is nothing to show full screen */
        PlayerController *player = m_ctx->getIntf()->p_mainPlayerController;
        if (player->hasVideoOutput())
            player->setFullscreen(true);
        break;
    }
    case Restore::Normal:
        break;
    }

    m_active = false;
    emit activeChanged();
}

}
