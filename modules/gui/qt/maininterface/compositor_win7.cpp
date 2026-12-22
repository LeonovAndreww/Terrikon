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
#include "compositor_win7.hpp"

#include <QApplication>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QScopedValueRollback>
#include <QtMath>

#include "mainctx_win32.hpp"
#include "mainui.hpp"
#include "playlist/playlist_controller.hpp"

#include <vlc_window.h>

#include <dwmapi.h>

using namespace vlc;

namespace {
bool desktopCompositionEnabled()
{
    BOOL enabled = FALSE;
    return SUCCEEDED(DwmIsCompositionEnabled(&enabled)) && enabled;
}
}

int CompositorWin7::windowEnable(const vlc_window_cfg_t *)
{
    m_videoEnabled = true;
    m_reportedSize = {};
    commonWindowEnable();
    updateComposition();
    // The vout thread is waiting for this enable callback. Do the first
    // resize after it can finish opening the display.
    QMetaObject::invokeMethod(this, &CompositorWin7::updateVideoVisibility, Qt::QueuedConnection);
    return VLC_SUCCESS;
}

void CompositorWin7::windowDisable()
{
    m_videoEnabled = false;
    updateComposition();
    updateVideoVisibility();
    commonWindowDisable();
}


CompositorWin7::CompositorWin7(qt_intf_t *p_intf, QObject* parent)
    : CompositorVideo(p_intf, parent)
{
}

CompositorWin7::~CompositorWin7()
{
}

bool CompositorWin7::init()
{
    {
        const QString& platformName = qApp->platformName();
        if (!(platformName == QLatin1String("windows") || platformName == QLatin1String("direct2d")))
            return false;
    }

    m_allowChildVideo = var_InheritBool(m_intf, TERRIKON_COMPAT_CHILD_OPT);
    return true;
}

bool CompositorWin7::makeMainInterface(MainCtx* mainCtx, std::function<void (QQuickWindow *)> aboutToShowQuickWindowCallback)
{
    m_mainCtx = mainCtx;
    connect(mainCtx, &MainCtx::nativeVideoBlockedChanged, this, [this] {
        if (m_nativeChild)
            updateVideoVisibility();
    });

    // Keep the composited video behind the transparent interface. The
    // decoder gets the child HWND, which survives either parent choice.
    m_videoWidget = new QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint);
    m_videoWidget->setAttribute(Qt::WA_ShowWithoutActivating);
    QPalette palette = m_videoWidget->palette();
    palette.setColor(QPalette::Window, Qt::black);
    m_videoWidget->setPalette(palette);
    m_videoWidget->setAutoFillBackground(true);
    m_videoWindowHWND = reinterpret_cast<HWND>(m_videoWidget->winId());

    m_stable = std::make_unique<QWindow>(m_videoWidget->windowHandle());
    m_stable->setFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    auto videoFormat = m_stable->format();
    videoFormat.setAlphaBufferSize(0);
    m_stable->setFormat(videoFormat);
    m_stable->installEventFilter(this);
    m_stableHWND = reinterpret_cast<HWND>(m_stable->winId());
    SetWindowLongPtrW(m_stableHWND, GWL_STYLE,
                      GetWindowLongPtrW(m_stableHWND, GWL_STYLE) | WS_CLIPCHILDREN);

    BOOL excluseFromPeek = TRUE;
    DwmSetWindowAttribute(m_videoWindowHWND, DWMWA_EXCLUDED_FROM_PEEK, &excluseFromPeek, sizeof(excluseFromPeek));
    DwmSetWindowAttribute(m_videoWindowHWND, DWMWA_DISALLOW_PEEK, &excluseFromPeek, sizeof(excluseFromPeek));

    m_opaqueVideoHost = m_allowChildVideo && !desktopCompositionEnabled();
    m_qmlView = std::make_unique<QQuickView>();
    m_qmlView->setResizeMode(QQuickView::SizeRootObjectToView);
    if (m_opaqueVideoHost)
    {
        // The global default requests alpha for the compositors that paint
        // video behind Qt. A frameless alpha HWND becomes a layered window
        // in the Windows QPA, even with an opaque QML clear colour.
        auto format = m_qmlView->format();
        format.setAlphaBufferSize(0);
        m_qmlView->setFormat(format);
        m_qmlView->setColor(Qt::black);
    }
    else
        m_qmlView->setColor(Qt::transparent);

    m_qmlView->installEventFilter(this);
    m_nativeEventFilter = std::make_unique<Win7NativeEventFilter>();
    qApp->installNativeEventFilter(m_nativeEventFilter.get());
    connect(m_nativeEventFilter.get(), &Win7NativeEventFilter::windowStyleChanged,
            this, &CompositorWin7::resetVideoZOrder);

    m_qmlWindowHWND = reinterpret_cast<HWND>(m_qmlView->winId());
    m_nativeEventFilter->setInterface(m_qmlWindowHWND);
    connect(m_nativeEventFilter.get(), &Win7NativeEventFilter::compositionChanged,
            this, &CompositorWin7::updateComposition, Qt::QueuedConnection);
    connect(m_qmlView.get(), &QQuickWindow::afterAnimating, this, [this] {
        if (m_nativeChild)
            updateVideoVisibility();
    });

    // QML may bind the clear colour as soon as the root gets a window.
    // Tell it that the native host needs opaque painting before attaching it.
    if (m_opaqueVideoHost)
        m_mainCtx->setNativeVideoChild(true);
    const bool ret = commonGUICreate(m_qmlView.get(), m_qmlView.get(), CompositorVideo::CAN_SHOW_PIP);

    if (ret)
    {
        connect(m_videoSurfaceProvider.get(), &VideoSurfaceProvider::videoSurfaceChanged,
                this, [this] {
            if (m_nativeChild)
                updateVideoVisibility();
        }, Qt::QueuedConnection);
        updateComposition();
        m_mainCtx->setNativeVideoChild(m_nativeChild);
        if (aboutToShowQuickWindowCallback)
            aboutToShowQuickWindowCallback(m_qmlView.get());
        m_qmlView->setVisible(true);
    }
    else if (m_opaqueVideoHost)
        m_mainCtx->setNativeVideoChild(false);

    return ret;
}

