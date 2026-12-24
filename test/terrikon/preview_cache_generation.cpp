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
    if (argc == 2) {
        auto lease = PreviewCacheGeneration::acquire(QString::fromUtf8(argv[1]));
        assert(lease);
        std::cout << lease->path().toStdString() << std::endl;
        std::string go;
        std::getline(std::cin,go);
        QFile sample(QDir(lease->path()).filePath(QStringLiteral("sample")));
        assert(sample.open(QIODevice::WriteOnly));
        assert(sample.write("old") == 3);
        return 0;
    }
    QTemporaryDir tmp;
    assert(tmp.isValid());
    const auto root = tmp.filePath("cache");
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
    assert(QFileInfo(QDir(old).filePath("sample")).isFile());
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
    assert(PreviewCacheGeneration::collect(idleRoot));
    assert(!QFileInfo::exists(idle));
    std::cout << "PASS: independent process lease, rotation, old write, later collection, independent profile\n";
}
