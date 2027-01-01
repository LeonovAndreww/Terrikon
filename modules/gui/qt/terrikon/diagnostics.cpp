/*****************************************************************************
 * diagnostics.cpp: what happened, for finding out why
 *****************************************************************************
 * Copyright (C) 2026 Terrikon contributors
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
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "diagnostics.hpp"

#include "diagnostics_journal.hpp"
#include "crash_dump_preference.hpp"

#include <vlc_common.h>
#include <vlc_configuration.h>
#include <vlc_interface.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopedValueRollback>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUrl>
#include <QTimer>
#include <QWidget>

#include "maininterface/mainctx.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#ifdef _WIN32
# include <windows.h>
# include <dbghelp.h>
#endif

namespace terrikon {

/* Qt messages come from any thread, also while the interface closes: the
 * handler counts itself in before it reads the instance, and the destructor
 * waits for the count after it has cleared it */
static std::atomic<Diagnostics *> s_instance{nullptr};
static std::atomic<int> s_handlersRunning{0};

struct Diagnostics::Private
{
    QSettings *settings = nullptr; // used on the interface thread only
    QString base;
    std::atomic_bool enabled{false};
    std::recursive_mutex fileLock;
    bool editingFile = false; // callbacks from Qt can reenter on the same thread
    std::unique_ptr<QTemporaryFile> file;

    /* the watchdog */
    std::atomic<qint64> heartbeat{0};
    std::atomic<bool> stopping{false};
    std::atomic_bool hangDumpsEnabled{true};
    std::atomic_bool dcompStartupTimeout{false};
    std::atomic<qint64> dcompWaitStarted{0};
    std::mutex wakeLock;
    std::mutex dumpLock;
    std::condition_variable wake;
    std::thread watchdog;
    QTimer beat;

    void write(const QString &line, bool bestEffort = false)
    {
        if (!enabled)
            return;
        std::unique_lock<std::recursive_mutex> lock(fileLock, std::defer_lock);
        // QFile/QSettings can cause Qt diagnostics during a write.
        if (bestEffort)
        {
            if (!lock.try_lock())
                return;
        }
        else
            lock.lock();
        if (!enabled || editingFile)
            return;
        const QScopedValueRollback writing(editingFile, true);
        if (!file)
        {
            if (journal::folderState(base, true) != journal::Folder::Safe)
                return;
            QDir dir(journal::path(base));
            const auto start = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
            auto stream = std::make_unique<QTemporaryFile>(
                dir.filePath(QStringLiteral("journal-v2-") + start + QStringLiteral("-XXXXXX.log")));
            if (!stream->open() || stream->fileName().isEmpty())
                return;
            stream->setAutoRemove(false);
            stream->write(QByteArray("Terrikon ") + VERSION + " journal\n");
            file = std::move(stream);
        }
        const QByteArray bytes = (QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz "))
                                  + line + QLatin1Char('\n')).toUtf8();
        file->write(bytes);
        file->flush();
    }
};

static qint64 nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

QString Diagnostics::summarizeQtMessage(QtMsgType type, const QMessageLogContext &context,
                                        const QString &message)
{
    // Neither categories from unknown loggers nor arbitrary Qt text are
    // safe for a persistent log. Retain only stable categories/signatures.
    const auto category = QByteArrayView(context.category ? context.category : "");
    const auto area = category == "qml" || category == "js" ? "QML"
                    : category == "qt.rhi.general" ? "RHI" : "Qt";
    const char *summary = "message";
    if (message.startsWith(QLatin1String("Graphics device lost")))
        summary = "graphics device lost";
    else if (message.startsWith(QLatin1String("QDxgiVSyncService not destroyed in time")))
        summary = "DXGI sync shutdown timed out";
    else if (message.startsWith(QLatin1String("Failed to load and resolve WGL/OpenGL")))
        summary = "WGL/OpenGL initialization failed";
    else if (message.contains(QLatin1String("Binding loop detected for property")))
        summary = "binding loop";
    else if (message.startsWith(QLatin1String("qmlRegisterSingletonType()")))
        summary = "QML singleton registration";
    // The clip exporter leaves paths and names out itself (ffmpeg_errors.hpp)
    const auto safe = category == "default" && message.startsWith(QLatin1String("Clip export: "))
        ? message : QStringLiteral("%1: %2").arg(QLatin1String(area), QLatin1String(summary));
    if (type != QtDebugMsg && type != QtInfoMsg)
    {
        struct Running {
            Running() { ++s_handlersRunning; }
            ~Running() { --s_handlersRunning; }
        } running;
        if (Diagnostics *instance = s_instance.load())
        {
            const char *level = type == QtFatalMsg ? "fatal" : type == QtCriticalMsg ? "critical" : "warning";
            instance->d->write(QStringLiteral("%1 %2").arg(QLatin1String(level), safe), true);
        }
    }
    return safe;
}

