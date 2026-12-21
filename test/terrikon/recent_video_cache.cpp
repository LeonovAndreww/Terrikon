#include "medialibrary/recent_video_cache.hpp"

#include <QCoreApplication>
#include <QTemporaryDir>

using terrikon::isEphemeralVideo;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QTemporaryDir home;
    Q_ASSERT(home.isValid());
    const QString root = home.filePath(QStringLiteral("Shell tmp"));
    const QStringList caches{root};
    const auto local = [&home](const QString &path) { return QUrl::fromLocalFile(home.filePath(path)); };

    const QUrl portableCopy = local(QStringLiteral("Shell tmp/phone/клип #1.mkv"));
    Q_ASSERT(isEphemeralVideo(QUrl::fromEncoded(portableCopy.toEncoded()), caches));
    Q_ASSERT(isEphemeralVideo(local(QStringLiteral("sHELL TMP/photo.mp4")), caches));
    Q_ASSERT(!isEphemeralVideo(local(QStringLiteral("Shell tmp-old/photo.mp4")), caches));
    Q_ASSERT(!isEphemeralVideo(local(QStringLiteral("Shell tmp/../saved/photo.mp4")), caches));
    Q_ASSERT(!isEphemeralVideo(QUrl::fromLocalFile(root), caches));
    Q_ASSERT(!isEphemeralVideo(portableCopy, {})); // native non-Windows history
    Q_ASSERT(!isEphemeralVideo(portableCopy, {QDir::rootPath()}));
    Q_ASSERT(!isEphemeralVideo(local(QStringLiteral("project/AppData/Local/Temp/sample.mp4")), caches));
    Q_ASSERT(!isEphemeralVideo(QUrl(QStringLiteral("https://example.invalid") + root + QStringLiteral("/sample.mp4")), caches));
    Q_ASSERT(!isEphemeralVideo(QUrl(QStringLiteral("smb://example.invalid/Windows/Temp/sample.mp4")), caches));
}
