/*****************************************************************************
 * diagnostics.hpp: what happened, for finding out why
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
#ifndef TERRIKON_DIAGNOSTICS_HPP
#define TERRIKON_DIAGNOSTICS_HPP

#include "qt.hpp"

#include <QObject>
#include <QString>
#include <optional>

class QGuiApplication;
class QUrl;

namespace terrikon {

/* Opt-in journal of interface events. Never records typed input,
 * displayed text, media addresses or arbitrary Qt messages. */
class Diagnostics : public QObject
{
    Q_OBJECT
public:
    static Diagnostics *install(qt_intf_t *intf, QGuiApplication &app);
    static Diagnostics *instance();
    // Called from a window-provider thread; only notifies the watchdog.
    enum class DcompStartupEvent { Waiting, Finished, TimedOut };
    static void dcompStartupWait(DcompStartupEvent event);
    ~Diagnostics() override;

    bool journalEnabled() const;
    void setJournalEnabled(bool enabled);
    bool hangDumpsEnabled() const;
    void setHangDumpsEnabled(bool enabled);
    // Stored launcher preference, not the effective choice for this run.
    // A command-line override in the Windows launcher takes precedence.
    std::optional<bool> crashDumpsEnabled() const;
    bool setCrashDumpsEnabled(bool enabled);
    bool clearJournals();
    QString folder() const;

    enum class PictureInPicture { Enter, Restore, Exit };
    void pictureInPicture(PictureInPicture action, int restoreMode);
    void visualizerFallback();
    void mediaOpened(const QUrl &url);
    void playerState(int state, double time);

    // Also used by the Qt-to-VLC bridge: the returned text is safe to log.
    static QString summarizeQtMessage(QtMsgType type, const QMessageLogContext &context,
                                      const QString &message);

    bool eventFilter(QObject *watched, QEvent *event) override;

    struct Private;

private:
    Diagnostics(qt_intf_t *intf, QObject *parent);
    Private *d;
};

}

#endif
