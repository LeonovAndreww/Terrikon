#include "../../modules/gui/qt/terrikon/preview_cache_generation.hpp"
#include <QCoreApplication>
#include <QProcess>
#include <QTemporaryDir>
#include <cassert>
#include <iostream>
using terrikon::PreviewCacheGeneration;
int main(int argc,char **argv)
{
    QCoreApplication app(argc,argv);
    if (argc == 3) {
        QLockFile collector(QString::fromUtf8(argv[2]));
        collector.setStaleLockTime(0);
        assert(collector.tryLock());
        std::cout << "ready" << std::endl;
        std::string go;
        std::getline(std::cin, go);
        return 0;
    }
    if (argc == 2) {
        auto lease = PreviewCacheGeneration::acquire(QString::fromUtf8(argv[1]));
        assert(lease);
        std::cout << lease->path().toStdString() << std::endl;
        std::string go;
        std::getline(std::cin,go);
        QDir generation(lease->path());
        assert(generation.mkpath("waveforms-v2/0123456789abcdef"));
        QFile sample(generation.filePath(QStringLiteral("waveforms-v2/0123456789abcdef/track-0.f32")));
        assert(sample.open(QIODevice::WriteOnly));
        assert(sample.write("old") == 3);
        return 0;
    }
    QTemporaryDir tmp;
    assert(tmp.isValid());
    const auto root = tmp.filePath("cache");
    // External cache cleanup must not leave a permanently dead marker.
    const auto repairRoot = tmp.filePath("repair");
    QString removed;
    {
        auto first = PreviewCacheGeneration::acquire(repairRoot);
        assert(first);
        removed = first->path();
    }
    assert(QDir(removed).removeRecursively());
    auto repaired = PreviewCacheGeneration::acquire(repairRoot);
    assert(repaired && repaired->path() != removed);
    const auto good = repaired->path();
    repaired.reset();
    QFile corrupt(QDir(repairRoot).filePath("current"));
    assert(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
    assert(corrupt.write("broken-marker") == 13);
    corrupt.close();
    repaired = PreviewCacheGeneration::acquire(repairRoot);
    assert(repaired && repaired->path() != good);
    assert(QFileInfo(good).isDir()); // No deletion by acquisition.
    const auto obstruction = tmp.filePath("marker-directory");
    assert(QDir().mkpath(obstruction + "/current"));
    assert(!PreviewCacheGeneration::acquire(obstruction));
    const auto linked = tmp.filePath("marker-link");
    assert(QDir().mkpath(linked));
    QFile target(tmp.filePath("outside-marker"));
    assert(target.open(QIODevice::WriteOnly));
    assert(target.write("keep") == 4);
    target.close();
#ifndef Q_OS_WIN
    assert(QFile::link(target.fileName(), QDir(linked).filePath("current")));
    assert(!PreviewCacheGeneration::acquire(linked));
    assert(target.open(QIODevice::ReadOnly) && target.readAll() == "keep");
    target.close();
#endif
    const auto retiredRoot = tmp.filePath("retired-cache");
    auto currentLease = PreviewCacheGeneration::acquire(retiredRoot);
    assert(currentLease);
    const auto retired = QDir(retiredRoot).filePath("retired-12345678-1234-1234-1234-123456789abc");
    const auto unknownRetired = QDir(retiredRoot).filePath("retired-22345678-1234-1234-1234-123456789abc");
    assert(QDir().mkpath(retired + "/thumbnails-v2/0123456789abcdef/key"));
    assert(QDir().mkpath(unknownRetired));
    QFile unknownFile(unknownRetired + "/keep.txt");
    assert(unknownFile.open(QIODevice::WriteOnly));
    unknownFile.write("unknown"); unknownFile.close();
    QProcess collector;
    collector.start(app.applicationFilePath(), {"--collector", retired + ".lock"});
    assert(collector.waitForStarted() && collector.waitForReadyRead());
    bool pendingRetired = false;
    assert(PreviewCacheGeneration::collect(retiredRoot, &pendingRetired) && pendingRetired);
    assert(QFileInfo(retired).isDir());
    collector.kill();
    assert(collector.waitForFinished());
    assert(PreviewCacheGeneration::collect(retiredRoot, &pendingRetired) && pendingRetired);
    assert(!QFileInfo::exists(retired));
    assert(QFileInfo(unknownRetired + "/keep.txt").isFile());
    assert(!PreviewCacheGeneration::acquire(QString()));
    assert(!PreviewCacheGeneration::rotate(QString()));
    const auto unknown = QDir(root).filePath("do-not-touch");
    assert(QDir().mkpath(unknown));
    const auto legacy = tmp.filePath("cache/thumbnails-v2");
    assert(QDir().mkpath(legacy));
    QProcess process;
    process.start(app.applicationFilePath(),{root});
    assert(process.waitForStarted() && process.waitForReadyRead());
    const auto old = QString::fromUtf8(process.readLine()).trimmed();
    assert(QFileInfo(old).isDir());
    assert(PreviewCacheGeneration::rotate(root));
    auto active = PreviewCacheGeneration::acquire(root);
    assert(active && active->path() != old);
    assert(PreviewCacheGeneration::collect(root));
    assert(QFileInfo(old).isDir());
    assert(process.write("go\n") == 3);
    assert(process.waitForFinished() && process.exitCode()==0);
    assert(QFileInfo(QDir(old).filePath("waveforms-v2/0123456789abcdef/track-0.f32")).isFile());
    assert(PreviewCacheGeneration::collect(root));
    assert(!QFileInfo::exists(old));
    assert(QFileInfo(active->path()).isDir());
    QProcess crash;
    crash.start(app.applicationFilePath(),{root});
    assert(crash.waitForStarted() && crash.waitForReadyRead());
    const auto lost = QString::fromUtf8(crash.readLine()).trimmed();
    assert(lost == active->path());
    crash.kill();
    assert(crash.waitForFinished());
    const auto former = active->path();
    assert(PreviewCacheGeneration::rotate(root));
    assert(PreviewCacheGeneration::collect(root));
    assert(QFileInfo(former).isDir());
    active.reset();
    assert(PreviewCacheGeneration::collect(root));
    assert(!QFileInfo::exists(former));
    assert(QDir().mkpath(tmp.filePath("other-profile")));
    auto other=PreviewCacheGeneration::acquire(tmp.filePath("other-profile"));
    assert(other && PreviewCacheGeneration::rotate(root) && PreviewCacheGeneration::collect(root));
    assert(QFileInfo(other->path()).isDir());
    assert(QFileInfo(unknown).isDir());
    assert(QFileInfo(legacy).isDir());
    const auto leases = PreviewCacheGeneration::acquire(root);
    assert(leases);
    QDir current(leases->path());
    for (const QString &kind : {QStringLiteral("waveforms-v2"), QStringLiteral("thumbnails-v2")})
    {
        for (int i = 0; i < 5; ++i)
            assert(current.mkpath(kind + QStringLiteral("/%1").arg(i, 16, 16, QLatin1Char('0'))));
        assert(current.mkpath(kind + QStringLiteral("/unrelated")));
        assert(current.mkpath(kind + QStringLiteral("/0000000000000000/staging-local")));
    }
    assert(PreviewCacheGeneration::prune(root, "waveforms-v2", "ffffffffffffffff", 2, 2));
    assert(QDir(current.filePath("waveforms-v2")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 6);
    // Use another root so the lease test above need not release a const pointer.
    const auto idleRoot = tmp.filePath("idle");
    QString idle;
    {
        auto seed = PreviewCacheGeneration::acquire(idleRoot);
        assert(seed);
        idle = seed->path();
        QDir dir(idle);
        for (int i = 0; i < 5; ++i)
            assert(dir.mkpath(QStringLiteral("thumbnails-v2/%1").arg(i, 16, 16, QLatin1Char('0'))));
        assert(dir.mkpath("thumbnails-v2/0000000000000000/staging-local"));
        assert(dir.mkpath("thumbnails-v2/unrelated"));
    }
    assert(PreviewCacheGeneration::prune(idleRoot, "thumbnails-v2", "0000000000000001", 2, 2));
    QDir idleEntries(QDir(idle).filePath("thumbnails-v2"));
    assert(idleEntries.entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 3);
    assert(idleEntries.exists("0000000000000001"));
    assert(idleEntries.exists("unrelated") && idleEntries.exists("0000000000000000/staging-local"));
    // An old orphaned staging directory may still be owned by a child
    // process even though the Qt player itself has stopped.
    assert(PreviewCacheGeneration::rotate(idleRoot));
    assert(PreviewCacheGeneration::collect(idleRoot));
    assert(idleEntries.exists("0000000000000000/staging-local"));
    assert(idleEntries.rmdir("0000000000000000/staging-local"));
    // Unknown child directories no longer disappear as collateral cleanup.
    assert(PreviewCacheGeneration::collect(idleRoot));
    assert(idleEntries.exists("unrelated"));
    assert(idleEntries.rmdir("unrelated"));
    assert(PreviewCacheGeneration::collect(idleRoot));
    assert(!QFileInfo::exists(idle));

    // The child owns an unfinished stage even after the player's generation
    // lease is gone. Only confirmed child exit permits physical collection.
    const auto orphanRoot = tmp.filePath("orphan");
    QString orphan;
    {
        auto generation = PreviewCacheGeneration::acquire(orphanRoot);
        assert(generation);
        orphan = generation->path();
        assert(QDir(orphan).mkpath("thumbnails-v2/0123456789abcdef/staging-child"));
    }
    const QString stage = QDir(orphan).filePath("thumbnails-v2/0123456789abcdef/staging-child");
    assert(!terrikon::preview_stage_producer::inactive(stage)); // old unmarked stage
    assert(terrikon::preview_stage_producer::starting(stage));
    assert(!terrikon::preview_stage_producer::inactive(stage));
    QProcess helper;
    helper.start(app.applicationFilePath(), {root});
    assert(helper.waitForStarted() && helper.waitForReadyRead());
    assert(terrikon::preview_stage_producer::started(stage, helper.processId()));
    assert(!terrikon::preview_stage_producer::inactive(stage));
    assert(terrikon::preview_stage_producer::status(stage) == terrikon::preview_stage_producer::StageStatus::Active);
    // Synthetic PID-reuse case: the numeric PID is live but the recorded
    // creation identity is another incarnation. No PID-only decision.
    const auto identity = terrikon::preview_stage_producer::identify(helper.processId());
    assert(terrikon::preview_stage_producer::write(stage, {
        {"state", "running"}, {"pid", QString::number(helper.processId())},
        {"birth", QString(identity.birth + QStringLiteral("0"))}, {"machine", terrikon::preview_stage_producer::machine()},
        {"boot", terrikon::preview_stage_producer::boot()}, {"namespace", terrikon::preview_stage_producer::pidNamespace()}
    }));
    assert(terrikon::preview_stage_producer::inactive(stage));
    assert(terrikon::preview_stage_producer::starting(stage)); // next quick batch invalidates old identity
    assert(!terrikon::preview_stage_producer::inactive(stage));
    assert(terrikon::preview_stage_producer::started(stage, helper.processId()));
    assert(PreviewCacheGeneration::rotate(orphanRoot));
    bool pending = false;
    assert(PreviewCacheGeneration::collectStatus(orphanRoot) == PreviewCacheGeneration::CleanupStatus::Deferred);
    assert(PreviewCacheGeneration::collect(orphanRoot, &pending) && pending);
    assert(QFileInfo(stage).isDir());
    assert(helper.write("go\n") == 3 && helper.waitForFinished() && helper.exitCode() == 0);
    assert(terrikon::preview_stage_producer::inactive(stage));
    assert(PreviewCacheGeneration::collectStatus(orphanRoot) == PreviewCacheGeneration::CleanupStatus::Complete);
    assert(PreviewCacheGeneration::collect(orphanRoot, &pending) && !pending);
    assert(!QFileInfo::exists(orphan));
    // A collection of tiny old previews should no longer churn at 32.
    const auto smallRoot = tmp.filePath("small-previews");
    QString small;
    {
        auto lease = PreviewCacheGeneration::acquire(smallRoot);
        assert(lease);
        small = lease->path();
        for (int i = 0; i < 40; ++i)
            assert(QDir(small).mkpath(QStringLiteral("thumbnails-v2/%1").arg(i, 16, 16, QLatin1Char('0'))));
    }
    assert(PreviewCacheGeneration::prune(smallRoot, "thumbnails-v2", "0000000000000001"));
    assert(QDir(QDir(small).filePath("thumbnails-v2")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 40);

    // Count is below its ceiling, but the actual generated bytes are over
    // budget. Reuse the oldest-created entry, preserve the requested key,
    // and evict the least recently accessed other entry.
    const auto budgetRoot = tmp.filePath("byte-budget");
    QString budget;
    {
        auto lease = PreviewCacheGeneration::acquire(budgetRoot);
        assert(lease);
        budget = lease->path();
        for (int i = 0; i < 3; ++i)
        {
            const QString entry = QStringLiteral("waveforms-v2/%1").arg(i, 16, 16, QLatin1Char('0'));
            assert(QDir(budget).mkpath(entry));
            const QDir dir(QDir(budget).filePath(entry));
            QFile data(dir.filePath("track-0.f32"));
            assert(data.open(QIODevice::WriteOnly));
            assert(data.write("12345678") == 8);
            data.close();
            QFile stamp(dir.filePath("last-used"));
            assert(stamp.open(QIODevice::ReadWrite));
            assert(stamp.setFileTime(QDateTime::currentDateTimeUtc().addSecs(-3600 + i * 60),
                                     QFileDevice::FileModificationTime));
        }
        assert(PreviewCacheGeneration::touch(QDir(budget).filePath("waveforms-v2/0000000000000000")));
        // Busy generation is not pruned even when over the byte budget.
        assert(PreviewCacheGeneration::prune(budgetRoot, "waveforms-v2", "0000000000000001",
                                              256, 512, 16, 1024));
        assert(QDir(budget).exists("waveforms-v2/0000000000000002"));
    }
    assert(PreviewCacheGeneration::prune(budgetRoot, "waveforms-v2", "0000000000000001",
                                          256, 512, 16, 1024));
    assert(QDir(budget).exists("waveforms-v2/0000000000000000"));
    assert(QDir(budget).exists("waveforms-v2/0000000000000001"));
    assert(!QDir(budget).exists("waveforms-v2/0000000000000002"));
    assert(QDir(budget).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 1);
    std::cout << "PASS: independent process lease, rotation, old write, later collection, independent profile, access and byte budgets\n";
}
