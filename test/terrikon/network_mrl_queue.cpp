/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "playlist/queue_snapshot.hpp"
#include "util/model_recovery_snapshot.hpp"
#include <vlc_input_item.h>
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cassert>

extern "C" {
libvlc_int_t *libvlc_InternalCreate();
int libvlc_InternalInit(libvlc_int_t *, int, const char *[]);
void libvlc_InternalCleanup(libvlc_int_t *);
void libvlc_InternalDestroy(libvlc_int_t *);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    assert(dir.isValid());
    const auto snapshot = dir.filePath(QStringLiteral("queue.json"));
    auto *vlc = libvlc_InternalCreate();
    assert(vlc);
    const char *args[] = {"--ignore-config", "--no-media-library", "--aout=adummy"};
    assert(libvlc_InternalInit(vlc, 3, args) == VLC_SUCCESS);
    auto *obj = VLC_OBJECT(vlc);
    auto *playlist = vlc_playlist_New(obj, VLC_PLAYLIST_PREPARSING_DISABLED, 1, 0);
    assert(playlist);

    const QList<QByteArray> mrls = {
        "udp/ts://@:1234", "http/ts://example.invalid/stream?x=a%2Fb",
        "https/ts://example.invalid/video?x=1+2", "smb://example.invalid/share/movie.mkv"
    };
    vlc_playlist_Lock(playlist);
    for (const auto &mrl : mrls)
    {
        auto *media = input_item_New(mrl.constData(), nullptr);
        assert(media && vlc_playlist_AppendOne(playlist, media) == VLC_SUCCESS);
        input_item_Release(media);
    }
    // A local file with a forced demux must not gain a new recovery path.
    auto *self = input_item_New("file/ts:///tmp/ignored", nullptr);
    assert(self && vlc_playlist_AppendOne(playlist, self) == VLC_SUCCESS);
    input_item_Release(self);
    vlc_playlist_Unlock(playlist);
    assert(recovery::saveSnapshot(snapshot, [&](const QString &stage) {
        return recovery::saveQueue(playlist, stage, snapshot) == VLC_SUCCESS;
    }));
    QFile file(snapshot);
    assert(file.open(QIODevice::ReadOnly));
    const auto entries = recovery::readEntries(file.readAll());
    file.close();
    assert(entries.size() == mrls.size());
    vlc_playlist_Lock(playlist);
    vlc_playlist_Clear(playlist);
    vlc_playlist_Unlock(playlist);
    assert(recovery::restoreQueue(obj, playlist, snapshot, snapshot));
    vlc_playlist_Lock(playlist);
    assert(vlc_playlist_Count(playlist) == size_t(mrls.size()));
    for (qsizetype i = 0; i < mrls.size(); ++i)
        assert(QByteArray(vlc_playlist_item_GetMedia(vlc_playlist_Get(playlist, i))->psz_uri) == mrls[i]);
    vlc_playlist_Unlock(playlist);
    vlc_playlist_Delete(playlist);
    libvlc_InternalCleanup(vlc);
    libvlc_InternalDestroy(vlc);
    qInfo("Real queue save/restore kept all network TS MRLs byte-exact: PASS");
}
