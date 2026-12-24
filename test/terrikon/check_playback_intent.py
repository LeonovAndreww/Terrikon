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
    #include <memory>
    #include <vector>

    struct Id { int id; bool isValid() const { return id != 0; } };
    Q_DECLARE_METATYPE(Id)

    namespace fixture {
    struct QModelIndex {
        const void *sourceModel;
        int row() const { return 0; }
        bool isValid() const { return sourceModel != nullptr; }
        const void *model() const { return sourceModel; }
    };
    using QModelIndexList = QList<QModelIndex>;
    struct MLItem { int id; Id getId() const { return {id}; } };
    struct MediaLib : public QObject {
        int selected = 0;
        int beginPlaybackSelection() { return 1; }
        void playbackSelectionUnavailable(int) { selected = -1; }
        void addAndPlay(const QVariantList &ids, const QStringList &, int)
        { selected = ids.first().value<Id>().id; }
    };
    class MLBaseModel {
    public:
        MediaLib *m_mediaLib;
        MLItem displayed{1};
        const MLItem *itemCache(int row) const { return row == 0 ? &displayed : nullptr; }
        void addAndPlay(const QModelIndexList &list, const QStringList &options);
        using ItemCallback = std::function<void(quint64, std::vector<std::unique_ptr<MLItem>> &)>;
        void loadItems(const QVector<int> &, ItemCallback callback)
        {
            // A DB update removed the first row while the view still shows it.
            std::vector<std::unique_ptr<MLItem>> fresh;
            fresh.push_back(std::make_unique<MLItem>(MLItem{2}));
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
        fixture::MLBaseModel model{&library};
        model.addAndPlay({{&model}}, {});
        if (library.selected != 1)
        {
            qCritical("Selection was not the displayed ID (got %d)", library.selected);
            return 1;
        }
        model.displayed.id = 0;
        model.addAndPlay({{&model}}, {});
        if (library.selected != -1)
            return 2;
        qInfo("ML action uses the displayed stable ID and rejects an unavailable row");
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