void CompositorWin7::destroyMainInterface()
{
    commonIntfDestroy();
    m_stable.reset();
    m_stableHWND = nullptr;
    m_detachedView.reset();
    m_deferredView.reset();
    if (m_videoWidget)
    {
        delete m_videoWidget;
        m_videoWidget = nullptr;
    }
}

void CompositorWin7::unloadGUI()
{
    if (!m_qmlView)
        return;

    m_qmlView->removeEventFilter(this);
    if (m_videoSurfaceProvider)
        QObject::disconnect(m_videoSurfaceProvider.get(), nullptr, this, nullptr);
    if (m_nativeEventFilter)
    {
        qApp->removeNativeEventFilter(m_nativeEventFilter.get());
        m_nativeEventFilter.reset();
    }
    stopNativeWindowHandlers();
    if (m_stable)
    {
        m_stable->removeEventFilter(this);
        m_stable->hide();
    }
    m_qmlView->hide();
    if (m_mainCtx)
        m_mainCtx->setCompatibilityActive(terrikon::CompatibilityId::Win7NativeChild, false);
    if (m_detachedView)
    {
        m_detachedView->removeEventFilter(this);
        m_detachedView->hide();
    }

    // The vout HWND outlives the interface on shutdown. Park the child
    // before deleting its native parent. If that fails, keep the hidden
    // parent alive until destroyMainInterface() can destroy both windows.
    const bool parked = (!m_nativeChild && !m_detached) || reparentVideo(m_videoWidget->windowHandle());
    m_detached = false;
    if (parked)
        m_qmlView.reset();
    else
    {
        // Stop QML work before MainCtx and the other singletons are torn down.
        m_qmlView->setContent(QUrl(), nullptr, nullptr);
        m_deferredView = std::move(m_qmlView);
    }
    m_qmlWindowHWND = nullptr;
    commonGUIDestroy();
}

bool CompositorWin7::setupVoutWindow(vlc_window_t *p_wnd, VoutDestroyCb destroyCb)
{
    // Called under the Qt interface lock on a vout thread. Do not call
    // QWindow methods here; the GUI thread owns all HWND changes.
    if (m_wnd || !m_stableHWND)
        return false;
    if (!desktopCompositionEnabled() && !m_nativeChild.load(std::memory_order_relaxed))
        return false; // opt-out, or couldn't attach a native child yet

    commonSetupVoutWindow(p_wnd, destroyCb);
    p_wnd->type = VLC_WINDOW_TYPE_HWND;
    p_wnd->handle.hwnd = m_stableHWND;
    p_wnd->display.x11 = nullptr;
    return true;
}

