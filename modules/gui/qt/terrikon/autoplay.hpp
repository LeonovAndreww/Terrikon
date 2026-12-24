/*****************************************************************************
 * autoplay.hpp: what happens when a video ends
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
#ifndef TERRIKON_AUTOPLAY_HPP
#define TERRIKON_AUTOPLAY_HPP

#include "qt.hpp"

#include <QObject>

namespace terrikon {

/* Hold at EOF when autoplay is disabled or the playlist will not continue.
 * This keeps the last frame available without overriding enabled repeat. */
class Autoplay : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged FINAL)
    Q_PROPERTY(bool policyEnabled READ policyEnabled NOTIFY policyEnabledChanged FINAL)

public:
    explicit Autoplay(qt_intf_t *intf, QObject *parent = nullptr);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    bool policyEnabled() const { return m_policyEnabled; }

signals:
    void enabledChanged();
    void policyEnabledChanged();

private:
    /* Tells the player whether to pause at the end of the current media */
    void apply();
    void setPolicyEnabled(bool enabled);

    qt_intf_t *m_intf;
    bool m_enabled = true;
    bool m_policyEnabled = true;
};

}

#endif
