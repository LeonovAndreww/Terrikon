#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify ML playFrom does not lose its selected click after a queue edit."""

import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

qt = Path(__file__).resolve().parents[2] / "modules/gui/qt"
source = (qt / "medialibrary/medialib.cpp").read_text()

def method(name):
    start = source.index(name)
    return source[start:source.index("\n}", start) + 2]

fixture = r"""
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>
#include <QVector>
#include <cassert>
#include <functional>
#include "terrikon/queue_selection.hpp"

enum { VLC_ML_PARENT_UNKNOWN };
struct MLItemId { int id; int type = VLC_ML_PARENT_UNKNOWN; };
Q_DECLARE_METATYPE(MLItemId)
struct vlc_medialibrary_t { QHash<int, QString> files; };
#define qfu(s) QString::fromUtf8(s)

namespace vlc::playlist {
    class Media {
        QByteArray uri;
        struct Raw { const char *psz_uri; };
        mutable Raw item;
    public:
        explicit Media(const QString &path) : uri(QUrl::fromLocalFile(path).toEncoded()) {}
        Raw *raw() const { item.psz_uri = uri.constData(); return &item; }
    };
}
namespace terrikon {
struct LibraryAppend { explicit LibraryAppend(void *) {} };
}
static void convertMLItemToPlaylistMedias(vlc_medialibrary_t *ml, const MLItemId &id,
        const QStringList &, QVector<vlc::playlist::Media> &medias)
{
    const auto path = ml->files.value(id.id);
    if (!path.isEmpty()) medias.push_back(vlc::playlist::Media(path));
}
""" + method("bool selectedMediaExists(") + r"""

struct Controller {
    using Token = terrikon::PlaylistPlayIntent::Token;
    struct Playlist { void *m_playlist = nullptr; };
    Playlist getPlaylist() { return {}; }
    terrikon::PlaylistPlayIntent intent;
    QVector<vlc::playlist::Media> queue;
    QString playing;
    void appendForSelection(const QVector<vlc::playlist::Media> &medias, Token token)
    {
        assert(intent.accepts(token));
        queue += medias;
        playing = QUrl(qfu(medias.first().raw()->psz_uri)).toLocalFile();
    }
    void replaceAndPlay(const QVector<vlc::playlist::Media> &medias, int start, Token token)
    {
        assert(intent.accepts(token));
        queue = medias;
        playing = QUrl(qfu(medias[start].raw()->psz_uri)).toLocalFile();
    }
};
class MediaLib {
public:
    using PlayToken = Controller::Token;
    vlc_medialibrary_t ml;
    Controller controller, *m_playlistController = &controller;
    int failures = 0;
    bool acceptsPlaybackSelection(PlayToken token) const { return controller.intent.accepts(token); }
    void playbackSelectionUnavailable(PlayToken token) { assert(acceptsPlaybackSelection(token)); ++failures; }
    std::function<void()> pending;
    template<class Context, class F, class G>
    void runOnMLThread(MediaLib *, F worker, G ui)
    {
        Context ctx;
        worker(&ml, ctx);
        pending = [ctx = std::move(ctx), ui]() mutable { ui(1, ctx); };
    }
    void playFrom(const QVariantList &, int, PlayToken);
    void finish() { auto done = std::move(pending); pending = {}; if (done) done(); }
};
""" + method("void MediaLib::playFrom(") + r"""

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    assert(tmp.isValid());
    MediaLib ml;
    const auto first = tmp.filePath("selected.wav");
    const auto other = tmp.filePath("neighbor.wav");
    for (const auto &path : {first, other})
    {
        QFile f(path);
        assert(f.open(QIODevice::WriteOnly));
    }
    ml.ml.files.insert(2, other);
    ml.ml.files.insert(3, tmp.filePath("absent.wav"));
    ml.ml.files.insert(4, first);
    const auto id = [](int n) { return QVariant::fromValue(MLItemId{n}); };

    auto &c = ml.controller;
    c.queue << vlc::playlist::Media(other);
    // Queue edit while the model resolves, before conversion even starts.
    auto token = c.intent.begin(true);
    c.intent.queueEdited();
    ml.playFrom({id(2), id(4)}, 1, token);
    ml.finish();
    assert(c.queue.size() == 2 && c.playing == first);
    // Queue edit during conversion: no replacement and no neighboring play.
    token = c.intent.begin(true);
    ml.playFrom({id(2), id(4)}, 1, token);
    c.intent.queueEdited();
    ml.finish();
    assert(c.queue.size() == 3 && c.playing == first);
    // Later explicit action or clear suppresses the obsolete click.
    token = c.intent.begin(true);
    ml.playFrom({id(2), id(4)}, 1, token);
    c.intent.begin();
    c.playing = other;
    ml.finish();
    assert(c.queue.size() == 3 && c.playing == other);
    token = c.intent.begin(true);
    ml.playFrom({id(2), id(4)}, 1, token);
    c.intent.queueCleared();
    c.queue.clear();
    ml.finish();
    assert(c.queue.isEmpty());
    // Missing selected file cannot start a neighbor, even after a queue edit.
    token = c.intent.begin(true);
    ml.playFrom({id(2), id(3)}, 1, token);
    c.intent.queueEdited();
    ml.finish();
    assert(c.queue.isEmpty() && ml.failures == 1);
    // Unchanged queue still replaces with the full list at selected index.
    token = c.intent.begin(true);
    ml.playFrom({id(2), id(4)}, 1, token);
    ml.finish();
    assert(c.queue.size() == 2 && c.playing == first);
}
"""

def flags(name, option):
    return shlex.split(os.environ.get(name) or subprocess.check_output(
        ["pkg-config", option, "Qt6Core"], text=True))

with TemporaryDirectory() as temp:
    cpp = Path(temp) / "append.cpp"
    binary = Path(temp) / "append"
    cpp.write_text(fixture)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    f"-I{qt}", *flags("QT_CFLAGS", "--cflags"), str(cpp),
                    *flags("QT_LIBS", "--libs"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print("ML playFrom queue edit: PASS")
