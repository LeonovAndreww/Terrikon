// SPDX-License-Identifier: GPL-2.0-or-later
#include <vlc_common.h>
#include <vlc_media_library.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <iterator>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" {
libvlc_int_t *libvlc_InternalCreate();
int libvlc_InternalInit(libvlc_int_t *, int, const char *[]);
void libvlc_InternalCleanup(libvlc_int_t *);
void libvlc_InternalDestroy(libvlc_int_t *);
}

static libvlc_int_t *openCore(const char *profile)
{
    assert(setenv("VLC_USERDATA_PATH", profile, 1) == 0);
    const char *opts[] = {"ml-shutdown", "--ignore-config", "--media-library",
                          "--no-ml-network-discovery", "--no-auto-preparse", "--ml-verbose", "--verbose=2"};
    auto *core = libvlc_InternalCreate();
    assert(core && libvlc_InternalInit(core, std::size(opts), opts) == VLC_SUCCESS);
    return core;
}

static void closeCore(libvlc_int_t *core)
{
    libvlc_InternalCleanup(core);
    libvlc_InternalDestroy(core);
}

static void checkLibrary(libvlc_int_t *core, const char *mrl, bool create)
{
    auto *ml = vlc_ml_instance_get(core);
    assert(ml);
    bool network = true;
    assert(vlc_ml_defer_network_discovery(ml, true) == VLC_SUCCESS);
    assert(vlc_ml_has_network_entry_points(ml, &network) == VLC_SUCCESS && !network);
    auto *roots = vlc_ml_list_entry_points(ml, nullptr);
    assert(roots && roots->i_nb_items == 0);
    vlc_ml_folder_list_release(roots);
    if (create) {
        auto *item = vlc_ml_new_external_media(ml, mrl);
        assert(item);
        auto id = item->i_id;
        vlc_ml_media_release(item);
        assert(vlc_ml_media_set_type(ml, id, VLC_ML_MEDIA_TYPE_VIDEO) == VLC_SUCCESS);
        assert(vlc_ml_media_update_progress(ml, id, .37) == VLC_SUCCESS);
    }
    auto *item = vlc_ml_get_media_by_mrl(ml, mrl);
    assert(item && std::abs(item->f_progress - .37) < .001);
    vlc_ml_media_release(item);
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    const std::string profile = argv[2];
    const char *mrl = argv[3];
    if (!std::strcmp(argv[1], "busy")) {
        assert(mkdir((profile + "/ml").c_str(), 0700) == 0);
        assert(mkdir((profile + "/ml/mlstorage").c_str(), 0700) == 0);
        int fd = open((profile + "/ml/mlstorage/ml.lock").c_str(),
                      O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        assert(fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0);
        auto *core = openCore(profile.c_str());
        assert(!vlc_ml_instance_get(core));
        closeCore(core);
        close(fd);
    } else if (!std::strcmp(argv[1], "overlap")) {
        auto *first = openCore(profile.c_str());
        checkLibrary(first, mrl, true);
        // Same DB refuses a second owner; the global logger is already replaced.
        auto *busy = openCore(profile.c_str());
        assert(!vlc_ml_instance_get(busy));
        closeCore(busy);
        checkLibrary(first, mrl, false);
        const std::string other = profile + "/other";
        assert(mkdir(other.c_str(), 0700) == 0);
        auto *second = openCore(other.c_str());
        checkLibrary(second, mrl, true);
        closeCore(second);
        checkLibrary(first, mrl, false);
        closeCore(first);
    } else {
        assert(!std::strcmp(argv[1], "reopen"));
        for (int i = 0; i < 5; ++i) {
            auto *core = openCore(profile.c_str());
            checkLibrary(core, mrl, i == 0);
            closeCore(core);
        }
    }
    // The original bug occurs after returning from main, at DSO finalization.
    std::fprintf(stderr, "PASS %s: operations and cleanup complete\n", argv[1]);
}
