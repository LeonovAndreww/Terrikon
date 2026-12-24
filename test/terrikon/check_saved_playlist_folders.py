#!/usr/bin/env python3
"""Drive actual playlist and folder traversal functions with a local indexed-folder fixture."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[2]
qt = Path(os.environ.get("FOLDER_PLAYLIST_REPO", str(repo))) / "modules/gui/qt"

def region(source, start, stop):
    return source[source.index(start):source.index(stop, source.index(start))]

walk = region((qt / "terrikon/folder_tree.cpp").read_text(), "static bool visit(", "\n\n}")
walker = (qt / "terrikon/folder_tree.hpp").read_text()
policy = region(walker, "struct FolderMediaWalk", "\nvoid forEachFolderMedia") if "struct FolderMediaWalk" in walker else ""
playlist = (qt / "medialibrary/mlplaylistlistmodel.cpp").read_text()
start = "bool appendMediaIntoPlaylist" if "bool appendMediaIntoPlaylist" in playlist else "void appendMediaIntoPlaylist"
append = region(playlist, start, "bool appendSelectionToPlaylist" if "bool appendSelectionToPlaylist" in playlist else "} //anonymous namespace")

fixture = r'''
#include <QCoreApplication>
#include <QSet>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <atomic>
#include <cassert>
#include <cstdarg>
#include <functional>
#include <map>
#include <memory>
#include <vector>
#include <algorithm>
#include <cstdint>

enum { VLC_SUCCESS = 0, VLC_ML_SORTING_ALPHA, VLC_ML_PARENT_UNKNOWN, VLC_ML_PARENT_FOLDER,
       VLC_ML_LIST_SUBFOLDERS, VLC_ML_COUNT_SUBFOLDERS, VLC_ML_MEDIA_TYPE_AUDIO, VIDEO };
struct MLItemId { int64_t id; int type; };
struct vlc_ml_media_t { int64_t i_id; int i_type; };
struct vlc_ml_folder_t { int64_t i_id; bool b_banned; };
template<class T> struct List { size_t i_nb_items; std::vector<T> items; };
using vlc_ml_media_list_t = List<vlc_ml_media_t>;
using vlc_ml_folder_list_t = List<vlc_ml_folder_t>;
template<class T> using ml_unique_ptr = std::unique_ptr<T>;
template<class T, class L> const auto& ml_range_iterate(const L& l) { return l->items; }
struct vlc_ml_query_params_t { int i_sort = 0; size_t i_nbResults = 0, i_offset = 0; };
vlc_ml_query_params_t vlc_ml_query_params_create() { return {}; }
struct vlc_medialibrary_t {
    std::map<int64_t, std::vector<vlc_ml_media_t>> media;
    std::map<int64_t, std::vector<vlc_ml_folder_t>> folders;
    std::vector<int64_t> selected;
    int writes = 0;
    std::atomic_bool* cancelOnNested = nullptr;
};
vlc_ml_media_list_t* vlc_ml_list_media_of(vlc_medialibrary_t* ml, vlc_ml_query_params_t* p, int, int64_t id)
{
    if (id == 2 && ml->cancelOnNested)
        *ml->cancelOnNested = true;
    auto &all = ml->media[id];
    size_t begin = std::min(p->i_offset, all.size());
    size_t end = p->i_nbResults ? std::min(begin + p->i_nbResults, all.size()) : all.size();
    return new vlc_ml_media_list_t{end - begin, {all.begin() + begin, all.begin() + end}};
}
int vlc_ml_list(vlc_medialibrary_t* ml, int cmd, vlc_ml_query_params_t*, int64_t id, ...)
{
    va_list ap;
    va_start(ap, id);
    const auto &all = ml->folders[id];
    if (cmd == VLC_ML_COUNT_SUBFOLDERS)
        *va_arg(ap, size_t*) = all.size();
    else
        *va_arg(ap, vlc_ml_folder_list_t**) = new vlc_ml_folder_list_t{all.size(), all};
    va_end(ap);
    return VLC_SUCCESS;
}
int vlc_ml_playlist_append(vlc_medialibrary_t* ml, int64_t, const int64_t* ids, size_t count)
{
    ++ml->writes;
    ml->selected.insert(ml->selected.end(), ids, ids + count);
    return VLC_SUCCESS;
}
'''
tail = r'''
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    assert(tmp.isValid());
    QDir root(tmp.path());
    assert(root.mkpath("videos/season1/episode"));
    assert(root.mkpath("ignored"));
    for (const QString& name : {QStringLiteral("videos/main.mp4"),
        QStringLiteral("videos/season1/second.mp4"), QStringLiteral("videos/season1/episode/third.mp4"),
        QStringLiteral("ignored/other.mp4")}) {
        QFile file(root.filePath(name));
        assert(file.open(QIODevice::WriteOnly));
    }
    vlc_medialibrary_t ml;
    // The fixture represents the normal local index: immediate folder media
    // queries return only direct members, as in MediaLibrary::listFolder.
    ml.media[1] = {{10, VIDEO}};
    ml.media[2] = {{20, VIDEO}};
    ml.media[3] = {{30, VIDEO}, {31, VLC_ML_MEDIA_TYPE_AUDIO}};
    ml.media[4] = {{40, VIDEO}};
    ml.folders[1] = {{2, false}, {4, true}};
    ml.folders[2] = {{3, false}};
    std::atomic_bool cancelled = false;
'''
if start.startswith("bool"):
    tail += r'''
    assert(appendMediaIntoPlaylist(&ml, 99, {{1,VLC_ML_PARENT_FOLDER},{2,VLC_ML_PARENT_FOLDER},
                                          {30,VLC_ML_PARENT_UNKNOWN}}, cancelled));
    assert((ml.selected == std::vector<int64_t>{10,20,30}));
    assert(ml.writes == 1);
    ml.selected.clear();
    ml.writes = 0;
    ml.cancelOnNested = &cancelled;
    assert(!appendMediaIntoPlaylist(&ml, 99, {{1,VLC_ML_PARENT_FOLDER}}, cancelled));
    assert(ml.selected.empty() && ml.writes == 0);
    ml.cancelOnNested = nullptr;
    cancelled = false;
    // An ordinary folder with multiple result pages.
    ml.media[1].clear();
    for (int i = 100; i < 400; ++i)
        ml.media[1].push_back({i, VIDEO});
    assert(appendMediaIntoPlaylist(&ml, 99, {{1,VLC_ML_PARENT_FOLDER}}, cancelled));
    assert(ml.selected.size() == 302 && ml.selected.front() == 100 && ml.selected.back() == 30);
    terrikon::FolderMediaWalk limit;
    limit.media = limit.maxMedia;
    int processed = 0;
    assert(!terrikon::forEachFolderMedia(&ml, 1, [&](const vlc_ml_media_t &) {
        ++processed;
        return true;
    }, limit));
    assert(processed == 0);
    qInfo("Nested folder selection, overlaps, banned folder, audio filter, pagination, limit and cancellation: PASS");
'''
else:
    tail += r'''
    appendMediaIntoPlaylist(&ml,99,{{1,VLC_ML_PARENT_FOLDER}});
    if (ml.selected != std::vector<int64_t>{10,20,30}) {
        qCritical("Old saved playlist added only the direct folder member");
        return 1;
    }
'''
tail += "\n}\n"
with TemporaryDirectory() as d:
    source = Path(d) / "fixture.cpp"
    source.write_text(fixture + "\nnamespace terrikon {\n" + policy + "\n" + walk + "\n}\n" + append + tail)
    binary = Path(d) / "fixture"
    flags = lambda name, opt: shlex.split(os.environ[name]) if name in os.environ else shlex.split(subprocess.check_output(["pkg-config", opt, "Qt6Core"], text=True))
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC", *flags("QT_CFLAGS", "--cflags"), str(source), *flags("QT_LIBS", "--libs"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
