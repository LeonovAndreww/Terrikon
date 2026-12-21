#include "../../modules/gui/qt/terrikon/folder_tree.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QTemporaryDir>

#include <cassert>
#include <future>

using terrikon::folderIdentity;
using terrikon::mediaPathIdentity;
using terrikon::parentFolderIdentity;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    assert(temp.isValid());
    const QDir dir(temp.path());
    const auto url = [&dir](const QString &path) {
        return QUrl::fromLocalFile(dir.filePath(path));
    };

#ifndef _WIN32
    for (const QString &folder : {QStringLiteral("Case"), QStringLiteral("case")})
    {
        assert(dir.mkdir(folder)); // Run on a case-sensitive filesystem.
        for (const QString &video : {QStringLiteral("A.mp4"), QStringLiteral("a.mp4")})
        {
            QFile file(dir.filePath(folder + QLatin1Char('/') + video));
            assert(file.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        }
    }
    const auto upper = folderIdentity(url(QStringLiteral("Case")));
    const auto lower = folderIdentity(url(QStringLiteral("case")));
    QHash<QString, int> folders{{upper, 7}, {lower, 8}};
    assert(folders.size() == 2);
    assert(folders.value(parentFolderIdentity(url(QStringLiteral("Case/A.mp4")))) == 7);
    assert(folders.value(parentFolderIdentity(url(QStringLiteral("case/A.mp4")))) == 8);
    assert(mediaPathIdentity(url(QStringLiteral("Case/A.mp4")))
           != mediaPathIdentity(url(QStringLiteral("Case/a.mp4"))));
    assert(parentFolderIdentity(url(QStringLiteral("Case/"))) == folderIdentity(url(QString())));
#else
    const auto upper = QUrl(QStringLiteral("file:///C:%5CUsers%5CTest%5CCase"));
    const auto lower = QUrl(QStringLiteral("file:///c:/users/test/case"));
    assert(folderIdentity(upper) == folderIdentity(lower));
    assert(parentFolderIdentity(QUrl(QStringLiteral("file:///C:%5CUsers%5CTest%5CCase%5CA.mp4")))
           == folderIdentity(lower));
    assert(parentFolderIdentity(QUrl(QStringLiteral("file:///C:/"))).isEmpty());
#endif

    const auto apostrophe = url(QStringLiteral("O'Brien"));
    assert(folderIdentity(apostrophe) == folderIdentity(QUrl(
        apostrophe.toString(QUrl::FullyEncoded).replace(QLatin1Char('\''), QStringLiteral("%27")))));
    const QUrl escaped(QStringLiteral("smb://filehost/share/A%2FB/video.mp4"));
    assert(parentFolderIdentity(escaped) == QStringLiteral("smb://filehost/share/A%2FB/"));
    assert(parentFolderIdentity(escaped) != folderIdentity(QUrl(QStringLiteral("smb://filehost/share/A/B"))));
    assert(folderIdentity(QUrl(QStringLiteral("smb://filehost/Share/")))
           != folderIdentity(QUrl(QStringLiteral("smb://filehost/share/"))));

    // Independent owners can expose the same numeric folder ID for
    // different paths. A second model for one owner reuses its snapshot.
    terrikon::FolderSnapshotCache<QHash<int, QString>> first, second;
    const auto snapshot = [](const QString &path) {
        return std::make_shared<QHash<int, QString>>(QHash<int, QString>{{7, path}});
    };
    const auto firstPath = folderIdentity(url(QStringLiteral("First")));
    const auto secondPath = folderIdentity(url(QStringLiteral("Second")));
    auto original = first.get([&] { return snapshot(firstPath); });
    assert(first.get([&] { return snapshot(secondPath); }) == original);
    assert(second.get([&] { return snapshot(secondPath); })->value(7) == secondPath);

    first.invalidate();
    std::promise<void> building, releaseBuild;
    auto release = releaseBuild.get_future();
    auto stale = std::async(std::launch::async, [&] {
        return first.get([&] {
            building.set_value();
            release.wait();
            return snapshot(firstPath);
        });
    });
    building.get_future().wait();
    first.invalidate();
    auto replacement = first.get([&] { return snapshot(secondPath); });
    releaseBuild.set_value();
    assert(stale.get() == replacement);
    first.invalidate();
    int builds = 0;
    auto fresh = first.get([&] {
        if (++builds == 1)
        {
            first.invalidate();
            return snapshot(firstPath);
        }
        return snapshot(secondPath);
    });
    assert(builds == 2 && fresh->value(7) == secondPath);
    // A scan can invalidate both builds. Return the second result to the
    // caller without publishing it, then let a later stable read cache.
    first.invalidate();
    int duringScan = 0;
    const auto uncached = first.get([&] {
        assert(++duringScan <= 2);
        first.invalidate();
        return snapshot(duringScan == 1 ? firstPath : secondPath);
    });
    assert(duringScan == 2 && uncached->value(7) == secondPath);
    const auto afterScan = first.get([&] {
        ++duringScan;
        return snapshot(firstPath);
    });
    assert(duringScan == 3 && afterScan != uncached && afterScan->value(7) == firstPath);
    assert(first.get([&] { return snapshot(secondPath); }) == afterScan);

    assert(original->value(7) == firstPath);
    assert(second.get([&] { return snapshot(firstPath); })->value(7) == secondPath);
}