#ifdef _WIN32
/* A dump of the process as it is, from another thread: where the
 * interface thread is stuck */
static QString writeDump(const QString &base)
{
    if (journal::folderState(base, true, QStringLiteral("crashes")) != journal::Folder::Safe)
        return {};
    const QString dir = journal::dumpPath(base);
    const QString path = dir + QStringLiteral("/hang-")
                       + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))
                       + QStringLiteral(".dmp");
    HANDLE file = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()),
                              GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};
    HMODULE dbghelp = LoadLibraryW(L"dbghelp.dll");
    using Fn = BOOL (WINAPI *)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                               PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
    Fn dump = dbghelp ? reinterpret_cast<Fn>(reinterpret_cast<void (*)(void)>(GetProcAddress(dbghelp, "MiniDumpWriteDump"))) : nullptr;
    const bool ok = dump && dump(GetCurrentProcess(), GetCurrentProcessId(), file,
                                 MiniDumpNormal,
                                 nullptr, nullptr, nullptr);
    CloseHandle(file);
    if (dbghelp)
        FreeLibrary(dbghelp);
    if (!ok)
        QFile::remove(path);
    else
        journal::pruneDumps(base, false);
    return ok ? path : QString();
}
#endif

Diagnostics::Diagnostics(qt_intf_t *intf, QObject *parent)
    : QObject(parent), d(new Private)
{
    d->settings = intf->mainSettings;
    d->base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    // Try even when journaling is off. Recheck on later runs in case an
    // older build was started again or a file was locked during the purge.
    if (journal::prune(d->base, false) && d->settings
          && d->settings->value(QStringLiteral("Diagnostics/JournalFormat")).toInt() != 2)
    {
        d->settings->setValue(QStringLiteral("Diagnostics/JournalFormat"), 2);
        d->settings->sync();
    }
    d->enabled = d->settings && d->settings->value(QStringLiteral("Diagnostics/JournalEnabled"), false).toBool();
    d->hangDumpsEnabled = !d->settings || d->settings->value(
        QStringLiteral("Diagnostics/HangDumpsEnabled"), true).toBool();
    // Retain only the ten newest completed Terrikon hang or crash dumps.
    journal::pruneDumps(d->base, false);
}

Diagnostics::~Diagnostics()
{
    d->stopping = true;
    d->wake.notify_all();
    if (d->watchdog.joinable())
        d->watchdog.join();
    d->write(QStringLiteral("closed"));
    Diagnostics *self = this;
    if (s_instance.compare_exchange_strong(self, nullptr))
        while (s_handlersRunning.load() > 0)
            std::this_thread::yield();
    delete d;
}

Diagnostics *Diagnostics::instance()
{
    return s_instance;
}

void Diagnostics::dcompStartupWait(DcompStartupEvent event)
{
    // The video window provider holds the interface lifetime lock. Never
    // perform file I/O, wait for the watchdog or invoke the GUI here.
    ++s_handlersRunning;
    if (auto *self = s_instance.load())
    {
        self->d->dcompWaitStarted = event == DcompStartupEvent::Waiting ? nowMs() : 0;
        if (event == DcompStartupEvent::TimedOut)
            self->d->dcompStartupTimeout = true;
        self->d->wake.notify_all();
    }
    --s_handlersRunning;
}

QString Diagnostics::folder() const
{
    return journal::path(d->base);
}

bool Diagnostics::journalEnabled() const
{
    return d->enabled;
}

void Diagnostics::setJournalEnabled(bool enabled)
{
    {
        std::lock_guard<std::recursive_mutex> lock(d->fileLock);
        d->enabled = enabled;
        if (!enabled)
            d->file.reset();
    }
    if (d->settings)
    {
        d->settings->setValue(QStringLiteral("Diagnostics/JournalEnabled"), enabled);
        d->settings->sync();
    }
}

bool Diagnostics::hangDumpsEnabled() const
{
    return d->hangDumpsEnabled;
}

