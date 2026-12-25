#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Drive the actual Qt selection handlers with deterministic local inputs."""

from contextlib import redirect_stdout
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

qt = Path(__file__).resolve().parents[2] / "modules/gui/qt"

def playlist_test(src):
    def fn(name):
        prefix = 'bool\nPlaylistController::' if name == 'appendNow' else 'void\nPlaylistController::' if name in (
            'append', 'appendForSelection', 'replaceAndPlay', 'submitMedia', 'appendNow') else 'void PlaylistController::'
        start = src.index(prefix + name + '(')
        return src[start:src.index('\n}',start)+2]
    print(r'''
    #include <QCoreApplication>
    #include <QUrl>
    #include <QTimer>
    #include <QVector>
    #include <QHash>
    #include <QStringList>
    #include <cassert>
    #include <functional>
    #include <optional>
    #include <memory>
    #include "terrikon/queue_selection.hpp"

    struct input_item_t { const char *psz_uri; QStringList options; QString name; };
    void input_item_CopyOptions(input_item_t* child, input_item_t* parent) { child->options += parent->options; }
    class Media {
    public:
        Media(QString mrl, QString name = {}, QStringList options = {}) : m_link(mrl.toUtf8()), m_name(name) { m_item.options = options; m_item.name = name; }
        input_item_t *raw() const { m_item.psz_uri=m_link.constData(); return &m_item; }
        QString mrl() const { return QString::fromUtf8(m_link); }
        QString name() const { return m_name; }
        QStringList options() const { return m_item.options; }
        QString resolverFallbackReason() const { return m_fallback; }
        void setResolverFallbackReason(const QString &reason) { m_fallback = reason; }
    private:
        QString m_fallback;
        QByteArray m_link;
        QString m_name;
        mutable input_item_t m_item;
    };
    struct Queue {
        void *m_playlist = nullptr;
        QHash<QString, QString> fallbacks;
        void rememberLinkFallback(const Media &item) {
            if (!item.resolverFallbackReason().isEmpty())
                fallbacks.insert(item.mrl(), item.resolverFallbackReason());
        }
    };
    QString qtr(const char* text) { return QString::fromUtf8(text); }
    struct DialogErrorModel {
        int count = 0;
        QString last;
        static DialogErrorModel* getInstance() { static DialogErrorModel model; return &model; }
        void pushError(const QString&, const QString& text) { ++count; last = text; }
    };
    static bool locked = false;
    static std::function<void()> afterUnlock;
    struct vlc_playlist_locker {
        explicit vlc_playlist_locker(void *) { assert(!locked); locked = true; }
        ~vlc_playlist_locker() {
            locked = false;
            if (afterUnlock) { auto action = std::move(afterUnlock); afterUnlock = {}; action(); }
        }
    };
    bool module_exists(const char *) { return true; }
    #define VLC_SUCCESS 0
    template<class T> QVector<T> toRaw(const QVector<Media>& media) {
        QVector<T> out; for (const auto &item : media) out << item.raw(); return out;
    }
    size_t vlc_playlist_Count(void *);
    int vlc_playlist_Append(void *, input_item_t *const *, size_t);
    int vlc_playlist_GoTo(void *, int);
    void vlc_playlist_Start(void *);
    std::uint64_t vlc_playlist_GetExternalPlayGeneration(void *);
    void vlc_playlist_Pause(void *);
    void vlc_playlist_Next(void *);
    void vlc_playlist_Stop(void *);
    void vlc_playlist_Clear(void *);
    #undef Q_D
    #define Q_D(Type) auto *d = &privateData
    using Commit = std::function<void(Media &)>;
    ''')

    print(r'''
    using Selection = terrikon::PlaylistPlayIntent::Token;
    struct PlaylistController : QObject {
        using Selection = terrikon::PlaylistPlayIntent::Token;
        using PrepareSelected = Commit;
        terrikon::PlaylistPlayIntent m_playIntent;
        std::function<bool()> m_linkResolverEnabled;
        QVector<Media> queue;
        QString playing;
        Queue privateData{this};
        int starts = 0;
        int nextIndex = -1;
        std::uint64_t external = 0;
        int advanceAfterRead = -1;
        void pause();
        void next();
        void stop();
        void clear();
        Selection beginPlaybackSelection(bool replace = false);
        bool acceptsPlaybackSelection(Selection selection) const;
        std::uint64_t externalPlayGenerationLocked() const;
        void append(const QVector<Media> &media, bool startPlaying);
        void appendForSelection(const QVector<Media> &media, Selection selection, Commit ready = {});
        void replaceAndPlay(const QVector<Media> &media, int selected, Selection selection, Commit ready = {});
        void submitMedia(const QVector<Media> &media, std::optional<Selection> selection,
                         std::optional<int> replace, Commit ready);
        bool appendNow(QVector<Media>, std::optional<int>, bool, std::optional<Selection>, Commit);
        Queue getPlaylist() { return privateData; }
    };
    void vlc_playlist_Pause(void *p) { static_cast<PlaylistController *>(p)->playing = "paused"; }
    void vlc_playlist_Next(void *p) { static_cast<PlaylistController *>(p)->playing = "next"; }
    void vlc_playlist_Stop(void *p) { static_cast<PlaylistController *>(p)->playing = "stopped"; }
    void vlc_playlist_Clear(void *p) { static_cast<PlaylistController *>(p)->queue.clear(); }
    size_t vlc_playlist_Count(void *p) { assert(locked); return static_cast<PlaylistController *>(p)->queue.size(); }
    int vlc_playlist_Append(void *p, input_item_t *const *items, size_t n) {
        assert(locked); auto &queue = static_cast<PlaylistController *>(p)->queue;
        for (size_t i=0; i<n; ++i) queue << Media(QString::fromUtf8(items[i]->psz_uri), items[i]->name, items[i]->options);
        return VLC_SUCCESS;
    }
    int vlc_playlist_GoTo(void *p, int index) { assert(locked); static_cast<PlaylistController *>(p)->nextIndex = index; return VLC_SUCCESS; }
    void vlc_playlist_Start(void *p) { assert(locked); auto &c = *static_cast<PlaylistController *>(p); c.playing = c.queue.at(c.nextIndex).mrl(); ++c.starts; }
    std::uint64_t vlc_playlist_GetExternalPlayGeneration(void *p) {
        assert(locked);
        auto &c = *static_cast<PlaylistController *>(p);
        auto result = c.external;
        if (c.advanceAfterRead == 0) afterUnlock = [&c] { ++c.external; c.playing = "external"; };
        if (c.advanceAfterRead >= 0) --c.advanceAfterRead;
        return result;
    }
    ''')
    print(r'''
    namespace terrikon {
    struct LibraryAppend { LibraryAppend(void *, bool = true) {} static bool active(void *) { return false; } };
    bool isWebPage(const QUrl &url) { return url.host() == QStringLiteral("local.fixture"); }
    struct ResolvedMedia { QString mrl, title; QStringList options; };
    struct ResolvedLink { QString error, title, mrl; QStringList options; bool passthrough = false; QVector<ResolvedMedia> playlist; bool toolMissing = false; int skippedPlaylistEntries = 0; };
    struct Components {
        int offers = 0;
        static Components* instance() { static Components c; return &c; }
        void offer(const QString&, const QString&) { ++offers; }
    };
    static QVector<std::function<void(const ResolvedLink &)>> pending;
    static std::function<bool()> lastValidity;
    void resolveLink(QObject *, const QUrl &, std::function<void(const ResolvedLink &)> done, std::function<bool()> current = {}, bool = false)
    { lastValidity = std::move(current); pending.append(std::move(done)); }
    }
    ''')
    for signature in ['std::uint64_t PlaylistController::externalPlayGenerationLocked',
                      'PlaylistController::Selection PlaylistController::beginPlaybackSelection',
                      'bool PlaylistController::acceptsPlaybackSelection']:
        start = src.index(signature)
        print(src[start:src.index('\n}', start)+2])
    for name in ['appendNow', 'append', 'appendForSelection', 'replaceAndPlay', 'submitMedia', 'pause', 'next', 'stop', 'clear']:
        # The source has additional single-line append overloads. Capture the
        # actual media overload (starts with two separate declaration lines).
        print(fn(name))
    print(r'''
    int main(int argc, char **argv) {
        QCoreApplication app(argc,argv);
        PlaylistController controller;
        const auto finish = [] { auto done = terrikon::pending.takeFirst();
                                 done({{}, {}, "resolved.mp4", {}}); };
        controller.append({Media("http://local.fixture/slow")}, true);
        controller.append({Media("earlier-enqueue.mp4")}, false);
        controller.append({Media("new-selection.mp4")}, true);
        finish();
        if (controller.playing != "new-selection.mp4" || controller.queue.size() != 3
                || controller.queue.last().mrl() != "resolved.mp4") {
            qCritical("Late ordinary append was lost or took over after a newer selection");
            return 1;
        }
    ''')

    print(r'''
        // External transport invalidates autoplay but retains ordinary enqueue.
        PlaylistController external;
        int externalPrepared = 0;
        external.appendForSelection({Media("http://local.fixture/external")}, external.beginPlaybackSelection(),
                                    [&](Media &) { ++externalPrepared; });
        ++external.external;
        external.playing = "external";
        finish();
        assert(external.playing == "external" && external.queue.size() == 1 && externalPrepared == 0);
        // A delayed destructive replacement cannot erase the queue.
        external.replaceAndPlay({Media("http://local.fixture/replace")}, 0, external.beginPlaybackSelection(true));
        ++external.external;
        assert(!terrikon::lastValidity());
        finish();
        assert(external.queue.size() == 1 && external.playing == "external");
        // Simulate a newer command at the lock boundary after the early callback check.
        external.replaceAndPlay({Media("http://local.fixture/replace")}, 0, external.beginPlaybackSelection(true));
        external.advanceAfterRead = 1;
        const int beforeCanceledNote = DialogErrorModel::getInstance()->count;
        auto canceledPartial = terrikon::pending.takeFirst();
        canceledPartial({{}, {}, {}, {}, false, {{"one.mp4", "Part one", {}}}, false, 2});
        assert(external.queue.size() == 1 && external.playing == "external");
        assert(DialogErrorModel::getInstance()->count == beforeCanceledNote);

        external.append({Media("fresh.mp4")}, true);
        assert(external.queue.size() == 2 && external.playing == "fresh.mp4");

        // Each actual transport handler cancels autoplay, not the append.
        const auto transport = [&](void (PlaylistController::*action)(), const QString &state) {
            PlaylistController p;
            p.append({Media("http://local.fixture/pending"), Media("local-tail.mp4")}, true);
            (p.*action)();
            assert(terrikon::lastValidity && terrikon::lastValidity());
            finish();
            assert(p.playing == state && p.starts == 0 && p.queue.size() == 2);
            assert(p.queue[0].mrl() == "resolved.mp4" && p.queue[1].mrl() == "local-tail.mp4");
        };
        transport(&PlaylistController::pause, "paused");
        transport(&PlaylistController::next, "next");
        transport(&PlaylistController::stop, "stopped");

        PlaylistController mixed;
        mixed.append({Media("prefix.mp4"), Media("http://local.fixture/pending"),
                      Media("tail.mp4")}, true);
        assert(mixed.starts == 1 && mixed.queue.size() == 1);
        mixed.pause();
        finish();
        assert(mixed.playing == "paused" && mixed.starts == 1 && mixed.queue.size() == 3);

        // The ML lookup may delay even submitting the ordinary append.
        PlaylistController delayed;
        const auto oldAppend = delayed.beginPlaybackSelection();
        delayed.pause();
        delayed.appendForSelection({Media("delayed-library.mp4")}, oldAppend);
        assert(delayed.playing == "paused" && delayed.starts == 0 && delayed.queue.size() == 1);
        // Prepare the selected preview only at the point autoplay really
        // happens, not when an obsolete append eventually resolves.
        PlaylistController previews;
        int prepared = 0;
        const auto selected = previews.beginPlaybackSelection();
        previews.appendForSelection({Media("http://local.fixture/preview")}, selected,
                                    [&](Media &) { ++prepared; });
        previews.pause();
        finish();
        assert(prepared == 0 && previews.playing == "paused" && previews.queue.size() == 1);
        previews.appendForSelection({Media("next-preview.mp4")}, previews.beginPlaybackSelection(),
                                    [&](Media &) { ++prepared; });
        assert(prepared == 1 && previews.playing == "next-preview.mp4");

        const auto clearedAppend = delayed.beginPlaybackSelection();
        delayed.clear();
        delayed.appendForSelection({Media("old-library.mp4")}, clearedAppend);
        assert(delayed.queue.isEmpty() && delayed.starts == 0);

        // A deliberately cleared queue must never be resurrected.
        PlaylistController cleared;
        cleared.append({Media("http://local.fixture/cleared")}, true);
        cleared.clear();
        assert(terrikon::lastValidity && !terrikon::lastValidity());
        finish();
        assert(cleared.queue.isEmpty() && cleared.starts == 0);

        // A replacement is different: a stale request cannot clear anything.
        PlaylistController replacement;
        replacement.append({Media("original.mp4")}, true);
        replacement.replaceAndPlay({Media("http://local.fixture/replacement")}, 0,
                                   replacement.beginPlaybackSelection(true));
        replacement.stop();
        assert(terrikon::lastValidity && !terrikon::lastValidity());
        finish();
        assert(replacement.queue.size() == 1 && replacement.queue[0].mrl() == "original.mp4");
        assert(replacement.playing == "stopped");

        controller.append({Media("http://local.fixture/enqueue")}, false);
        controller.append({Media("next.mp4")}, true);
        finish();
        assert(controller.playing == "next.mp4" && controller.queue.last().mrl() == "resolved.mp4");

        int consumed = 0;
        controller.replaceAndPlay({Media("first.mp4"), Media("http://local.fixture/clicked")}, 1,
                                  controller.beginPlaybackSelection(true), [&](Media &) { ++consumed; });
        controller.append({Media("keep-this-enqueue")}, false);
        finish();
        assert(consumed == 0 && controller.queue.last().mrl() == "keep-this-enqueue");
        controller.replaceAndPlay({Media("first.mp4"), Media("http://local.fixture/clicked")}, 1,
                                  controller.beginPlaybackSelection(true), [&](Media &) { ++consumed; });
        finish();
        assert(consumed == 1 && controller.queue.size() == 2 && controller.playing == "resolved.mp4");
        const Media original("http://local.fixture/iptv?channel=1", "My channel", {":network-caching=500"});
        controller.append({original}, true);
        auto passthrough = terrikon::pending.takeFirst();
        passthrough({{}, {}, {}, {}, true});
        assert(controller.playing == original.mrl());
        assert(controller.queue.last().name() == original.name());
        assert(controller.queue.last().options() == original.options());
        controller.m_linkResolverEnabled = [] { return false; };
        controller.append({original}, true);
        assert(terrikon::pending.isEmpty() && controller.playing == original.mrl());
        assert(controller.queue.last().options() == original.options());
        controller.m_linkResolverEnabled = [] { return true; };
        controller.append({original}, true);
        assert(terrikon::pending.size() == 1);
        finish();
        assert(controller.playing == "resolved.mp4");
        const Media collection("http://local.fixture/playlist", "Parts", {":no-video"});
        controller.replaceAndPlay({collection, Media("chosen.mp4")}, 1,
                                  controller.beginPlaybackSelection(true), [&](Media &m) { assert(m.mrl() == "chosen.mp4"); });
        auto expanded = terrikon::pending.takeFirst();
        expanded({{}, {}, {}, {}, false, {{"one.mp4", "Part one", {}},{"two.mp4", "Part two", {}}}});
        assert(controller.queue.size() == 3 && controller.playing == "chosen.mp4");
        assert(controller.queue.first().options().contains(":no-video"));
        controller.replaceAndPlay({collection, Media("next.mp4")}, 0,
                                  controller.beginPlaybackSelection(true), {});
        expanded = terrikon::pending.takeFirst();
        expanded({{}, {}, {}, {}, false, {{"one.mp4", "Part one", {}},{"two.mp4", "Part two", {}}}});
        assert(controller.playing == "one.mp4" && controller.queue.size() == 3);
        controller.replaceAndPlay({collection, Media("next.mp4")}, 0,
                                  controller.beginPlaybackSelection(true), {});
        expanded = terrikon::pending.takeFirst();
        expanded({"incomplete playlist", {}, {}, {}, false, {}});
        assert(controller.playing == collection.mrl() && controller.queue.size() == 2);
        auto *errors = DialogErrorModel::getInstance();
        const int before = errors->count;
        const Media failed1("http://local.fixture/fail1"), failed2("http://local.fixture/fail2");
        controller.append({failed1, failed2}, false);
        auto failed = terrikon::pending.takeFirst();
        failed({"yt-dlp could not resolve the link.", {}, {}, {}, false, {}});
        failed = terrikon::pending.takeFirst();
        failed({"yt-dlp could not resolve the link.", {}, {}, {}, false, {}});
        assert(errors->count == before);
        assert(controller.queue.at(controller.queue.size() - 2).mrl() == failed1.mrl());
        assert(controller.queue.last().mrl() == failed2.mrl());
        if (!controller.privateData.fallbacks.contains(failed2.mrl()))
        {
            qCritical("A failed resolver fallback was not tracked for the actual open failure");
            return 5;
        }
        auto *components = terrikon::Components::instance();
        const int priorOffers = components->offers;
        controller.append({failed1, failed2}, false);
        for (int i = 0; i < 2; ++i) {
            auto missing = terrikon::pending.takeFirst();
            missing({"missing tool", {}, {}, {}, false, {}, true});
        }
        QCoreApplication::processEvents();
        assert(components->offers == priorOffers);
        controller.append({failed1}, false);
        auto missing = terrikon::pending.takeFirst();
        missing({"missing tool", {}, {}, {}, false, {}, true});
        QCoreApplication::processEvents();
        assert(components->offers == priorOffers);
        const Media radio("http://local.fixture/radio", "Radio", {":network-caching=500"});
        controller.append({radio}, true);
        missing = terrikon::pending.takeFirst();
        missing({"missing tool", {}, {}, {}, false, {}, true});
        QCoreApplication::processEvents();
        assert(controller.playing == radio.mrl());
        assert(controller.queue.last().options() == radio.options());
        assert(components->offers == priorOffers && errors->count == before);
        const int partialBefore = errors->count;
        controller.append({collection, collection}, false);
        auto partial = terrikon::pending.takeFirst();
        partial({{}, {}, {}, {}, false, {{"one.mp4", "Part one", {}}}, false, 2});
        assert(errors->count == partialBefore); // wait for the whole submission
        partial = terrikon::pending.takeFirst();
        partial({{}, {}, {}, {}, false, {{"two.mp4", "Part two", {}}}, false, 1});
        assert(errors->count == partialBefore + 1 && errors->last.contains("3"));
        assert(controller.queue.at(controller.queue.size()-2).mrl() == "one.mp4");
        assert(controller.queue.last().mrl() == "two.mp4");
        assert(controller.queue.last().options().contains(":no-video"));
        qInfo("Partial playlists retain valid order/options and one aggregate omission note");
        qInfo("Speculative resolver failures never open Components or report playback failure, original radio/queue preserved");
        qInfo("Playlist expansion preserves selected item identity and original options, incomplete keeps original URL");
        qInfo("Generic passthrough retains Media options; opt-out skips resolver; opt-in still resolves");
        qInfo("Later playback wins; enqueue survives; replacement consumes only selected media");
    ''')
    print('}')

