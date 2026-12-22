/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/autoscroll.hpp"

#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>

#include <cassert>
#include <memory>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    assert(argc == 2);
    QQmlEngine engine;
    QQmlComponent holdComponent(&engine, QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1])));
    std::unique_ptr<QObject> hold(holdComponent.create());
    assert(hold);
    QSignalSpy rates(hold.get(), SIGNAL(rateRequested(double)));
    assert(rates.isValid());
    hold->setProperty("currentRate", 1.25);
    hold->setProperty("allowed", false);
    hold->setProperty("playing", true);
    assert(QMetaObject::invokeMethod(hold.get(), "press"));
    QTest::qWait(500);
    assert(rates.isEmpty());
    hold->setProperty("allowed", true);
    assert(QMetaObject::invokeMethod(hold.get(), "press"));
    QTest::qWait(70);
    hold->setProperty("allowed", false);
    QTest::qWait(480);
    assert(rates.isEmpty()); // the pending press was cancelled
    hold->setProperty("allowed", true);
    assert(QMetaObject::invokeMethod(hold.get(), "press"));
    assert(rates.wait(1000) && rates.count() == 1 && rates.at(0).at(0).toDouble() == 2.);
    hold->setProperty("allowed", false);
    assert(rates.count() == 2 && rates.at(1).at(0).toDouble() == 1.25);
    assert(hold->property("heldRate").toDouble() == 0.);
    hold->setProperty("allowed", true);
    assert(QMetaObject::invokeMethod(hold.get(), "press"));
    assert(rates.wait(1000) && rates.count() == 3);
    hold->setProperty("playing", false);
    assert(rates.count() == 4 && rates.at(3).at(0).toDouble() == 1.25);

    auto *scroll = terrikon::AutoScroll::install(app);
    QQmlComponent scrollComponent(&engine);
    scrollComponent.setData(R"(
        import QtQuick
        Window {
            id: fixture
            width: 200; height: 200; visible: true
            property int middleClicks: 0
            Flickable {
                anchors.fill: parent
                contentHeight: 500; contentWidth: width
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.MiddleButton
                    onClicked: fixture.middleClicks++
                }
            }
        })", QUrl(QStringLiteral("qrc:/scrollFixture.qml")));
    std::unique_ptr<QObject> scrollWindow(scrollComponent.create());
    assert(scrollWindow);
    auto *window = qobject_cast<QQuickWindow *>(scrollWindow.get());
    assert(window && QTest::qWaitForWindowExposed(window));
    QTest::mousePress(window, Qt::MiddleButton, {}, QPoint(50, 50));
    assert(QGuiApplication::overrideCursor());
    scroll->setEnabled(false);
    assert(!QGuiApplication::overrideCursor());
    QTest::mouseRelease(window, Qt::MiddleButton, {}, QPoint(50, 50));
    QTest::mouseClick(window, Qt::MiddleButton, {}, QPoint(50, 50));
    assert(!QGuiApplication::overrideCursor() && window->property("middleClicks").toInt() == 1);
    scroll->setEnabled(true);
    QTest::mouseClick(window, Qt::MiddleButton, {}, QPoint(50, 50));
    assert(QGuiApplication::overrideCursor() && window->property("middleClicks").toInt() == 1);
    scroll->setEnabled(false);
}
