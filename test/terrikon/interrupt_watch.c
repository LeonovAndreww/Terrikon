/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <vlc_common.h>
#include <vlc_interrupt.h>
#include "../../src/misc/interrupt.h"

#include <assert.h>

static void wake(void *data)
{
    unsigned *calls = data;
    ++*calls;
}

int main(void)
{
    vlc_interrupt_t *ctx = vlc_interrupt_create();
    assert(ctx != NULL);
    assert(vlc_interrupt_set(ctx) == NULL);

    bool pending = true;
    unsigned calls = 0;
    assert(vlc_interrupt_watch_start(wake, &calls, &pending));
    assert(!pending && calls == 0);
    vlc_interrupt_raise(ctx);
    assert(calls == 1);
    vlc_interrupt_watch_stop();

    // A raise before entering an OS wait must not silently arm a watch.
    assert(!vlc_interrupt_watch_start(wake, &calls, &pending));
    assert(pending && calls == 1);
    // The watcher does not consume the interruption; the next normal
    // interruptible wait still sees it.
    vlc_interrupt_register(wake, &calls);
    assert(calls == 2);
    assert(vlc_interrupt_unregister() == EINTR);

    assert(vlc_interrupt_watch_start(wake, &calls, &pending));
    assert(!pending);
    vlc_interrupt_watch_stop();
    vlc_interrupt_kill(ctx);
    assert(!vlc_interrupt_watch_start(wake, &calls, &pending));
    assert(pending);

    assert(vlc_interrupt_set(NULL) == ctx);
    vlc_interrupt_destroy(ctx);
    return 0;
}
