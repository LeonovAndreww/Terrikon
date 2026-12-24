#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify selected media cannot become a later neighbor during ML resolution."""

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
static void convertQVariantListToPlaylistMedias(vlc_medialibrary_t *ml, const QVariantList &ids,
        const QStringList &, QVector<vlc::playlist::Media> &medias)
{
    for (const QVariant &id : ids)
    {
        const auto path = ml->files.value(id.value<MLItemId>().id);
        if (!path.isEmpty()) medias.push_back(vlc::playlist::Media(path));
    }
}
""" + method("bool selectedMediaExists(") + r"""

struct Controller {
    struct Playlist { void *m_playlist = nullptr; };
    Playlist getPlaylist() { return {}; }
    QVector<vlc::playlist::Media> played;
    void appendForSelection(const QVector<vlc::playlist::Media> &medias, int)
    { played = medias; }
};
class MediaLib {
public:
    using PlayToken = int;
    vlc_medialibrary_t ml;
    Controller controller, *m_playlistController = &controller;
    int failures = 0;
    bool acceptsPlaybackSelection(PlayToken) const { return true; }
    bool acceptsPlaybackAppend(PlayToken) const { return true; }
    void playbackSelectionUnavailable(PlayToken) { ++failures; }
    template<class Context, class F, class G>
    void runOnMLThread(MediaLib *, F worker, G ui)
    {
        Context ctx;
        worker(&ml, ctx);
        ui(1, ctx);
    }
    void addAndPlay(const QVariantList &, const QStringList &, PlayToken, bool);
};
""" + method("void MediaLib::addAndPlay(const QVariantList& itemIdList, const QStringList &options, PlayToken selection, bool strict)") + r"""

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

    // Selected identity gone from the DB, or points to a missing file.
    ml.addAndPlay({id(1), id(2)}, {}, 1, true);
    assert(ml.failures == 1 && ml.controller.played.isEmpty());
    ml.addAndPlay({id(3), id(2)}, {}, 1, true);
    assert(ml.failures == 2 && ml.controller.played.isEmpty());

    QVariantList bulk{id(3)};
    for (int i = 0; i < 49; ++i) bulk << id(2);
    ml.addAndPlay(bulk, {}, 1, false);
    assert(ml.failures == 2 && ml.controller.played.size() == 49);
    ml.addAndPlay({id(1), id(3)}, {}, 1, false);
    assert(ml.failures == 3);

    // A missing nonselected row must not prevent legitimate playback.
    ml.addAndPlay({id(4), id(1), id(2)}, {}, 1, true);
    assert(ml.failures == 3 && ml.controller.played.size() == 2);
    assert(QUrl(qfu(ml.controller.played.first().raw()->psz_uri)).toLocalFile() == first);
    assert(QUrl(qfu(ml.controller.played.last().raw()->psz_uri)).toLocalFile() == other);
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
                    *flags("QT_CFLAGS", "--cflags"), str(cpp),
                    *flags("QT_LIBS", "--libs"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print("ML append selected identity: PASS")