QWindow *CompositorWin7::interfaceMainWindow() const
{
    return m_qmlView.get();
}

Compositor::Type CompositorWin7::type() const
{
    return Compositor::Win7Compositor;
}

QQuickItem * CompositorWin7::activeFocusItem() const /* override */
{
    return m_qmlView->activeFocusItem();
}

bool CompositorWin7::eventFilter(QObject *watched, QEvent *ev)
{
    if (!m_videoWidget || !m_qmlView)
        return false;

    if (watched == m_stable.get())
        return m_nativeChild && forwardVideoMouseEvent(ev);

    if (watched == m_detachedView.get())
    {
        if (m_detached && ev->type() == QEvent::Resize)
            QMetaObject::invokeMethod(this, &CompositorWin7::updateVideoVisibility, Qt::QueuedConnection);
        if (m_detached && ev->type() == QEvent::Close)
        {
            m_detachedClosed = true;
            QMetaObject::invokeMethod(this, [this] {
                if (m_mainCtx && m_detached && m_detachedClosed)
                    m_intf->p_mainPlaylistController->stop();
            }, Qt::QueuedConnection);
        }
        return false;
    }

    switch (ev->type())
    {
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::ApplicationStateChange:
        if (!m_nativeChild && !m_detached)
        {
            m_videoWidget->setGeometry(m_qmlView->geometry());
            resetVideoZOrder();
        }
        else
            QMetaObject::invokeMethod(this, &CompositorWin7::updateVideoVisibility, Qt::QueuedConnection);
        break;
    case QEvent::WindowStateChange:
    case QEvent::Show:
    case QEvent::Hide:
        updateVideoVisibility();
        break;
    case QEvent::FocusIn:
        resetVideoZOrder();
        break;
    default:
        break;
    }
    return false;
}

bool CompositorWin7::reparentVideo(QWindow *parent)
{
    if (!m_stable || !parent || !m_stableHWND)
        return false;

    auto *oldParent = m_stable->parent();
    const HWND target = reinterpret_cast<HWND>(parent->winId());
    if (GetAncestor(m_stableHWND, GA_PARENT) == target)
        return true;

    // Both sides are native windows of the Windows QPA on the GUI thread.
    // Switching between two existing parents uses SetParent, not destroy().
    m_stable->setParent(parent);
    if (GetAncestor(m_stableHWND, GA_PARENT) == target)
        return true;

    m_stable->setParent(oldParent);
    msg_Warn(m_intf, "cannot reparent the embedded video window");
    return false;
}

