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
        start = src.index('void\nPlaylistController::' + name + '(')
        return src[start:src.index('\n}',start)+2]
    print(r'''
    #include <QCoreApplication>
    #include <QUrl>
    #include <QVector>
    #include <QStringList>
    #include <cassert>
    #include <functional>
    #include <optional>
    #include <memory>
    #include "terrikon/queue_selection.hpp"

    struct input_item_t { const char *psz_uri; };
    class Media {
    public:
        Media(QString mrl, QString name = {}, QStringList options = {}) : m_link(mrl.toUtf8()), m_name(name), m_options(options) {}
        input_item_t *raw() const { m_item.psz_uri=m_link.constData(); return &m_item; }
        QString mrl() const { return QString::fromUtf8(m_link); }
        QString name() const { return m_name; }
        QStringList options() const { return m_options; }
    private:
        QByteArray m_link;
        QString m_name;
        QStringList m_options;
        mutable input_item_t m_item;
    };
    struct Queue { void *m_playlist = nullptr; };
    using Commit = std::function<void(Media &)>;
    ''')

    print(r'''
    using Selection = terrikon::PlaylistPlayIntent::Token;
    struct PlaylistController : QObject {
        using PrepareSelected = Commit;
        terrikon::PlaylistPlayIntent m_playIntent;
        std::function<bool()> m_linkResolverEnabled;
        QVector<Media> queue;
        QString playing;
        Selection beginPlaybackSelection(bool replace = false) { return m_playIntent.begin(replace); }
        bool acceptsPlaybackSelection(Selection selection) const { return m_playIntent.accepts(selection); }
        void append(const QVector<Media> &media, bool startPlaying);
        void appendForSelection(const QVector<Media> &media, Selection selection);
        void replaceAndPlay(const QVector<Media> &media, int selected, Selection selection, Commit ready = {});
        void submitMedia(const QVector<Media> &media, std::optional<Selection> selection,
                         std::optional<int> replace, Commit ready);
        void appendNow(const QVector<Media> &media, std::optional<int> index, bool replace)
        {
            if (replace) queue.clear();
            queue += media;
            if (index) playing = media.at(*index).mrl();
        }
        Queue getPlaylist() { return {}; }
    };
    ''')
    print(r'''
    namespace terrikon {
    struct LibraryAppend { LibraryAppend(void *, bool = true) {} static bool active(void *) { return false; } };
    bool isWebPage(const QUrl &url) { return url.host() == QStringLiteral("local.fixture"); }
    struct ResolvedLink { QString error, title, mrl; QStringList options; bool passthrough = false; };
    static QVector<std::function<void(const ResolvedLink &)>> pending;
    void resolveLink(QObject *, const QUrl &, std::function<void(const ResolvedLink &)> done)
    { pending.append(std::move(done)); }
    }
    ''')
    for name in ['append', 'appendForSelection', 'replaceAndPlay', 'submitMedia']:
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
        if (controller.playing != "new-selection.mp4" || controller.queue.size() != 2) {
            qCritical("Late web result took over after a newer selection");
            return 1;
        }
    ''')

    print(r'''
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
        qInfo("Generic passthrough retains Media options; opt-out skips resolver; opt-in still resolves");
        qInfo("Later playback wins; enqueue survives; replacement consumes only selected media");
    ''')
    print('}')

def library_test(source):
    start = source.index('void MLBaseModel::addAndPlay(')
    end = source.index('\n}', start)+2
    print(r'''
    #include <QCoreApplication>
    #include <QPointer>
    #include <QStringList>
    #include <QVariant>
    #include <algorithm>
    #include <cassert>
    #include <memory>
    #include <vector>

    struct Id { int id; bool isValid() const { return id != 0; } };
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
        int selected = 0, generation = 0;
        QVariantList played;
        int beginPlaybackSelection() { return ++generation; }
        bool acceptsPlaybackSelection(int token) const { return token == generation; }
        void playbackSelectionUnavailable(int token) { if (acceptsPlaybackSelection(token)) selected = -1; }
        void addAndPlay(const QVariantList &ids, const QStringList &, int token)
        {
            if (!acceptsPlaybackSelection(token)) return;
            selected = ids.first().value<Id>().id;
            played = ids;
        }
    };
    class MLBaseModel {
    public:
        MediaLib *m_mediaLib;
        MLItem displayed{1};
        bool hideFirst = false;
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
        void loadItems(const QVector<int> &rows, ItemCallback callback)
        {
            pendingRows = rows;
            pending = std::move(callback);
        }
        void complete(int missingRow = -1)
        {
            if (!pending) return;
            std::vector<std::unique_ptr<MLItem>> fresh;
            for (int row : pendingRows)
                fresh.push_back(row == missingRow ? nullptr : std::make_unique<MLItem>(MLItem{row + 1}));
            auto callback = std::move(pending);
            pending = {};
            callback(1, fresh);
        }
    };
    ''')
    print(source[start:end])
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
        assert(library.selected == -1); // never start a neighboring row
        // Double-click's visible delegate ID wins even if row zero has shifted.
        model.hideFirst = false;
        model.displayed.id = 999;
        model.addAndPlay(all, {}, QVariant::fromValue(Id{1}));
        model.complete();
        assert(library.selected == 1);
        model.displayed.id = 1;

        // A later explicit play selection supersedes the old async lookup.
        model.addAndPlay(all, {});
        model.displayed.id = 42;
        model.addAndPlay({{&model}}, {});
        model.complete();
        assert(library.selected == 42 && library.played.size() == 1);

        model.displayed.id = 0;
        model.addAndPlay(all, {});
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
