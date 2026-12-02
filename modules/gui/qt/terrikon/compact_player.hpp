/*****************************************************************************
 * compact_player.hpp: picture in picture for the main window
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
#ifndef TERRIKON_COMPACT_PLAYER_HPP
#define TERRIKON_COMPACT_PLAYER_HPP

#include <QElapsedTimer>
#include <QObject>
#include <QRect>
#include <QSize>
#include <QWindow>

class MainCtx;

namespace terrikon {

/* Picture in picture: the main window shrinks to a small always-on-top
 * video in a corner of the screen, without the interface around it, and
 * comes back as it was. The same window is reused rather than a second one
 * opened, so the video output does not have to move. */
class CompactPlayer : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY activeChanged FINAL)

public:
    /* Share of the screen width the video takes */
    static constexpr double screenShare = 0.25;
    static constexpr int minimumWidth = 320;
    static constexpr int screenMargin = 24;
    /* The main window refuses to get smaller than its usual minimum */
    static constexpr int minimumHeight = 90;

    explicit CompactPlayer(MainCtx *ctx, QObject *parent = nullptr);
    ~CompactPlayer() override;

    static CompactPlayer *instance() { return s_instance; }

    bool active() const { return m_active; }

    /* The sources holding the window full screen (WindowStateHolder::Source
     * bits); none when Qt calls full screen a maximized window that covers
     * the whole monitor (Windows with the task bar hidden) */
    static unsigned fullscreenSources(const QWindow *window);

    Q_INVOKABLE void toggle();
    Q_INVOKABLE void enter();
    Q_INVOKABLE void leave();
    /* The window was minimized with a video playing: back to the screen,
     * in picture in picture; leaving goes to the state of before */
    void enterFromMinimized(Qt::WindowStates before);

signals:
    void activeChanged();

private:
    /* The state leave() goes back to. Full screen is kept apart for the
     * interface and for the video: each is left and entered again through
     * its own owner, or the other one keeps holding the window full screen
     * (Escape, F and double click then fail to leave it). */
    enum class Restore { Normal, Maximized, InterfaceFullScreen, VideoFullScreen };
    static Restore restoreFor(Qt::WindowStates states, unsigned fullscreenSources);

    static CompactPlayer *s_instance;
    MainCtx *m_ctx;
    bool m_active = false;
    QMetaObject::Connection m_stateWatch;
    QElapsedTimer m_entered;

    /* What leave() puts back */
    QRect m_geometry;
    QSize m_minimumSize;
    Restore m_restore = Restore::Normal;
    bool m_minimalView = false;
    bool m_onTop = false;
};

}

#endif
