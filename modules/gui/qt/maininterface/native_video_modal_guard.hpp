/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef NATIVE_VIDEO_MODAL_GUARD_HPP
#define NATIVE_VIDEO_MODAL_GUARD_HPP

#include <QHash>
#include <QObject>
#include <functional>
#include <utility>

/* A native child paints outside the Qt scene, so a QML modal dialog
 * temporarily owns that area instead. More than one popup can be open. */
class NativeVideoModalGuard
{
public:
    NativeVideoModalGuard(QObject *receiver, std::function<void()> changed)
        : m_receiver(receiver), m_changed(std::move(changed)) {}

    ~NativeVideoModalGuard()
    {
        for (const auto &connection : m_owners)
            QObject::disconnect(connection);
    }

    bool active() const { return !m_owners.isEmpty(); }

    void set(QObject *owner, bool blocked)
    {
        if (!owner || m_owners.contains(owner) == blocked)
            return;
        const bool wasActive = active();
        if (blocked)
            m_owners.insert(owner, QObject::connect(owner, &QObject::destroyed,
                m_receiver, [this, owner] { set(owner, false); }));
        else
            QObject::disconnect(m_owners.take(owner));
        if (wasActive != active())
            m_changed();
    }

private:
    QObject *const m_receiver;
    const std::function<void()> m_changed;
    QHash<QObject *, QMetaObject::Connection> m_owners;
};

#endif