void CompositorWin7::updateComposition()
{
    if (!m_qmlView || !m_mainCtx || !m_stable)
        return;

    const bool composition = desktopCompositionEnabled();
    // An opaque swapchain cannot show the DWM video window beneath it.
    // Keep the child in this view if Aero is enabled after startup.
    const bool native = m_allowChildVideo && (m_opaqueVideoHost || !composition);
    const bool detached = !m_allowChildVideo && !composition && m_videoEnabled;
    if (native == m_nativeChild && detached == m_detached)
        return;

    // An already open vout cannot change providers. If the native mode
    // was disabled by the user, use a visible top-level host instead.
    if (detached && !m_detachedView)
    {
        m_detachedView = std::make_unique<QWidget>();
        m_detachedView->setWindowTitle(QStringLiteral("Terrikon"));
        m_detachedView->setAttribute(Qt::WA_QuitOnClose, false);
        m_detachedView->setAttribute(Qt::WA_ShowWithoutActivating);
        m_detachedView->setPalette(m_videoWidget->palette());
        m_detachedView->setAutoFillBackground(true);
        m_detachedView->setGeometry(m_qmlView->geometry().translated(32, 32));
        m_detachedView->installEventFilter(this);
        m_detachedView->winId();
    }

    m_stable->hide();
    QWindow *parent = native ? m_qmlView.get()
                    : detached ? m_detachedView->windowHandle()
                    : m_videoWidget->windowHandle();
    if (!reparentVideo(parent))
    {
        updateVideoVisibility();
        return;
    }

    const bool wasDetached = m_detached;
    m_nativeChild = native;
    m_detached = detached;
    m_detachedClosed = false;
    if (wasDetached)
        m_detachedView->hide();
    msg_Dbg(m_intf, "Win7 video embedding: %s", native ? "native child"
                       : detached ? "standalone window" : composition ? "DWM" : "none");
    m_reportedSize = {};
    m_videoSurfaceProvider->setSceneSizeReportingEnabled(!native && !detached);
    if (m_videoEnabled && wasDetached != detached)
        m_videoSurfaceProvider->setVideoEmbed(!detached);
    if (native && !m_compositedOpacity)
    {
        m_compositedOpacity = m_qmlView->opacity();
        m_qmlView->setOpacity(1);
    }
    else if (!native && m_compositedOpacity)
    {
        m_qmlView->setOpacity(*m_compositedOpacity);
        m_compositedOpacity.reset();
    }
    m_qmlView->setColor(native || detached ? QColor(Qt::black) : QColor(Qt::transparent));
    const LONG_PTR style = GetWindowLongPtrW(m_qmlWindowHWND, GWL_STYLE);
    if (native && !(style & WS_CLIPCHILDREN))
    {
        SetWindowLongPtrW(m_qmlWindowHWND, GWL_STYLE, style | WS_CLIPCHILDREN);
        m_clipChildrenAdded = true;
    }
    else if (!native && m_clipChildrenAdded)
    {
        SetWindowLongPtrW(m_qmlWindowHWND, GWL_STYLE, style & ~WS_CLIPCHILDREN);
        m_clipChildrenAdded = false;
    }

    // If a small QML video is active, move back to the full player before
    // exposing the native child. An HWND cannot be clipped by the PiP mask.
    const auto surface = m_videoSurfaceProvider->videoSurface();
    if (native && m_videoEnabled && !m_mainCtx->isPlayerView()
     && surface && surface->isVisible())
        m_mainCtx->setPlayerView(true);
    m_mainCtx->setNativeVideoChild(native);
    if (!native && !detached)
        commitSurface();
    updateVideoVisibility();
    m_mainCtx->setCompatibilityActive(terrikon::CompatibilityId::Win7NativeChild, native);
}

void CompositorWin7::updateVideoVisibility()
{
    if (!m_qmlView || !m_mainCtx || !m_stable)
        return;

    if (m_detached)
    {
        updateDetachedVideo();
        return;
    }

    const bool visible = m_qmlView->isVisible()
                      && !(m_qmlView->windowStates() & Qt::WindowMinimized);
    if (!m_nativeChild)
    {
        m_videoWidget->setVisible(visible);
        if (visible)
        {
            m_videoWidget->setGeometry(m_qmlView->geometry());
            resetVideoZOrder();
        }
        m_stable->setVisible(visible && m_videoEnabled);
        return;
    }

    m_videoWidget->hide();
    const auto surface = m_videoSurfaceProvider
                       ? m_videoSurfaceProvider->videoSurface() : QPointer<VideoSurface>();
    if (!visible || !m_videoEnabled || m_mainCtx->nativeVideoBlocked()
     || !m_mainCtx->isPlayerView() || !surface
     || !surface->isVisible() || surface->window() != m_qmlView.get())
    {
        m_stable->hide();
        return;
    }

    // Let Qt apply the logical child geometry before showing the HWND.
    // Moving a hidden HWND directly leaves QWindow's stored geometry stale,
    // and the platform can put it back at that size on show.
    const QRectF rect = surface->mapRectToScene({0, 0, surface->width(), surface->height()})
                               .intersected(QRectF(QPointF(), m_qmlView->size()));
    const int left = qRound(rect.left());
    const int top = qRound(rect.top());
    const QRect geometry(left, top, qRound(rect.right()) - left, qRound(rect.bottom()) - top);
    if (geometry.isEmpty())
    {
        m_stable->hide();
        return;
    }

    if (m_stable->geometry() != geometry)
        m_stable->setGeometry(geometry);
    if (!m_stable->isVisible())
    {
        m_stable->show();
        m_stable->raise();
    }

    reportNativeSize();
}

