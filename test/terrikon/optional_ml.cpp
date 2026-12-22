/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "medialibrary/mlfoldersmodel.hpp"
#include "medialibrary/medialib.hpp"
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QScopedPointer>
#include <cassert>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QQmlEngine engine;
    qmlRegisterType<MLFoldersModel>("Fixture", 1, 0, "Folders");
    MainCtx unavailable;
    engine.rootContext()->setContextProperty("fixtureContext", &unavailable);
    QQmlComponent component(&engine);
    component.setData(
        "import QtQuick\nimport Fixture\n"
        "Item { Folders { objectName: 'folders'; ctx: fixtureContext } }",
        QUrl(QStringLiteral("file:///optional-ml.qml")));
    QScopedPointer<QObject> root(component.create());
    if (!root)
        qFatal("%s", qPrintable(component.errorString()));
    auto *folders = root->findChild<MLFoldersModel *>();
    assert(folders && folders->getCtx() == &unavailable && folders->rowCount() == 0);
    folders->reload(0);
    folders->add(QUrl("file:///folder"));
    folders->remove(QUrl("file:///folder"));
    folders->removeAt(0);

    MediaLib first, second;
    MainCtx firstCtx(&first), secondCtx(&second);
    folders->setCtx(&firstCtx);
    assert(first.registered == 1 && first.pending.size() == 1);
    folders->setCtx(&secondCtx);
    assert(first.unregistered == 1 && second.registered == 1 && second.pending.size() == 1);
    first.pending.front()();
    folders->setCtx(&unavailable);
    assert(second.unregistered == 1);
    second.pending.front()();
    assert(folders->rowCount() == 0);
    MLBannedFoldersModel banned;
    banned.setCtx(&unavailable);
    banned.add(QUrl("file:///folder"));
    banned.remove(QUrl("file:///folder"));
}
