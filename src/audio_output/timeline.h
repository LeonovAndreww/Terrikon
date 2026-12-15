/*****************************************************************************
 * timeline.h: map submitted PCM positions to media time
 *****************************************************************************
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *****************************************************************************/

#ifndef VLC_AOUT_TIMELINE_H
#define VLC_AOUT_TIMELINE_H

#include <math.h>
#include <stdint.h>
#include <stdbool.h>

#define AOUT_TIMELINE_CAPACITY 64

struct aout_timeline_segment
{
    int64_t begin;
    int64_t pts;
    float rate; /* zero: transport PCM with no qualified media time */
};

struct aout_timeline
{
    struct aout_timeline_segment segment[AOUT_TIMELINE_CAPACITY];
    unsigned head, count;
    int64_t report_floor;
    int64_t last_system, last_position, last_pts;
    bool has_report;
};

static inline void aout_timeline_reset(struct aout_timeline *t, int64_t floor)
{
    t->head = t->count = 0;
    t->report_floor = floor;
    t->has_report = false;
}

static inline void aout_timeline_barrier(struct aout_timeline *t, int64_t now)
{
    if (now > t->report_floor)
        t->report_floor = now;
}

static inline void aout_timeline_submit(struct aout_timeline *t,
                                        int64_t begin, int64_t pts, float rate)
{
    if (begin < 0)
        return;
    if (!isfinite(rate) || rate < 0.f)
        rate = 0.f;
    if (t->count)
    {
        unsigned last = (t->head + t->count - 1) % AOUT_TIMELINE_CAPACITY;
        if (begin <= t->segment[last].begin || t->segment[last].rate == rate)
            return;
    }
    /* Expire the oldest segment rather than permanently disabling timing.
     * Old observations cannot be interpreted as points in a newer segment. */
    if (t->count == AOUT_TIMELINE_CAPACITY)
    {
        t->head = (t->head + 1) % AOUT_TIMELINE_CAPACITY;
        --t->count;
    }
    t->segment[(t->head + t->count++) % AOUT_TIMELINE_CAPACITY] =
        (struct aout_timeline_segment){ begin, pts, rate };
}

static inline bool aout_timeline_observe(struct aout_timeline *t,
     int64_t system, int64_t position, int64_t submitted,
     int64_t *pts, float *rate)
{
    if (!t->count || system < t->report_floor ||
        position < t->segment[t->head].begin || position >= submitted ||
        (t->has_report &&
         (system <= t->last_system || position < t->last_position)))
        return false;
    unsigned retired = 0;
    while (retired + 1 < t->count &&
        position >= t->segment[(t->head + retired + 1) % AOUT_TIMELINE_CAPACITY].begin)
        ++retired;
    const unsigned i = (t->head + retired) % AOUT_TIMELINE_CAPACITY;
    const struct aout_timeline_segment *s = &t->segment[i];
    if (s->rate == 0.f)
        return false;
    const double delta = (position - s->begin) * (double)s->rate;
    if (!(delta < 0x1p63) || s->pts > INT64_MAX - (int64_t)delta)
        return false;
    const int64_t media = s->pts + (int64_t)delta;
    if (t->has_report && media <= t->last_pts)
        return false;
    t->head = i;
    t->count -= retired;
    t->last_system = system;
    t->last_position = position;
    t->last_pts = media;
    t->has_report = true;
    *pts = media;
    *rate = s->rate;
    return true;
}

#endif
