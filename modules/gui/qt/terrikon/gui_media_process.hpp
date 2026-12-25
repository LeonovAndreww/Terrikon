/*****************************************************************************
 * gui_media_process.hpp: coordinated shutdown of GUI-owned media helpers
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *****************************************************************************/
#ifndef TERRIKON_GUI_MEDIA_PROCESS_HPP
#define TERRIKON_GUI_MEDIA_PROCESS_HPP

#include "media_helper_process.hpp"
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDebug>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QThread>
#include <functional>
#include <utility>

namespace terrikon {

// These processes are created and retired on the Qt GUI thread. Stack-local
// worker QProcesses have their own cancellation/lifetime and are not tracked.
class GuiMediaProcess : public QProcess
{
public:
    explicit GuiMediaProcess(QObject *owner) : QProcess(owner)
    {
        Q_ASSERT(!QCoreApplication::instance()
                 || thread() == QCoreApplication::instance()->thread());
        registry().insert(this);
    }
    ~GuiMediaProcess() override { registry().remove(this); }

    void retire()
    {
        if (auto *app = QCoreApplication::instance())
        {
            m_retired = true;
            setParent(app);
        }
    }

    using Overrun = std::function<void(int)>;

    void setShutdownReapedHook(std::function<void()> hook)
    {
        m_shutdownReapedHook = std::move(hook);
    }

    // Do not disconnect the process-owned cleanup connections before it
    // stops: they can be the last owners of the files it is still writing.
    // Blocking signals prevents completion callbacks from entering the
    // disappearing views while retaining these objects until process exit.
    static void stop(const QList<QProcess *> &processes, int budgetMs = 2000,
                     Overrun overrun = {})
    {
        QDeadlineTimer deadline(budgetMs);
        QList<QPointer<QProcess>> snapshot;
        QList<QPointer<GuiMediaProcess>> activeProducers;
        snapshot.reserve(processes.size());
        for (auto *process : processes)
        {
            if (!process)
                continue;
            snapshot.append(process);
            process->blockSignals(true);
            if (process->state() != QProcess::NotRunning)
                if (auto *managed = dynamic_cast<GuiMediaProcess *>(process))
                    activeProducers.append(managed);
        }
        // Kill every child before waiting on any. All use the same deadline.
        for (const auto &process : snapshot)
            if (process && process->state() != QProcess::NotRunning)
                killMediaHelper(process);
        for (const auto &process : snapshot)
            if (process && process->state() != QProcess::NotRunning && !deadline.hasExpired())
                process->waitForFinished(static_cast<int>(deadline.remainingTime()));

        int remaining = 0;
        for (const auto &process : snapshot)
            if (process && process->state() != QProcess::NotRunning)
                ++remaining;
        if (remaining)
        {
            if (overrun)
                overrun(remaining);
            else
                qWarning("Media helper shutdown exceeded %d ms (%d still running); waiting for safe teardown",
                         budgetMs, remaining);

            // Qt has no operation that safely abandons a running QProcess. Its
            // destructor would kill/wait again. A libVLC host may only be
            // closing this interface, not exiting its process.
            for (const auto &process : snapshot)
                while (process && process->state() != QProcess::NotRunning)
                {
                    killMediaHelper(process);
                    if (!process->waitForFinished(-1) && process->state() != QProcess::NotRunning)
                        QThread::msleep(20);
                }
        }

        // Normal finished signals were blocked. Preserve producer metadata
        // for children actually reaped here, not an already finished quick
        // batch that might share a stage with a newer producer.
        for (const auto &process : activeProducers)
            if (process && process->state() == QProcess::NotRunning)
                if (auto hook = std::exchange(process->m_shutdownReapedHook, {}))
                    hook();
    }

    static void shutdownAll(Overrun overrun = {})
    {
        QList<QProcess *> processes;
        QList<QPointer<GuiMediaProcess>> retired;
        for (auto *process : registry())
        {
            processes.append(process);
            if (process->m_retired)
                retired.append(process);
        }
        stop(processes, 2000, std::move(overrun));
        // Retired jobs no longer have a view to finish/delete them, and a
        // closing interface may leave the QApplication running for a vout.
        for (const auto &process : retired)
            if (process && process->state() == QProcess::NotRunning)
                delete process.data();
    }

private:
    static QSet<GuiMediaProcess *> &registry()
    {
        static QSet<GuiMediaProcess *> processes;
        return processes;
    }
    bool m_retired = false;
    std::function<void()> m_shutdownReapedHook;
};

inline void retireGuiMediaProcess(QProcess *process)
{
    static_cast<GuiMediaProcess *>(process)->retire();
}
}
#endif
