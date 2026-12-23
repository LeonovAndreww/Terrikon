/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "config.h"
#include <vlc_common.h>
#include <vlc/vlc.h>
#include <vlc_media_source.h>
#include <vlc_url.h>
#include <vlc_threads.h>
#include "../../lib/libvlc_internal.h"
#include <assert.h>
#include <stdatomic.h>

struct result {
    int status;
    atomic_uint count;
    vlc_sem_t ready;
};

static void ended(int status, void *opaque)
{
    struct result *res = opaque;
    res->status = status;
    atomic_fetch_add(&res->count, 1);
    vlc_sem_post(&res->ready);
}

static void wait_one(struct result *res)
{
    assert(vlc_sem_timedwait(&res->ready, vlc_tick_now() + VLC_TICK_FROM_SEC(3)) == 0);
    assert(atomic_load(&res->count) == 1);
}

static void verify_parse(vlc_preparser_t *parser, const char *dir, bool detach,
                         struct result *result)
{
    vlc_sem_init(&result->ready, 0);
    vlc_media_tree_t *tree = vlc_media_tree_New();
    assert(tree);
    char *uri = vlc_path2uri(dir, "directory");
    assert(uri);
    input_item_t *item = input_item_NewDirectory(uri, "Local browse fixture", ITEM_LOCAL);
    assert(item);
    free(uri);

    vlc_media_tree_Lock(tree);
    assert(vlc_media_tree_Add(tree, &tree->root, item));
    vlc_preparser_req *req = vlc_media_tree_PreparseWithCompletion(tree, parser, item, ended, result);
    assert(req);
    if (detach)
        assert(vlc_media_tree_Remove(tree, item));
    vlc_media_tree_Unlock(tree);

    if (detach)
        (void)vlc_preparser_Cancel(parser, req);
    vlc_preparser_req_Release(req);
    input_item_Release(item);
    if (detach)
        vlc_media_tree_Release(tree); // The queued work now owns the last reference.
    wait_one(result);
    if (!detach)
    {
        assert(result->status == VLC_SUCCESS);
        vlc_media_tree_Lock(tree);
        assert(tree->root.i_children == 1 && tree->root.pp_children[0]->i_children == 1);
        vlc_media_tree_Unlock(tree);
        vlc_media_tree_Release(tree);
    }
    else
        assert(result->status != VLC_SUCCESS);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *args[] = {"--ignore-config", "--no-media-library", "--no-plugins-cache"};
    libvlc_instance_t *vlc = libvlc_new(ARRAY_SIZE(args), args);
    assert(vlc);
    struct vlc_preparser_cfg cfg = {0};
    cfg.types = VLC_PREPARSER_TYPE_PARSE;
    cfg.max_parser_threads = 1;
    cfg.timeout = VLC_TICK_FROM_SEC(2);
    vlc_preparser_t *parser = vlc_preparser_New(VLC_OBJECT(vlc->p_libvlc_int), &cfg);
    assert(parser);
    struct result results[20] = {0};
    for (unsigned i = 0; i < ARRAY_SIZE(results); ++i)
        verify_parse(parser, argv[1], i % 2 == 1, &results[i]);
    vlc_preparser_Delete(parser);
    for (unsigned i = 0; i < ARRAY_SIZE(results); ++i)
        assert(atomic_load(&results[i].count) == 1);
    libvlc_release(vlc);
    puts("Real directory preparser: success, cancellation/removal and last external tree reference released.");
}
