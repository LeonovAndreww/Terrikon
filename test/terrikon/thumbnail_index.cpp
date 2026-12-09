#include "../../modules/gui/qt/terrikon/thumbnail_index.hpp"

#include <QTemporaryDir>
#include <cassert>

int main(int argc, char **argv)
{
    QTemporaryDir dir;
    assert(dir.isValid());
    const auto markSheet = [&dir](const QString &name) {
        QFile sheet(dir.filePath(name));
        assert(sheet.open(QIODevice::WriteOnly));
        assert(sheet.write("sheet") == 5);
    };
    markSheet(QStringLiteral("sheet-001.jpg"));
    assert(!terrikon::writeThumbnailIndex(dir.path(), {0., 1., 2.}, 2));
    markSheet(QStringLiteral("sheet-002.jpg"));
    assert(!terrikon::writeThumbnailIndex(dir.path(), {1., 0., 2.}, 2));
    const QVector<double> good{0., .125, 2.};
    assert(terrikon::writeThumbnailIndex(dir.path(), good, 2));
    assert(terrikon::readThumbnailIndex(dir.path(), 2) == good);
    assert(QFile::remove(dir.filePath(QStringLiteral("sheet-002.jpg"))));
    assert(terrikon::readThumbnailIndex(dir.path(), 2).isEmpty());

    if (argc == 2)
    {
        const QString fixture = QString::fromLocal8Bit(argv[1]);
        QVector<double> times;
        for (int i = 0; i < 16; ++i)
            times.push_back(5. * (i + 0.5) / 16.);
        assert(terrikon::writeThumbnailIndex(fixture, times, 64));
        assert(terrikon::readThumbnailIndex(fixture, 64) == times);
    }
}