void CompositorWin7::updateDetachedVideo()
{
    if (!m_detachedView || !m_stable || !m_videoEnabled || m_detachedClosed)
        return;
    m_videoWidget->hide();
    m_stable->setGeometry(QRect(QPoint(), m_detachedView->size()));
    if (!m_stable->isVisible())
        m_stable->show();
    if (!m_detachedView->isVisible())
        m_detachedView->show();
    QMetaObject::invokeMethod(this, [this] {
        if (m_detached && m_videoEnabled && !m_detachedClosed)
            reportNativeSize();
    }, Qt::QueuedConnection);
}

void CompositorWin7::reportNativeSize()
{
    if (!m_videoSurfaceProvider || !m_stableHWND || !m_qmlView || !m_mainCtx)
        return;
    // wingdi and glwin32 size their inner HWND against this client area.
    // Report its physical size after moving the host, not a render-node
    // estimate that can precede the native resize.
    RECT client;
    if (GetClientRect(m_stableHWND, &client))
    {
        const QSize size(client.right - client.left, client.bottom - client.top);
        if (!size.isEmpty() && size != m_reportedSize)
        {
            m_reportedSize = size;
            msg_Dbg(m_intf, "Win7 video client: %dx%d; Qt backend=%d, alpha=%d, UI layered=%d, child HWND=%d, video layered=%d",
                    size.width(), size.height(), int(m_qmlView->rendererInterface()->graphicsApi()),
                    m_qmlView->format().alphaBufferSize(),
                    !!(GetWindowLongPtrW(m_qmlWindowHWND, GWL_EXSTYLE) & WS_EX_LAYERED),
                    !!(GetWindowLongPtrW(m_stableHWND, GWL_STYLE) & WS_CHILD),
                    !!(GetWindowLongPtrW(m_stableHWND, GWL_EXSTYLE) & WS_EX_LAYERED));
            if (m_nativeChild)
            {
                RECT frame, interfaceClient, childRect;
                POINT clientOrigin{};
                MONITORINFO monitorInfo{};
                monitorInfo.cbSize = sizeof(monitorInfo);
                const auto monitor = MonitorFromWindow(m_qmlWindowHWND, MONITOR_DEFAULTTONULL);
                const bool hasFrame = GetWindowRect(m_qmlWindowHWND, &frame);
                const bool hasClient = GetClientRect(m_qmlWindowHWND, &interfaceClient);
                const bool hasOrigin = ClientToScreen(m_qmlWindowHWND, &clientOrigin);
                const bool hasChild = GetWindowRect(m_stableHWND, &childRect);
                const bool hasWork = monitor && GetMonitorInfoW(monitor, &monitorInfo);
                if (hasFrame && hasClient && hasOrigin && hasChild && hasWork)
                {
                    const auto &work = monitorInfo.rcWork;
                    msg_Dbg(m_intf, "Win7 HWND screen coordinates: work %ld,%ld %ldx%ld; outer frame %ld,%ld %ldx%ld; "
                            "interface client %ld,%ld %ldx%ld; video child %ld,%ld %ldx%ld",
                            work.left, work.top, work.right - work.left, work.bottom - work.top,
                            frame.left, frame.top, frame.right - frame.left, frame.bottom - frame.top,
                            clientOrigin.x, clientOrigin.y, interfaceClient.right - interfaceClient.left,
                            interfaceClient.bottom - interfaceClient.top, childRect.left, childRect.top,
                            childRect.right - childRect.left, childRect.bottom - childRect.top);
                }
                else
                    msg_Dbg(m_intf, "Win7 HWND screen coordinates unavailable: frame=%d client=%d origin=%d child=%d work=%d",
                            hasFrame, hasClient, hasOrigin, hasChild, hasWork);
                const QRect logical = m_stable->geometry();
                msg_Dbg(m_intf, "Win7 video child Qt client coordinates: %d,%d %dx%d; interface DPR %.2f; "
                        "child DPR %.2f; Qt CSD=%d; native minimize box=%d",
                        logical.x(), logical.y(), logical.width(), logical.height(),
                        m_qmlView->devicePixelRatio(), m_stable->devicePixelRatio(),
                        m_mainCtx->useClientSideDecoration(),
                        !!(GetWindowLongPtrW(m_qmlWindowHWND, GWL_STYLE) & WS_MINIMIZEBOX));
            }
            m_videoSurfaceProvider->reportWindowSize(size);
        }
    }
}

