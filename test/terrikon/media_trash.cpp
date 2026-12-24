// Only temporary dummy files are used by this fixture.
#include "terrikon/media_trash.hpp"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QVector>
#include <cstdlib>
#include <algorithm>

static void require(bool ok)
{
    if (!ok)
        std::abort();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir(qEnvironmentVariable("HOME") + "/media-trash-XXXXXX");
    require(dir.isValid());
    const auto makeFile = [&](const QString &name) {
        QFile f(dir.filePath(name));
        require(f.open(QIODevice::WriteOnly));
        require(f.write("fixture", 7) == 7);
        f.close();
        return QUrl::fromLocalFile(f.fileName()).toString(QUrl::FullyEncoded);
    };
    struct Row { int id; QString mrl; };
    QVector<Row> rows{{1, makeFile("selected <name>.mkv")}, {2, makeFile("other.mkv")}};
    const Row confirmed = rows[0];
    rows.prepend(Row{3, makeFile("new first.mkv")});
    const QString selectedPath = terrikon::trashableMediaPath(confirmed.mrl);
    const QString newPath = terrikon::trashableMediaPath(rows[0].mrl);
    const QString otherPath = terrikon::trashableMediaPath(rows[2].mrl);

    using terrikon::MediaTrashResult;
    require(terrikon::moveConfirmedMediaToTrash(confirmed.mrl, rows[0].mrl)
            == MediaTrashResult::Changed);
    require(QFile::exists(selectedPath) && QFile::exists(newPath));
    const auto current = std::find_if(rows.cbegin(), rows.cend(),
        [&](const Row &row) { return row.id == confirmed.id; });
    require(current != rows.cend());
    require(terrikon::moveConfirmedMediaToTrash(confirmed.mrl, current->mrl)
            == MediaTrashResult::Moved);
    require(!QFile::exists(selectedPath));
    require(QFile::exists(newPath) && QFile::exists(otherPath));
#ifdef Q_OS_LINUX
    QFile trashed(qEnvironmentVariable("XDG_DATA_HOME")
                  + "/Trash/files/selected <name>.mkv");
    require(trashed.open(QIODevice::ReadOnly) && trashed.readAll() == "fixture");
#endif
    require(terrikon::moveConfirmedMediaToTrash(confirmed.mrl, current->mrl)
            == MediaTrashResult::Changed);
    require(terrikon::trashableMediaPath("https://example.org/video").isEmpty());
    require(terrikon::trashableMediaPath("file:relative.mkv").isEmpty());
    require(terrikon::moveConfirmedMediaToTrash(
                QUrl::fromLocalFile(dir.path()).toString(),
                QUrl::fromLocalFile(dir.path()).toString()) == MediaTrashResult::Changed);
}
