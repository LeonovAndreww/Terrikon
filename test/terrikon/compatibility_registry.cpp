#include "terrikon/compatibility.hpp"

#include <QCoreApplication>
#include <QSet>
#include <QTemporaryDir>
#include <cassert>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace terrikon;
    using Id = CompatibilityId;
    const QTemporaryDir folder;
    assert(folder.isValid());
    const auto profile = folder.filePath("test.ini");
    const QStringList both {QStringLiteral(TERRIKON_COMPAT_VBOX_ID),
                            QStringLiteral(TERRIKON_COMPAT_RASTER_ID)};

    QSet<QString> ids, options;
    for (const auto &rule : compatibilityRules)
    {
        ids.insert(QString::fromLatin1(rule.id));
        options.insert(QString::fromLatin1(rule.option));
    }
    assert(size_t(ids.size()) == compatibilityRules.size());
    assert(size_t(options.size()) == compatibilityRules.size());

    const auto &child = compatibilityRules[size_t(Id::Win7NativeChild)];
    assert(QByteArray(child.option) == "qt-win7-child-video" && child.restart && child.notify);
    const QString childId = QStringLiteral(TERRIKON_COMPAT_CHILD_ID);
    CompatibilityState first;
    {
        QSettings settings(profile, QSettings::IniFormat);
        assert(first.pendingNotices(settings).isEmpty());
        assert(first.setActive(Id::RegexpJit, true));
        assert(first.setActive(Id::WineDump, true));
        assert(first.pendingNotices(settings).isEmpty());
        assert(first.active(Id::RegexpJit) && first.active(Id::WineDump));
        assert(first.setActive(Id::VBoxGL, true));
        assert(!first.setActive(Id::VBoxGL, true));
        assert(first.setActive(Id::Win7Raster, true));
        assert(first.pendingNotices(settings) == both);
        assert(first.pendingNotices(settings) == both); // Not displayed yet.
        assert(first.setActive(Id::Win7NativeChild, true));
        assert(first.pendingNotices(settings) == QStringList(both + QStringList{childId}));
        assert(first.setActive(Id::Win7NativeChild, false));
        assert(first.pendingNotices(settings) == both); // Detached before the first frame.
        assert(first.setActive(Id::Win7NativeChild, true));
        first.markNoticeShown(settings, Id::Win7NativeChild);
        assert(first.pendingNotices(settings) == both);
        assert(first.setActive(Id::VBoxGL, false));
        assert(first.pendingNotices(settings) == both.mid(1));
        first.markNoticeShown(settings, Id::Win7Raster);
        assert(first.pendingNotices(settings).isEmpty());
        assert(first.setActive(Id::VBoxGL, true));
        assert(first.pendingNotices(settings) == both.mid(0, 1));
        first.markNoticeShown(settings, Id::VBoxGL);
        assert(first.setActive(Id::VBoxGL, false));
        assert(first.setActive(Id::VBoxGL, true));
        assert(first.pendingNotices(settings).isEmpty());
        settings.sync();
        assert(settings.status() == QSettings::NoError);
    }

    CompatibilityState restarted;
    QSettings settings(profile, QSettings::IniFormat);
    assert(restarted.setActive(Id::VBoxGL, true));
    assert(restarted.setActive(Id::Win7Raster, true));
    assert(restarted.pendingNotices(settings).isEmpty());
    assert(restarted.setActive(Id::Win7NativeChild, true));
    assert(restarted.pendingNotices(settings).isEmpty());
    QSettings other(folder.filePath("other.ini"), QSettings::IniFormat);
    assert(restarted.pendingNotices(other) == QStringList(both + QStringList{childId}));
    assert(restarted.setActive(Id::X11Egl, true));
    assert(restarted.pendingNotices(settings) == QStringList{QStringLiteral(TERRIKON_COMPAT_EGL_ID)});
    qInfo("Compatibility cohorts, settings-only rules and persisted per-profile IDs passed");
}