bool CompositorWin7::forwardVideoMouseEvent(QEvent *event)
{
    // Keep the existing VideoSurface click, seek and mouse reporting paths
    // for input delivered to the video HWND, without moving keyboard focus.
    if (m_forwardingMouse)
        return false;
    QScopedValueRollback guard(m_forwardingMouse, true);

    switch (event->type())
    {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseMove:
    {
        if (!m_mainCtx || m_mainCtx->nativeVideoBlocked())
            return true;
        auto *mouse = static_cast<QMouseEvent *>(event);
        const QPointF scene = m_qmlView->mapFromGlobal(mouse->globalPosition());
        QMouseEvent forwarded(event->type(), scene, scene, mouse->globalPosition(),
                              mouse->button(), mouse->buttons(), mouse->modifiers(),
                              mouse->pointingDevice());
        forwarded.setTimestamp(mouse->timestamp());
        QCoreApplication::sendEvent(m_qmlView.get(), &forwarded);
        return true;
    }
    case QEvent::Wheel:
    {
        if (!m_mainCtx || m_mainCtx->nativeVideoBlocked())
            return true;
        auto *wheel = static_cast<QWheelEvent *>(event);
        const QPointF scene = m_qmlView->mapFromGlobal(wheel->globalPosition());
        QWheelEvent forwarded(scene, wheel->globalPosition(), wheel->pixelDelta(),
                              wheel->angleDelta(), wheel->buttons(), wheel->modifiers(),
                              wheel->phase(), wheel->inverted(), wheel->source(),
                              wheel->pointingDevice());
        forwarded.setTimestamp(wheel->timestamp());
        QCoreApplication::sendEvent(m_qmlView.get(), &forwarded);
        return true;
    }
    default:
        return false;
    }
}

void CompositorWin7::commitSurface()
{
    if (!m_stable || !m_qmlView)
        return;
    if (m_nativeChild || m_detached)
    {
        updateVideoVisibility();
        return;
    }
    if (m_pendingPosition)
        m_behindRect.moveTopLeft(*m_pendingPosition);
    if (m_pendingSize)
        m_behindRect.setSize(*m_pendingSize);
    m_pendingPosition.reset();
    m_pendingSize.reset();
    m_stable->setGeometry(m_behindRect);
}

void CompositorWin7::resetVideoZOrder()
{
    if (m_nativeChild || m_detached || !m_qmlWindowHWND)
        return;
    //Place the video wdiget right behind the interface
    HWND bottomHWND = m_qmlWindowHWND;
    HWND currentHWND = bottomHWND;
    while (currentHWND != nullptr)
    {
        bottomHWND = currentHWND;
        currentHWND = GetWindow(bottomHWND, GW_OWNER);
    }

    SetWindowPos(
        m_videoWindowHWND,
        bottomHWND,
        0,0,0,0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE
    );
}

void CompositorWin7::onSurfacePositionChanged(const QPointF& position)
{
    if (!m_qmlView)
        return;
    const QPointF point = position / m_qmlView->effectiveDevicePixelRatio();
    m_pendingPosition = QPoint{static_cast<int>(point.x()), static_cast<int>(point.y())};
}

void CompositorWin7::onSurfaceSizeChanged(const QSizeF& size)
{
    if (!m_qmlView)
        return;
    const QSizeF area = (size / m_qmlView->effectiveDevicePixelRatio());
    m_pendingSize = QSize{static_cast<int>(std::ceil(area.width())), static_cast<int>(std::ceil(area.height()))};
}


Win7NativeEventFilter::Win7NativeEventFilter(QObject* parent)
    : QObject(parent)
{
}

//parse native events that are not reported by Qt
bool Win7NativeEventFilter::nativeEventFilter(const QByteArray&, void* message, qintptr*)
{
    MSG * msg = static_cast<MSG*>( message );

    switch( msg->message )
    {
        //style like "always on top" changed
        case WM_STYLECHANGED:
            emit windowStyleChanged();
            break;
        case WM_DWMCOMPOSITIONCHANGED:
            if (m_interface && msg->hwnd == m_interface)
                emit compositionChanged();
            break;
    }
    return false;
}