void Diagnostics::setHangDumpsEnabled(bool enabled)
{
    // Future watchdog dumps obey the choice immediately. A dump already
    // inside DbgHelp cannot be safely interrupted.
    d->hangDumpsEnabled = enabled;
    if (d->settings)
    {
        d->settings->setValue(QStringLiteral("Diagnostics/HangDumpsEnabled"), enabled);
        d->settings->sync();
    }
}

#ifdef _WIN32
static QString crashDumpProfile()
{
    char *dir = config_GetUserDir(VLC_CONFIG_DIR);
    const QString profile = dir ? QString::fromUtf8(dir) : QString();
    free(dir);
    return profile;
}
#endif

std::optional<bool> Diagnostics::crashDumpsEnabled() const
{
#ifdef _WIN32
    return crashDumpPreference::enabled(crashDumpProfile());
#else
    return std::nullopt;
#endif
}

bool Diagnostics::setCrashDumpsEnabled(bool enabled)
{
#ifdef _WIN32
    return crashDumpPreference::setEnabled(crashDumpProfile(), enabled);
#else
    Q_UNUSED(enabled);
    return false;
#endif
}

bool Diagnostics::clearJournals()
{
    std::lock_guard<std::recursive_mutex> lock(d->fileLock);
    const QScopedValueRollback clearing(d->editingFile, true);
    d->file.reset();
    const bool logs = journal::prune(d->base, true);
    // Do not delete an in-progress dump or wait on DbgHelp from the UI.
    std::unique_lock<std::mutex> dumpLock(d->dumpLock, std::try_to_lock);
    const bool dumps = dumpLock.owns_lock() && journal::pruneDumps(d->base, true);
    return logs && dumps;
}

void Diagnostics::pictureInPicture(PictureInPicture action, int restore)
{
    static const char *const modes[] = { "normal", "maximized", "interface full screen", "video full screen" };
    const char *operation = action == PictureInPicture::Enter ? "in"
                          : action == PictureInPicture::Exit ? "out" : "back from minimized";
    d->write(QStringLiteral("picture in picture %1, %2")
        .arg(QLatin1String(operation), QLatin1String(modes[qBound(0, restore, 3)])));
}

void Diagnostics::visualizerFallback()
{
    d->write(QStringLiteral("visualizer: no frames for 50 ms, drawing on a timer"));
}

void Diagnostics::mediaOpened(const QUrl &url)
{
    // Even the path can contain identifying data or credentials. Use only
    // a known transport label, never encode a URL in the journal.
    const auto scheme = url.scheme();
    const char *transport = scheme == QLatin1String("file") ? "file"
                          : scheme == QLatin1String("smb") ? "smb"
                          : scheme == QLatin1String("http") ? "http"
                          : scheme == QLatin1String("https") ? "https"
                          : scheme == QLatin1String("rtsp") ? "rtsp" : "other";
    d->write(QStringLiteral("media opened (%1)").arg(QLatin1String(transport)));
}

void Diagnostics::playerState(int state, double time)
{
    static const char *const states[] = { "stopped", "started", "playing", "paused", "stopping" };
    d->write(QStringLiteral("player %1 at %2 s").arg(QLatin1String(state >= 0 && state < 5 ? states[state] : "?")).arg(time));
}

/* Record the target type, not names or properties assigned by a component. */
static QString describeAt(QQuickWindow *window, const QPointF &point)
{
    QString found;
    std::function<bool(QQuickItem *)> walk = [&](QQuickItem *item) -> bool {
        if (!item->isVisible() || item->opacity() <= 0.)
            return false;
        /* topmost first: higher z, then the later declared */
        QList<QQuickItem *> children = item->childItems();
        std::reverse(children.begin(), children.end());
        std::stable_sort(children.begin(), children.end(),
                         [](QQuickItem *a, QQuickItem *b) { return a->z() > b->z(); });
        for (QQuickItem *child : children)
            if (walk(child))
                return true;
        if (!item->contains(item->mapFromScene(point)))
            return false;
        /* layers over the whole window say nothing of what was clicked */
        if (item->width() >= window->width() * 0.95 && item->height() >= window->height() * 0.8)
            return false;
        QString type = QString::fromLatin1(item->metaObject()->className());
        type.remove(QRegularExpression(QStringLiteral("_QMLTYPE_\\d+|_QML_\\d+")));
        found = type;
        return true;
    };
    walk(window->contentItem());
    return found;
}

