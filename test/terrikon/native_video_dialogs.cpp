/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "maininterface/native_video_modal_guard.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QJSEngine>
#include <QRegularExpression>
#include <QGuiApplication>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QThread>
#include <QtQml/qqml.h>
#include <cassert>
#include <memory>

class Context : public QObject
{
    Q_OBJECT
public:
    explicit Context(QObject *parent = nullptr) : QObject(parent) {}
    Q_INVOKABLE void setNativeVideoBlocked(QObject *owner, bool blocked) { guard.set(owner, blocked); }
    QPointer<QWindow> child;
    int changes = 0;
    NativeVideoModalGuard guard{this, [this] {
        ++changes;
        if (child)
            child->setVisible(!guard.active());
    }};
};

template<typename Predicate>
static void waitUntil(const char *description, Predicate ready)
{
    QElapsedTimer clock;
    clock.start();
    while (!ready() && clock.elapsed() < 3000)
    {
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QThread::msleep(5);
    }
    if (!ready())
        qFatal("%s", description);
}

static void checkProgressDismiss(const char *filename)
{
    QFile file(QString::fromUtf8(filename));
    assert(file.open(QIODevice::ReadOnly));
    const auto function = QRegularExpression(
        QStringLiteral(R"(function dismissProgress\(\) \{[^}]+\})"))
        .match(QString::fromUtf8(file.readAll()));
    assert(function.hasMatch());

    QJSEngine js;
    const auto result = js.evaluate(function.captured() + QStringLiteral(R"(
var progressDialog = { dialogId: 17 };
var calls = 0;
var vlcDialog = { dismiss: function(id) {
    if (id !== 17 || progressDialog.dialogId !== null)
        throw new Error("progress must clear its id before dismissal");
    calls++;
} };
dismissProgress();
dismissProgress();
calls;
)"));
    assert(!result.isError() && result.toInt() == 1);
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    assert(argc == 4);
    checkProgressDismiss(argv[3]);
    Context ctx;
    QQmlEngine engine;
    qmlRegisterSingletonInstance("VLC.MainInterface", 1, 0, "MainCtx", &ctx);
    qmlRegisterType(QUrl::fromLocalFile(QString::fromUtf8(argv[1])), "Fixture", 1, 0, "Blocker");
    qmlRegisterType(QUrl::fromLocalFile(QString::fromUtf8(argv[2])), "Fixture", 1, 0, "ErrorStrip");

    QQmlComponent component(&engine);
    component.setData(R"(
import QtQuick
import QtQuick.Controls.Basic
import Fixture
Window {
    width: 420; height: 200; visible: true; color: "#101010"
    property bool alert: false
    property bool atHome: false
    property int details: 0
    property int dismissals: 0
    property alias plain: plain
    property alias first: first
    property var second: null
    function openSecond() {
        second = secondPopup.createObject(contentItem)
        second.open()
    }
    function destroySecond() { second.destroy() }
    Dialog { id: plain; modal: true }
    Dialog { id: first; modal: true; Blocker { popup: first } }
    Component { id: secondPopup
        Dialog { id: secondDialog; modal: true; Blocker { popup: secondDialog } }
    }
    Loader {
        objectName: "view"
        anchors.fill: parent
        anchors.bottomMargin: error.height
        sourceComponent: atHome ? home : player
    }
    Component { id: home; Item {} }
    Component { id: player; Item {} }
    ErrorStrip {
        id: error; objectName: "error"
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        visible: alert
        message: "File reading failed"
        color: "#ffffff"; foregroundColor: "#000000"; fontPixelSize: 14
        onDetailsRequested: ++details
        onDismissRequested: ++dismissals
    }
}
)", QUrl(QStringLiteral("file:///native-video-dialogs.qml")));
    std::unique_ptr<QObject> root(component.create());
    if (!root)
        qFatal("%s", qPrintable(component.errorString()));
    auto *window = qobject_cast<QQuickWindow *>(root.get());
    assert(window);
    QWindow child(window);
    ctx.child = &child;
    child.show();
    assert(child.isVisible());

    auto popup = [window](const char *name) { return window->property(name).value<QObject *>(); };
    assert(QMetaObject::invokeMethod(popup("plain"), "open"));
    // The old item-modal dialog did not occlude the native child at all.
    assert(child.isVisible());
    assert(QMetaObject::invokeMethod(popup("plain"), "close"));

    assert(QMetaObject::invokeMethod(popup("first"), "open"));
    waitUntil("modal should hide the child", [&] { return !child.isVisible(); });
    assert(QMetaObject::invokeMethod(window, "openSecond"));
    assert(QMetaObject::invokeMethod(popup("first"), "close"));
    assert(!child.isVisible() && ctx.changes == 1);
    assert(QMetaObject::invokeMethod(window, "destroySecond"));
    waitUntil("last modal destruction should restore the child", [&] { return child.isVisible(); });
    assert(ctx.changes == 2);

    auto *strip = window->findChild<QQuickItem *>("error");
    auto *view = window->findChild<QQuickItem *>("view");
    assert(strip && view && strip->height() == 0);
    assert(window->setProperty("alert", true));
    waitUntil("alert should reserve space outside the loaded view", [&] {
        return strip->isVisible() && strip->height() > 0 && view->height() == strip->y();
    });
    const QImage image = window->grabWindow();
    assert(!image.isNull());
    const int y = int(strip->y()) + 4;
    assert(image.pixelColor(2, y).lightness() > 220);
    assert(window->setProperty("atHome", true));
    assert(strip->isVisible() && view->height() == strip->y());
    auto *label = strip->findChild<QQuickItem *>("nativeVideoErrorText");
    assert(label && label->property("text").toString() == QStringLiteral("File reading failed"));
    const QRect glyphArea = label->mapRectToScene(label->boundingRect()).toAlignedRect()
                             .intersected(image.rect());
    int darkPixels = 0;
    for (int row = glyphArea.top(); row <= glyphArea.bottom(); ++row)
        for (int x = glyphArea.left(); x <= glyphArea.right(); ++x)
            darkPixels += image.pixelColor(x, row).lightness() < 100;
    assert(darkPixels > 15);

    assert(QMetaObject::invokeMethod(strip->findChild<QObject *>("nativeVideoErrorDetails"), "clicked"));
    assert(QMetaObject::invokeMethod(strip->findChild<QObject *>("nativeVideoErrorDismiss"), "clicked"));
    assert(window->property("details").toInt() == 1);
    assert(window->property("dismissals").toInt() == 1);
}

#include "native_video_dialogs.moc"