def library_test(source):
    start = source.index('void MLBaseModel::addAndPlay(')
    end = source.index('\n}', source.index('void MLBaseModel::playFrom(', start))+2
    print(r'''
    #include <QCoreApplication>
    #include <QPointer>
    #include <QTimer>
    #include <QStringList>
    #include <QVariant>
    #include <algorithm>
    #include <numeric>
    #include "terrikon/queue_selection.hpp"
    #include <cassert>
    #include <memory>
    #include <vector>

    struct Id { int id; bool isValid() const { return id != 0; } bool operator==(const Id &) const = default; };
    Q_DECLARE_METATYPE(Id)
    using MLItemId = Id;

    namespace fixture {
    struct QModelIndex {
        const void *sourceModel;
        int position = 0;
        int row() const { return position; }
        bool isValid() const { return sourceModel != nullptr; }
        const void *model() const { return sourceModel; }
    };
    using QModelIndexList = QList<QModelIndex>;
    struct MLItem { int id; Id getId() const { return {id}; } };
    struct MediaLib : public QObject {
        int selected = 0, generation = 0, incomplete = 0;
        QVariantList played, appended;
        bool strictSelection = false;
        int beginPlaybackSelection(bool = false) { return ++generation; }
        bool acceptsPlaybackSelection(int token) const { return token == generation; }
        bool acceptsPlaybackAppend(int token) const { return token != 0; }
        void playbackSelectionIncomplete(int token) { if (acceptsPlaybackSelection(token)) ++incomplete; }
        void playbackSelectionUnavailable(int token) { if (acceptsPlaybackSelection(token)) selected = -1; }
        void playFrom(const QVariantList &ids, int start, int token) { if (acceptsPlaybackSelection(token)) { selected=ids[start].value<Id>().id; played=ids; } }
        void addAndPlay(const QVariantList &ids, const QStringList &, int token, bool strict)
        {
            if (!acceptsPlaybackAppend(token)) return;
            appended = ids;
            strictSelection = strict;
            if (!acceptsPlaybackSelection(token)) return;
            selected = ids.first().value<Id>().id;
            played = ids;
        }
    };
    #undef Q_D
    #define Q_D(Type) auto *d = &privateData
    class MLBaseModel : public QObject {
    public:
        MediaLib *m_mediaLib;
        MLItem displayed{1};
        int rowCount() const { return 300; }
        void playFrom(int row);
        bool hideFirst = false;
        quint64 m_playbackRowsRevision = 0;
        struct { QTimer m_additions; } privateData;
        void requestResetForAddedMedia();
        void updateItemInCache(const MLItemId &);
        void resetRequested() { ++m_playbackRowsRevision; }
        std::vector<MLItem> cache;
        explicit MLBaseModel(MediaLib *lib) : m_mediaLib(lib)
        {
            for (int i = 1; i < 100; ++i) cache.push_back({i + 1});
        }
        const MLItem *itemCache(int row) const
        {
            if (row == 0) return hideFirst ? nullptr : &displayed;
            return row > 0 && row < 100 ? &cache[row - 1] : nullptr;
        }
        void addAndPlay(const QModelIndexList &list, const QStringList &options, const QVariant &selectedIdentity = {});
        using ItemCallback = std::function<void(quint64, std::vector<std::unique_ptr<MLItem>> &)>;
        ItemCallback pending;
        QVector<int> pendingRows;
        void loadPlaybackItems(const QVector<int> &rows, ItemCallback callback)
        {
            pendingRows = rows;
            pending = std::move(callback);
        }
        void loadPlaybackRange(const QVector<int> &indexes, int selected, MLItemId expected,
                               std::function<void(const QVariantList &, int)> deliver);
        auto playbackItemsQuery(const QVector<int> &rows)
        {
            return [this, rows](ItemCallback callback) {
                loadPlaybackItems(rows, std::move(callback));
            };
        }
        void complete(int missingRow = -1, int shift = 0)
        {
            if (!pending) return;
            std::vector<std::unique_ptr<MLItem>> fresh;
            for (int row : pendingRows)
                fresh.push_back(row == missingRow ? nullptr : std::make_unique<MLItem>(MLItem{row + 1 + shift}));
            auto callback = std::move(pending);
            pending = {};
            callback(1, fresh);
        }
    };
    ''')
    print(source[start:end])
    event_start = source.index("void MLBaseModel::requestResetForAddedMedia()")
    print(source[event_start:source.index("\n}", event_start)+2])
    update_start = source.index("void MLBaseModel::updateItemInCache(")
    print(source[update_start:source.index("\n}", update_start)+2])
    print(r'''
    }
    int main(int argc, char **argv)
    {
        QCoreApplication app(argc, argv);
        fixture::MediaLib library;
        fixture::MLBaseModel model(&library);
        model.addAndPlay({{&model}}, {});
        if (library.selected != 1)
        {
            qCritical("Selection was not the displayed ID (got %d)", library.selected);
            return 1;
        }

        // Home New Music/Favorites "play following tracks" and Ctrl+A Enter:
        // the model has 300 rows but the view only loaded the first chunk.
        fixture::QModelIndexList all;
        for (int row = 0; row < 300; ++row) all.push_back({&model, row});
        model.addAndPlay(all, {});
        assert(model.pendingRows.size() == 200 && model.pendingRows.front() == 100);
        model.displayed.id = 999; // do not replace the captured selected ID
        model.complete();
        assert(library.selected == 1 && library.played.size() == 300);
        for (int row = 0; row < 300; ++row)
            assert(library.played[row].value<Id>().id == row + 1);

        // The query changed during loading; only identities captured at
        // the click are safe, not old positional rows from a changed list.
        model.displayed.id = 1;
        model.addAndPlay(all, {});
        model.requestResetForAddedMedia();
        assert(model.privateData.m_additions.isActive());
        model.complete();
        assert(library.selected == 1 && library.played.size() == 100 && library.incomplete == 1);

        model.privateData.m_additions.stop();
        // Metadata notifications do not prove that this whole-list query changed.
        model.playFrom(5);
        model.updateItemInCache({42});
        model.complete();
        if (!model.pending)
        {
            qCritical("A metadata update discarded the remaining whole-list selection");
            return 3;
        }
        model.updateItemInCache({43}); // another update while retrying
        model.complete();
        assert(!model.pending);
        assert(library.selected == 6 && library.played.size() == 300 && library.incomplete == 1);

        // New Music/Favorites use addAndPlay with a delegate ID and
        // a contiguous tail, not the playFrom entry point.
        fixture::QModelIndexList tail;
        for (int row = 5; row < 300; ++row) tail.push_back({&model, row});
        model.addAndPlay(tail, {}, QVariant::fromValue(Id{6}));
        model.updateItemInCache({44});
        model.complete();
        if (!model.pending)
        {
            qCritical("A metadata update truncated the New Music selection");
            return 4;
        }
        model.updateItemInCache({45});
        model.complete();
        assert(!model.pending && library.selected == 6 && library.played.size() == 295);
        assert(library.incomplete == 1);

        model.addAndPlay(tail, {}, QVariant::fromValue(Id{6}));
        model.updateItemInCache({46});
        model.complete(-1, 1);
        assert(model.pending);
        model.complete(-1, 1);
        assert(!model.pending && library.selected == 6 && library.played.size() == 1);
        assert(library.incomplete == 1);

        // A genuine positional shift must never play the replacement row.
        model.playFrom(5);
        model.requestResetForAddedMedia();
        model.complete(-1, 1);
        assert(model.pending);
        model.complete(-1, 1);
        assert(!model.pending);
        assert(library.selected == 6 && library.played.size() == 1 && library.incomplete == 1);

        // A source disappears: hand the exact original ID to the real
        // MediaLib availability check, not another position in this query.
        model.playFrom(5);
        model.complete(5);
        assert(model.pending);
        model.complete(5);
        assert(library.selected == 6 && library.played.size() == 1);
        model.playFrom(5);
        model.complete();
        assert(library.selected == 6 && library.played.size() == 300);

        // A nonselected row may be gone; the selected identity still starts.
        model.displayed.id = 1;
        model.addAndPlay(all, {});
        model.complete(250);
        assert(library.selected == 1 && library.played.size() == 299);
        assert(library.played[249].value<Id>().id == 250);
        assert(library.played[250].value<Id>().id == 252);

        // Ctrl+A can start outside the active cache window.
        model.hideFirst = true;
        model.addAndPlay(all, {});
        assert(model.pendingRows.size() == 201 && model.pendingRows.front() == 0);
        model.complete();
        assert(library.selected == 1 && library.played.size() == 300);
        model.addAndPlay(all, {});
        model.complete(0);
        assert(library.selected == 2 && library.played.size() == 299); // bulk skips missing row
        // Double-click's visible delegate ID wins even if row zero has shifted.
        model.hideFirst = false;
        model.displayed.id = 999;
        model.addAndPlay(all, {}, QVariant::fromValue(Id{1}));
        model.complete();
        assert(library.selected == 1 && library.strictSelection);
        model.displayed.id = 1;

        // A later explicit play selection supersedes the old async lookup.
        model.addAndPlay(all, {});
        model.displayed.id = 42;
        model.addAndPlay({{&model}}, {});
        model.complete();
        assert(library.selected == 42 && library.played.size() == 1);
        assert(library.appended.size() == 300 && library.appended.first().value<Id>().id == 1);

        model.displayed.id = 0;
        model.addAndPlay({{&model}}, {});
        if (library.selected != -1)
            return 2;
        qInfo("ML action loads unseen rows, retains displayed selected identity, and rejects missing selection");
    }
    ''')

def flags(env, option):
    if env in os.environ:
        return shlex.split(os.environ[env])
    return shlex.split(subprocess.check_output(["pkg-config", option, "Qt6Core"], text=True))

with TemporaryDirectory() as scratch:
    binary = Path(scratch) / "selection"
    source = Path(scratch) / "selection.cpp"
    for test, path in [(playlist_test, "playlist/playlist_controller.cpp"),
                       (library_test, "medialibrary/mlbasemodel.cpp")]:
        with source.open("w") as out, redirect_stdout(out):
            test((qt / path).read_text())
        subprocess.run([os.getenv("CXX", "c++"), "-std=c++20", "-fPIC", f"-I{qt}",
                        *flags("QT_CFLAGS", "--cflags"), str(source),
                        *flags("QT_LIBS", "--libs"), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
