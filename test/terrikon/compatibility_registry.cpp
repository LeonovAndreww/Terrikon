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

    QSet<QString> ids, options;
    for (const auto &rule : compatibilityRules)
    {
        ids.insert(QString::fromLatin1(rule.id));
        options.insert(QString::fromLatin1(rule.option));
    }
    assert(size_t(ids.size()) == compatibilityRules.size());
    assert(size_t(options.size()) == compatibilityRules.size());

    CompatibilityState first;
    {
        QSettings settings(profile, QSettings::IniFormat);
        assert(first.nextNotice(settings) == Id::Count);
        assert(first.setActive(Id::VBoxGL, true));
        assert(!first.setActive(Id::VBoxGL, true));
        assert(first.setActive(Id::Win7Raster, true));
        assert(first.setActive(Id::VBoxGL, false));
        assert(first.nextNotice(settings) == Id::Win7Raster);
        assert(first.nextNotice(settings) == Id::Win7Raster); // not shown yet
        first.markNoticeShown(settings, Id::Win7Raster);
        assert(first.nextNotice(settings) == Id::Count);
        assert(first.setActive(Id::VBoxGL, true));
        assert(first.nextNotice(settings) == Id::VBoxGL);
        first.markNoticeShown(settings, Id::VBoxGL);
        assert(first.setActive(Id::VBoxGL, false));
        assert(first.setActive(Id::VBoxGL, true));
        assert(first.nextNotice(settings) == Id::Count);
        settings.sync();
        assert(settings.status() == QSettings::NoError);
    }

    CompatibilityState restarted;
    QSettings settings(profile, QSettings::IniFormat);
    assert(restarted.setActive(Id::VBoxGL, true));
    assert(restarted.setActive(Id::Win7Raster, true));
    assert(restarted.nextNotice(settings) == Id::Count);
    assert(restarted.setActive(Id::WineDump, true));
    assert(restarted.nextNotice(settings) == Id::WineDump);
    qInfo("Compatibility IDs, active/inactive state and persisted notice dedup passed");
}