bool Diagnostics::eventFilter(QObject *watched, QEvent *event)
{
    if (d->enabled && event->type() == QEvent::MouseButtonPress)
    {
        if (auto *window = qobject_cast<QQuickWindow *>(watched))
        {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            const QString what = describeAt(window, mouse->position());
            d->write(what.isEmpty() ? QStringLiteral("click (Quick)")
                                    : QStringLiteral("click %1").arg(what));
        }
        else if (auto *widget = qobject_cast<QWidget *>(watched))
            d->write(QStringLiteral("click %1").arg(QLatin1String(widget->metaObject()->className())));
    }
    // Do not journal any keys, gestures, paste or input method events.
    return QObject::eventFilter(watched, event);
}

Diagnostics *Diagnostics::install(qt_intf_t *intf, QGuiApplication &app)
{
    auto *self = new Diagnostics(intf, &app);
    s_instance = self;
    app.installEventFilter(self);
    Private *d = self->d;

    /* the watchdog: the interface thread beats every half second, once its
     * event loop runs. Until then the start goes on (the interface, the
     * media library, slow on a cold disk): it is no hang, only timed. */
    const qint64 installed = nowMs();
    d->beat.setInterval(500);
    connect(&d->beat, &QTimer::timeout, self, [d] { d->heartbeat = nowMs(); });
    d->beat.start();
    QTimer::singleShot(0, self, [d, installed] {
        const qint64 now = nowMs();
        d->heartbeat = now;
        d->write(QStringLiteral("interface ready after %1 s").arg((now - installed) / 1000., 0, 'f', 1));
    });
#ifdef _WIN32
    // Wine's DbgHelp has blocked the loader and crashed while inspecting
    // native modules. The watchdog log works without generating a dump.
    const bool wine = MainCtx::compatibilitySupportedHere(CompatibilityId::WineDump);
    const bool skipHangDump = wine && var_InheritBool(intf, TERRIKON_COMPAT_WINE_DUMP_OPT);
    if (intf->p_mi)
        intf->p_mi->setCompatibilityActive(CompatibilityId::WineDump, skipHangDump);
    if (wine && !skipHangDump)
        msg_Warn(intf, "Automatic hang dumps may block or crash under Wine");
#endif
    d->watchdog = std::thread([d
#ifdef _WIN32
                              , skipHangDump
#endif
    ] {
        journal::Watchdog watchdog;
#ifdef _WIN32
        journal::HangDumpTask dumpTask;
#endif
        for (;;)
        {
            {
                std::unique_lock<std::mutex> lock(d->wakeLock);
                d->wake.wait_for(lock, std::chrono::seconds(1));
            }
            if (d->stopping)
                return;
            const qint64 heartbeat = d->heartbeat;
            const qint64 now = nowMs();
            const auto state = watchdog.observe(now, heartbeat, d->enabled);
            const bool dcompTimeout = d->dcompStartupTimeout.exchange(false);
            if (dcompTimeout)
                d->write(QStringLiteral("DComp startup: timed out waiting for interface visuals"), true);
            const bool frozen = state.event == journal::Watchdog::Event::Frozen;
            if (frozen)
                d->write(QStringLiteral("NOT RESPONDING for %1 s").arg(state.duration / 1000), true);
            else if (state.event == journal::Watchdog::Event::Recovered)
                d->write(QStringLiteral("responding again after %1 s").arg(state.duration / 1000), true);

#ifdef _WIN32
            // A stalled scene graph may leave the GUI heartbeat running (or
            // prevent its first tick). Capture the same opt-in dump just
            // before the provider's five-second deadline, or on timeout if
            // the observer missed that interval. Ignore suspend/scheduling gaps.
            const qint64 waitingSince = d->dcompWaitStarted;
            const bool dcompWaiting = waitingSince > 0 && now - waitingSince >= 4000;
            const bool dcompHang = (dcompWaiting || dcompTimeout) &&
                                   watchdog.observedFor(3000);
            if ((frozen || dcompHang) && !dumpTask.attempted() &&
                !skipHangDump && d->enabled && d->hangDumpsEnabled && !d->stopping)
            {
                if (dcompHang && !dcompTimeout)
                    d->write(QStringLiteral("DComp startup: interface visuals still not ready"), true);
                if (!dumpTask.start([d] {
                    QString dump;
                    {
                        std::lock_guard<std::mutex> lock(d->dumpLock);
                        if (!d->enabled || !d->hangDumpsEnabled || d->stopping)
                            return;
                        dump = writeDump(d->base);
                    }
                    d->write(dump.isEmpty() ? QStringLiteral("hang dump failed")
                                            : QStringLiteral("hang dump saved"));
                }))
                    d->write(QStringLiteral("hang dump could not be started"));
            }
#endif
        }
    });
    return self;
}

}
