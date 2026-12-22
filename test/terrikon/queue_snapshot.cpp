#include "playlist/queue_snapshot.hpp"
#include "playlist/network_prefetch.hpp"
#include "terrikon/folder_queue_policy.hpp"
#include "util/model_recovery_snapshot.hpp"

#include <vlc_input_item.h>
#include <vlc_player.h>

#include <QCoreApplication>
#include <QTemporaryDir>
#include <cassert>
#include <thread>

extern "C" {
libvlc_int_t *libvlc_InternalCreate();
int libvlc_InternalInit(libvlc_int_t *, int, const char *[]);
void libvlc_InternalCleanup(libvlc_int_t *);
void libvlc_InternalDestroy(libvlc_int_t *);
}

static void put(const QString &path, const QByteArray &data)
{
    QFile file(path);
    assert(file.open(QIODevice::WriteOnly));
    assert(file.write(data) == data.size());
}

static QByteArray read(const QString &path)
{
    QFile file(path);
    assert(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

static constexpr char legacyUri[] = "https://example.invalid/media?x=1%26y";
static constexpr char exactUri[] = "https://example.invalid/%41%2fclip?x=%32%26y";

static void check(vlc_playlist_t *list, bool restoredLegacy)
{
    vlc_playlist_Lock(list);
    assert(vlc_playlist_Count(list) == 3);
    assert(vlc_player_GetState(vlc_playlist_GetPlayer(list)) == VLC_PLAYER_STATE_STOPPED);
    auto *first = vlc_playlist_item_GetMedia(vlc_playlist_Get(list, 0));
    const auto expected = QUrl::fromLocalFile(QStringLiteral("C:/media/file #1.wav"));
    assert(QUrl::fromEncoded(first->psz_uri).toLocalFile() == expected.toLocalFile());
    assert(QByteArray(first->psz_name) == (restoredLegacy ? "Drive title" : "name - title, exact"));
    vlc_mutex_lock(&first->lock);
    assert(first->i_options == 2);
    assert(QByteArray(first->ppsz_options[0]) == "start-time=12");
    assert(QByteArray(first->ppsz_options[1]) == "audio-track=2");
    assert(!(first->optflagv[0] & VLC_INPUT_OPTION_TRUSTED));
    assert(!(first->optflagv[1] & VLC_INPUT_OPTION_TRUSTED));
    vlc_mutex_unlock(&first->lock);
    auto *second = vlc_playlist_item_GetMedia(vlc_playlist_Get(list, 1));
    assert(QByteArray(second->psz_uri) == "file://my-server/share/movie.wav");
    auto *third = vlc_playlist_item_GetMedia(vlc_playlist_Get(list, 2));
    assert(QByteArray(third->psz_uri) == (restoredLegacy ? legacyUri : exactUri));
    vlc_playlist_Unlock(list);
}

static void checkRestoreDoesNotExpand(QCoreApplication &app, vlc_object_t *obj,
                                      vlc_playlist_t *playlist, const QString &snapshot,
                                      const QByteArray &mrl)
{
    struct Observed
    {
        QObject *receiver;
        unsigned notifications = 0;
        unsigned queuedExpansions = 0;
    } observed{&app};
    const auto callbacks = [] {
        vlc_playlist_callbacks cbs{};
        cbs.on_items_added = [](vlc_playlist_t *list, size_t,
                                vlc_playlist_item_t *const *, size_t count, void *opaque) {
            auto &state = *static_cast<Observed *>(opaque);
            ++state.notifications;
            if (terrikon::canExpandFolderQueue(list, count))
                QMetaObject::invokeMethod(state.receiver, [&state] {
                    ++state.queuedExpansions;
                }, Qt::QueuedConnection);
        };
        return cbs;
    }();

    vlc_playlist_Lock(playlist);
    auto *listener = vlc_playlist_AddListener(playlist, &callbacks, &observed, false);
    vlc_playlist_Unlock(playlist);
    assert(listener);
    put(snapshot, "#EXTM3U\n" + mrl + "\n");
    assert(recovery::restoreQueue(obj, playlist, snapshot, snapshot));
    QCoreApplication::sendPostedEvents(&app);
    assert(observed.notifications == 1 && observed.queuedExpansions == 0);

    auto *second = vlc_playlist_New(obj, VLC_PLAYLIST_PREPARSING_DISABLED, 1, 0);
    assert(second);
    {
        const terrikon::LibraryAppend outer(playlist);
        assert(terrikon::LibraryAppend::active(playlist));
        assert(!terrikon::LibraryAppend::active(second));
        {
            const terrikon::LibraryAppend nested(playlist);
            assert(terrikon::LibraryAppend::active(playlist));
        }
        {
            const terrikon::LibraryAppend sameOwner(second);
            assert(terrikon::LibraryAppend::active(second));
            assert(terrikon::LibraryAppend::active(playlist));
        }
        assert(!terrikon::LibraryAppend::active(second));
        assert(terrikon::LibraryAppend::active(playlist));
        std::thread other([&] {
            assert(!terrikon::LibraryAppend::active(playlist));
            const terrikon::LibraryAppend independent(second);
            assert(terrikon::LibraryAppend::active(second));
            assert(!terrikon::LibraryAppend::active(playlist));
            vlc_playlist_Lock(playlist);
            assert(vlc_playlist_Count(playlist) == 1);
            assert(vlc_player_GetState(vlc_playlist_GetPlayer(playlist)) == VLC_PLAYER_STATE_STOPPED);
            vlc_playlist_Clear(playlist);
            auto *manual = input_item_New(mrl.constData(), nullptr);
            assert(manual);
            assert(vlc_playlist_AppendOne(playlist, manual) == VLC_SUCCESS);
            input_item_Release(manual);
            vlc_playlist_RemoveListener(playlist, listener);
            vlc_playlist_Clear(playlist);
            vlc_playlist_Unlock(playlist);
        });
        other.join();
        assert(terrikon::LibraryAppend::active(playlist));
        assert(!terrikon::LibraryAppend::active(second));
    }
    assert(!terrikon::LibraryAppend::active(playlist));
    vlc_playlist_Delete(second);
    QCoreApplication::sendPostedEvents(&app);
    assert(observed.notifications == 2 && observed.queuedExpansions == 1);
    QFile::remove(snapshot);
}

static void checkPrefetchPolicy(vlc_object_t *obj, vlc_playlist_t *playlist,
                                const QString &snapshot)
{
    unsigned driveLookups = 0;
    const auto mapped = [&driveLookups](char letter) {
        ++driveLookups;
        return letter == 'Z';
    };
    assert(terrikon::isNetworkDrivePath(R"(\\example.invalid\share\movie.wav)", mapped));
    assert(terrikon::isNetworkDrivePath(R"(\\?\UNC\example.invalid\share\movie.wav)", mapped));
    assert(!terrikon::isNetworkDrivePath(R"(\\example.invalid)", mapped));
    assert(!terrikon::isNetworkDrivePath(R"(\\.\NUL)", mapped));
    assert(driveLookups == 0);
    assert(terrikon::isNetworkDrivePath(R"(Z:\movie.wav)", mapped));
    assert(!terrikon::isNetworkDrivePath(R"(C:\movie.wav)", mapped));
    assert(!terrikon::isNetworkDrivePath(R"(\\?\C:\movie.wav)", mapped));
    assert(driveLookups == 3);

    constexpr auto prefetch = VLC_INPUT_OPTION_TERRIKON_NETWORK_PREFETCH;
    constexpr auto trusted = VLC_INPUT_OPTION_TRUSTED;
    auto *item = input_item_New("file://example.invalid/share/movie.wav", "Network media");
    assert(item);
    assert(input_item_AddOption(item, ":stream-filter=prefetch", 0) == VLC_SUCCESS);
    assert(input_item_AddOption(item, "prefetch-buffer-size=49152", 0) == VLC_SUCCESS);
    assert(input_item_AddOption(item, "start-time=4", 0) == VLC_SUCCESS);
    terrikon::addNetworkPrefetchOptions(item, false, true, true);
    terrikon::addNetworkPrefetchOptions(item, true, false, true);
    assert(item->i_options == 3);
    terrikon::addNetworkPrefetchOptions(item, true, true, true);
    terrikon::addNetworkPrefetchOptions(item, true, true, true); // no duplicates
    assert(item->i_options == 4 && item->optflagv[0] == 0 && item->optflagv[1] == 0);
    assert(QByteArray(item->ppsz_options[3]) == ":stream-filter=prefetch");
    assert(item->optflagv[3] == (prefetch | trusted));

    auto *copy = input_item_Copy(item);
    assert(copy && copy->optflagv[3] == (prefetch | trusted));
    input_item_Release(item);
    vlc_playlist_Lock(playlist);
    assert(vlc_playlist_AppendOne(playlist, copy) == VLC_SUCCESS);
    vlc_playlist_Unlock(playlist);
    input_item_Release(copy);
    assert(recovery::saveSnapshot(snapshot, [&](const QString &stage) {
        return recovery::saveQueue(playlist, stage, snapshot) == VLC_SUCCESS;
    }));
    const auto entries = recovery::readEntries(read(snapshot));
    const auto options = entries[0].toObject().value("options").toArray();
    assert(options == QJsonArray({":stream-filter=prefetch", "prefetch-buffer-size=49152", "start-time=4"}));
    vlc_playlist_Lock(playlist);
    vlc_playlist_Clear(playlist);
    vlc_playlist_Unlock(playlist);
    assert(recovery::restoreQueue(obj, playlist, snapshot, snapshot));
    vlc_playlist_Lock(playlist);
    item = vlc_playlist_item_GetMedia(vlc_playlist_Get(playlist, 0));
    assert(item && item->i_options == 3);
    for (int i = 0; i < item->i_options; ++i)
        assert(item->optflagv[i] == 0); // no network classification on this Linux build
    vlc_playlist_Clear(playlist);
    vlc_playlist_Unlock(playlist);
    QFile::remove(snapshot);

    // Legacy M3U and early JSON did not carry option flags. An untouched
    // default pair may be automatic or explicit; keep it, do not trust it.
    put(snapshot, "#EXTM3U\n#EXTVLCOPT:stream-filter=prefetch\n"
        "#EXTVLCOPT:prefetch-buffer-size=131072\nfile://example.invalid/share/movie.wav\n");
    assert(recovery::restoreQueue(obj, playlist, snapshot, snapshot));
    vlc_playlist_Lock(playlist);
    item = vlc_playlist_item_GetMedia(vlc_playlist_Get(playlist, 0));
    assert(item->i_options == 2 && item->optflagv[0] == 0 && item->optflagv[1] == 0);
    terrikon::addNetworkPrefetchOptions(item, true, true, true);
    assert(item->i_options == 4 && item->optflagv[0] == 0 && item->optflagv[1] == 0);
    assert(item->optflagv[2] == (prefetch | trusted) && item->optflagv[3] == (prefetch | trusted));
    vlc_playlist_Clear(playlist);
    vlc_playlist_Unlock(playlist);
    QFile::remove(snapshot);

    item = input_item_New("file://example.invalid/share/movie.wav", nullptr);
    assert(item && input_item_AddOption(item, "stream-filter=cache_read", 0) == VLC_SUCCESS);
    terrikon::addNetworkPrefetchOptions(item, true, true, true);
    assert(item->i_options == 1 && item->optflagv[0] == 0);
    input_item_Release(item);

    item = input_item_New("file://example.invalid/share/movie.wav", nullptr);
    assert(item);
    terrikon::addNetworkPrefetchOptions(item, true, true, false);
    assert(item->i_options == 1); // keep a non-default global buffer setting
    assert(item->optflagv[0] == (prefetch | trusted));
    input_item_Release(item);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QTemporaryDir directory;
    assert(directory.isValid());
    const auto snapshot = directory.filePath(QStringLiteral("queue snapshot"));
    const auto previous = recovery::previousSnapshot(snapshot);

    const auto url = recovery::mediaUrl(QStringLiteral("C:/media/file #1.wav"));
    assert(url.isLocalFile() && url.toEncoded() == "file:///C:/media/file%20%231.wav");
    assert(recovery::mediaUrl(QStringLiteral("C:\\media\\file.wav")).isLocalFile());
    assert(recovery::mediaUrl(QStringLiteral("\\\\my-server\\share\\movie.wav")).host()
        == QStringLiteral("my-server"));
    assert(recovery::mediaUrl(QStringLiteral("smb://my-server/share/movie.wav")).scheme() == QStringLiteral("smb"));
    assert(recovery::referencesSnapshot(url, url.toLocalFile()));

    auto *vlc = libvlc_InternalCreate();
    assert(vlc);
    const char *args[] = {"--ignore-config", "--no-media-library", "--aout=adummy"};
    assert(libvlc_InternalInit(vlc, 3, args) == VLC_SUCCESS);
    auto *obj = VLC_OBJECT(vlc);
    auto *playlist = vlc_playlist_New(obj, VLC_PLAYLIST_PREPARSING_DISABLED, 1, 0);
    assert(playlist);
    checkRestoreDoesNotExpand(app, obj, playlist, snapshot, url.toEncoded());
    checkPrefetchPolicy(obj, playlist, snapshot);

    const QByteArray legacy = "#EXTM3U\n#EXTINF:-1,Drive title\n"
        "#EXTVLCOPT:start-time=12\n#EXTVLCOPT:audio-track=2\n"
        + url.toEncoded()
        + "\nfile://my-server/share/movie.wav\nhttps://example.invalid/media?x=1%26y\n";
    put(previous, legacy);
    assert(recovery::restoreQueue(obj, playlist, previous, snapshot));
    check(playlist, true);
    assert(read(previous) == legacy);

    vlc_playlist_Lock(playlist);
    auto *first = vlc_playlist_item_GetMedia(vlc_playlist_Get(playlist, 0));
    input_item_SetName(first, "name - title, exact");
    input_item_SetTitle(first, "original display title");
    auto *third = vlc_playlist_item_GetMedia(vlc_playlist_Get(playlist, 2));
    input_item_SetURI(third, exactUri);
    assert(QUrl::fromEncoded(exactUri).toEncoded() != exactUri);
    vlc_playlist_Unlock(playlist);
    assert(recovery::saveSnapshot(snapshot, [&](const QString &stage) {
        return recovery::saveQueue(playlist, stage, snapshot) == VLC_SUCCESS;
    }));
    assert(!QFileInfo::exists(previous));
    const auto saved = read(snapshot);
    assert(recovery::readEntries(saved).size() == 3);
    vlc_playlist_Lock(playlist);
    vlc_playlist_Clear(playlist);
    vlc_playlist_Unlock(playlist);
    assert(recovery::restoreQueue(obj, playlist, snapshot, snapshot));
    check(playlist, false);
    vlc_playlist_Lock(playlist);
    first = vlc_playlist_item_GetMedia(vlc_playlist_Get(playlist, 0));
    char *title = input_item_GetTitle(first);
    assert(QByteArray(title) == "original display title");
    free(title);
    vlc_playlist_Unlock(playlist);

    auto broken = saved;
    broken.replace(exactUri, QUrl::fromLocalFile(snapshot).toEncoded());
    put(previous, broken);
    assert(!recovery::restoreQueue(obj, playlist, previous, snapshot));
    assert(read(snapshot) == saved && read(previous) == broken);
    check(playlist, false); // no partial append

    const QByteArray self = "#EXTM3U\n" + QUrl::fromLocalFile(snapshot).toEncoded() + "\n";
    put(previous, self);
    assert(!recovery::restoreQueue(obj, playlist, previous, snapshot));
    check(playlist, false);
    assert(read(snapshot) == saved && read(previous) == self);

    auto *recursive = input_item_New(QUrl::fromLocalFile(snapshot).toEncoded().constData(), nullptr);
    auto *invalid = input_item_New("not-a-uri", nullptr);
    assert(recursive && invalid);
    vlc_playlist_Lock(playlist);
    assert(vlc_playlist_AppendOne(playlist, recursive) == VLC_SUCCESS);
    assert(vlc_playlist_AppendOne(playlist, invalid) == VLC_SUCCESS);
    vlc_playlist_Unlock(playlist);
    assert(recovery::saveSnapshot(snapshot, [&](const QString &stage) {
        return recovery::saveQueue(playlist, stage, snapshot) == VLC_SUCCESS;
    }));
    const auto mixed = recovery::readEntries(read(snapshot));
    assert(mixed.size() == 3);
    assert(mixed[2].toObject().value("uri").toString().toUtf8() == exactUri);

    // No valid entries: keep both the last good snapshot and its fallback.
    const auto good = read(snapshot);
    put(previous, self);
    vlc_playlist_Lock(playlist);
    vlc_playlist_Clear(playlist);
    assert(vlc_playlist_AppendOne(playlist, recursive) == VLC_SUCCESS);
    assert(vlc_playlist_AppendOne(playlist, invalid) == VLC_SUCCESS);
    vlc_playlist_Unlock(playlist);
    input_item_Release(recursive);
    input_item_Release(invalid);
    assert(!recovery::saveSnapshot(snapshot, [&](const QString &stage) {
        return recovery::saveQueue(playlist, stage, snapshot) == VLC_SUCCESS;
    }));
    assert(read(snapshot) == good && read(previous) == self);
    vlc_playlist_Delete(playlist);
    libvlc_InternalCleanup(vlc);
    libvlc_InternalDestroy(vlc);
}
