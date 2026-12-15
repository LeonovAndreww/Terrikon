/*****************************************************************************
 * timeline.c: tests for the submitted PCM timeline
 *****************************************************************************
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *****************************************************************************/

#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include "../../../src/audio_output/timeline.h"

int main(void)
{
    struct aout_timeline t;
    int64_t pts;
    float rate;

    aout_timeline_reset(&t, 100);
    aout_timeline_submit(&t, 0, 1000, 1.f);
    aout_timeline_submit(&t, 400, 1400, 2.f);
    aout_timeline_submit(&t, 700, 2000, 1.f);
    assert(!aout_timeline_observe(&t, 99, 100, 1000, &pts, &rate));
    assert(aout_timeline_observe(&t, 100, 100, 1000, &pts, &rate));
    assert(pts == 1100 && rate == 1.f);
    assert(aout_timeline_observe(&t, 101, 399, 1000, &pts, &rate));
    assert(pts == 1399 && rate == 1.f);
    assert(aout_timeline_observe(&t, 102, 400, 1000, &pts, &rate));
    assert(pts == 1400 && rate == 2.f);
    assert(aout_timeline_observe(&t, 103, 410, 1000, &pts, &rate));
    assert(pts == 1420 && rate == 2.f);
    assert(!aout_timeline_observe(&t, 102, 410, 1000, &pts, &rate));
    assert(!aout_timeline_observe(&t, 104, 409, 1000, &pts, &rate));
    assert(aout_timeline_observe(&t, 104, 700, 1000, &pts, &rate));
    assert(pts == 2000 && rate == 1.f);
    assert(!aout_timeline_observe(&t, 105, 1000, 1000, &pts, &rate));

    aout_timeline_submit(&t, 800, 0, 0.f);
    aout_timeline_submit(&t, 900, 2100, 1.f);
    assert(!aout_timeline_observe(&t, 105, 850, 1000, &pts, &rate));
    aout_timeline_barrier(&t, 200);
    assert(!aout_timeline_observe(&t, 199, 910, 1000, &pts, &rate));
    assert(aout_timeline_observe(&t, 200, 910, 1000, &pts, &rate));
    assert(pts == 2110 && rate == 1.f);

    aout_timeline_reset(&t, 300);
    aout_timeline_submit(&t, 0, -100, 1.f);
    assert(!aout_timeline_observe(&t, 299, 0, 1000, &pts, &rate));
    assert(aout_timeline_observe(&t, 300, 5, 1000, &pts, &rate));
    assert(pts == -95 && rate == 1.f);

    aout_timeline_reset(&t, 400);
    for (int i=0; i<256; ++i)
        aout_timeline_submit(&t, 100*i, 1000+200*i, i % 2 ? 1.f : 2.f);
    assert(t.count == AOUT_TIMELINE_CAPACITY);
    assert(!aout_timeline_observe(&t, 400, 500, 26000, &pts, &rate));
    assert(aout_timeline_observe(&t, 400, 25510, 26000, &pts, &rate));
    assert(pts == 52010 && rate == 1.f);
    assert(t.count == 1);

    aout_timeline_reset(&t, 0);
    aout_timeline_submit(&t, 0, INT64_MAX-10, 2.f);
    assert(!aout_timeline_observe(&t, 1, 6, 10, &pts, &rate));
    assert(aout_timeline_observe(&t, 1, 5, 10, &pts, &rate));
    assert(pts == INT64_MAX && rate == 2.f);
}
