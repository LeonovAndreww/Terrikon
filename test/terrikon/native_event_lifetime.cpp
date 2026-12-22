/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "util/native_event_filter_registration.hpp"

#include <QAbstractEventDispatcher>
#include <QAbstractNativeEventFilter>
#include <QEvent>
#include <QGuiApplication>
#include <QWindow>

#include <cassert>
#include <cstdio>
#include <functional>
#include <memory>

static constexpr auto fixtureEvent = "terrikon-test-window-event";

static void dispatch()
{
    qintptr result = 0;
    QAbstractEventDispatcher::instance()->filterNativeEvent(fixtureEvent, nullptr, &result);
}

class Dependencies final : public QObject
{
public:
    explicit Dependencies(std::function<void()> stop) : m_stop(std::move(stop)) {}
    ~Dependencies() override
    {
        if (m_stop)
            m_stop();

        // Real Qt native-filter dispatch while the model's destructor is
        // running. QObject/QPointer alone would not have made it null yet.
        dispatch();
    }

private:
    std::function<void()> m_stop;
};

class Observer final : public QAbstractNativeEventFilter
{
public:
    Observer(QWindow &window, Dependencies &dependencies)
        : m_window(&window), m_dependencies(&dependencies)
    {
        m_registration.install(this);
    }

    void stop()
    {
        m_registration.reset();
    }

    int calls = 0;

private:
    bool nativeEventFilter(const QByteArray &type, void *, qintptr *) override
    {
        if (type == fixtureEvent && m_window && m_dependencies)
            ++calls;
        return false;
    }

    QPointer<QWindow> m_window;
    QPointer<Dependencies> m_dependencies;
    NativeEventFilterRegistration m_registration;
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const bool leaveRegistered = app.arguments().contains(QStringLiteral("--late-unregister"));
    QWindow window; // May survive both the handler's owner and the model.

    std::unique_ptr<Observer> observer;
    auto dependencies = std::make_unique<Dependencies>([&] {
        if (!leaveRegistered)
            observer->stop();
    });
    observer = std::make_unique<Observer>(window, *dependencies);
    dispatch();
    assert(observer->calls == 1);

    int queuedCalls = 0;
    QMetaObject::invokeMethod(&window, [&] {
        dispatch();
        ++queuedCalls;
    }, Qt::QueuedConnection);
    dependencies.reset();
    QCoreApplication::sendPostedEvents(&window, QEvent::MetaCall);

    // The failing control keeps the filter registered until window cleanup.
    // It only observes the synthetic event and never accesses freed state.
    if (observer->calls != 1 || queuedCalls != 1)
    {
        std::fputs("A native filter was invoked during model teardown.\n", stderr);
        return 1;
    }
    observer->stop(); // Repeated teardown is harmless.
    observer.reset();
    dispatch();
    return 0;
}
