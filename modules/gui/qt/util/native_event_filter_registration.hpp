/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VLC_QT_NATIVE_EVENT_FILTER_REGISTRATION_HPP
#define VLC_QT_NATIVE_EVENT_FILTER_REGISTRATION_HPP

#include <QCoreApplication>
#include <QPointer>

#include <utility>

// Unregister before destroying the Qt objects the filter observes, not
// just when QAbstractNativeEventFilter's own destructor eventually runs.
class NativeEventFilterRegistration
{
public:
    NativeEventFilterRegistration() = default;
    NativeEventFilterRegistration(const NativeEventFilterRegistration &) = delete;
    NativeEventFilterRegistration &operator=(const NativeEventFilterRegistration &) = delete;

    ~NativeEventFilterRegistration() { reset(); }

    void install(QAbstractNativeEventFilter *filter)
    {
        Q_ASSERT(filter && !m_filter);
        m_app = QCoreApplication::instance();
        if (m_app)
        {
            m_filter = filter;
            m_app->installNativeEventFilter(filter);
        }
    }

    void reset()
    {
        auto *filter = std::exchange(m_filter, nullptr);
        if (filter && m_app)
            m_app->removeNativeEventFilter(filter);
        m_app.clear();
    }

    bool active() const { return m_filter != nullptr && !m_app.isNull(); }

private:
    QPointer<QCoreApplication> m_app;
    QAbstractNativeEventFilter *m_filter = nullptr;
};

#endif
