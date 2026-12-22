/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "maininterface/compositor.hpp"
#include "terrikon/diagnostics.hpp"
#ifndef LEGACY_JOURNAL
# include "util/vlcqtmessagehandler.hpp"
#else
# include "player/player_controller.hpp"
#endif

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QTest>

#include <vlc_variables.h>

#include <cassert>
#include <memory>

extern "C" {
const char vlc_module_name[] = "terrikon-journal-test";
libvlc_int_t *libvlc_InternalCreate();
void libvlc_InternalDestroy(libvlc_int_t *);
}

#ifdef LEGACY_JOURNAL
// The fixture has no player. Only needed to link the old, coupled install().
const QMetaObject PlayerController::staticMetaObject = QObject::staticMetaObject;
QUrl PlayerController::getUrl() const { return {}; }
VLCTime PlayerController::getTime() const { return VLCTime{0}; }
void PlayerController::playingStateChanged(PlayingState) {}
void PlayerController::inputChanged(bool) {}
#endif

namespace {
void put(const QString &path)
{
    QFile file(path);
    assert(file.open(QIODevice::WriteOnly));
    assert(file.write("fixture") == 7);
}

QByteArray contents(const QDir &dir)
{
    QByteArray all;
    for (const auto &name : dir.entryList({QStringLiteral("*.log")}, QDir::Files | QDir::NoSymLinks))
    {
        if (name == QStringLiteral("unrelated.log"))
            continue;
        QFile log(dir.filePath(name));
        assert(log.open(QIODevice::ReadOnly));
        all += log.readAll();
    }
    return all;
}

void useInputs()
{
    QLineEdit widget;
    widget.setEchoMode(QLineEdit::Password);
    widget.show();
    QTest::mouseClick(&widget, Qt::LeftButton);
    QTest::keyClicks(&widget, QStringLiteral("widgetFixture"));
    assert(widget.text() == QStringLiteral("widgetFixture"));
    QTest::mouseClick(&widget, Qt::LeftButton);

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        Window {
            width: 320; height: 200; visible: true
            TextInput {
                id: field
                objectName: "fixtureField"
                x: 10; y: 10; width: 160; height: 35
                echoMode: TextInput.Password
            }
        })", QUrl(QStringLiteral("qrc:/diagnosticsFixture.qml")));
    std::unique_ptr<QObject> object(component.create());
    assert(object);
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    assert(window && QTest::qWaitForWindowExposed(window));
    QObject *field = window->findChild<QObject *>(QStringLiteral("fixtureField"));
    assert(field);
    QTest::mouseClick(window, Qt::LeftButton, {}, QPoint(20, 20));
    qobject_cast<QQuickItem *>(field)->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Q);
    QTest::keyClick(window, Qt::Key_Z);
    assert(field->property("text").toString() == QStringLiteral("qz"));
    QTest::mouseClick(window, Qt::LeftButton, {}, QPoint(20, 20));
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    assert(argc == 2);
    const QDir root(QString::fromLocal8Bit(argv[1]));
    const QDir dir(root.filePath(QStringLiteral("terrikon/logs")));
    assert(QDir().mkpath(dir.path()));
    auto *vlc = libvlc_InternalCreate();
    assert(vlc);
    auto *intf = vlc_object_create<qt_intf_t>(vlc);
    assert(intf);
    QSettings settings(root.filePath(QStringLiteral("profile.ini")), QSettings::IniFormat);
    intf->mainSettings = &settings;
    intf->p_mainPlayerController = nullptr;
    assert(var_Create(intf, "qt-verbose", VLC_VAR_BOOL) == VLC_SUCCESS);

#ifndef LEGACY_JOURNAL
    const QString oldName = QStringLiteral("2026-04-03_02-01-00.log");
    const QString linkedName = QStringLiteral("2026-04-03_02-01-01.log");
    const QString other = dir.filePath(QStringLiteral("unrelated.log"));
    const QString outside = root.filePath(QStringLiteral("outside.log"));
    put(dir.filePath(oldName));
    put(other);
    put(outside);
    assert(QFile::link(outside, dir.filePath(linkedName)));
    setupVlcQtMessageHandler(VLC_OBJECT(intf));
#endif
    auto *journal = terrikon::Diagnostics::install(intf, app);
#ifndef LEGACY_JOURNAL
    assert(!journal->journalEnabled());
    assert(!dir.exists(oldName) && QFileInfo(dir.filePath(linkedName)).isSymLink());
    assert(QFile::exists(other) && QFile::exists(outside));
    assert(settings.value(QStringLiteral("Diagnostics/JournalFormat")).toInt() == 2);
    qWarning("fixture while disabled");
    assert(contents(dir).isEmpty());
    journal->setJournalEnabled(true);
    journal->mediaOpened(QUrl(QStringLiteral("https://fixtureUser:fixturePass@example.invalid/fixturePath?fixtureQuery#fixtureFragment")));
    qWarning("fixture warning https://fixtureUser:fixturePass@example.invalid/fixturePath?fixtureQuery#fixtureFragment");
    qWarning("Graphics device lost: fixtureTail");
#endif
    useInputs();
    const QByteArray log = contents(dir);
    assert(!log.contains("key ") && !log.contains("widgetFixture") && !log.contains("qz"));
#ifndef LEGACY_JOURNAL
    assert(log.contains("QLineEdit") && log.contains("TextInput"));
    assert(log.contains("media opened (https)") && log.contains("graphics device lost"));
    for (const auto *needle : {"fixtureUser", "fixturePass", "example.invalid", "fixturePath",
                              "fixtureQuery", "fixtureFragment", "fixtureTail"})
        assert(!log.contains(needle));
    journal->setJournalEnabled(false);
    journal->mediaOpened(QUrl(QStringLiteral("file:///fixturePrivatePath")));
    qWarning("another fixture while disabled");
    assert(contents(dir) == log);
    assert(journal->clearJournals() && contents(dir).isEmpty() && QFile::exists(other));
    journal->setJournalEnabled(true);
    journal->playerState(2, 1.);
    assert(!contents(dir).isEmpty());
    assert(journal->clearJournals() && contents(dir).isEmpty());
    journal->playerState(3, 2.);
    assert(contents(dir).contains("player paused"));

    // Moving the directory out of the way and replacing it by a link must
    // not cause the linked directory to be walked or changed.
    const QString moved = root.filePath(QStringLiteral("moved"));
    journal->setJournalEnabled(false);
    assert(QDir().rename(dir.path(), moved));
    assert(QFile::link(moved, dir.path()));
    const QString residual = QDir(moved).filePath(oldName);
    put(residual);
    assert(!journal->clearJournals() && QFile::exists(residual));
    assert(QFile::exists(QDir(moved).filePath(QStringLiteral("unrelated.log"))) && QFile::exists(outside));
    assert(QFile::remove(dir.path()) && QDir().rename(moved, dir.path()));

    journal->setJournalEnabled(true);
    delete journal;
    journal = terrikon::Diagnostics::install(intf, app);
    assert(journal->journalEnabled() && !dir.exists(oldName));
    journal->setJournalEnabled(false);
    cleanupVlcQtMessageHandler();
#endif
    delete journal;
    vlc_object_delete(intf);
    libvlc_InternalDestroy(vlc);
}
