/* SPDX-License-Identifier: GPL-2.0-only */
#include "netsurf_l1_frontend.h"

#include <stddef.h>
#include <time.h>
#include "netsurf/misc.h"
#include "netsurf/netsurf.h"
#include "desktop/gui_table.h"
#include "desktop/gui_internal.h"
#include "utils/nsoption.h"

enum { job_capacity = 128 };

struct scheduled_job {
    void (*callback)(void *);
    void *context;
    uint64_t deadline;
};

static struct scheduled_job jobs[job_capacity];

static int monotonic_ms(uint64_t *result)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return -1;

    *result = (uint64_t)time.tv_sec * 1000 + (uint64_t)time.tv_nsec / 1000000;
    return 0;
}

nserror browser_netsurf_l1_schedule(int delay_ms, void (*callback)(void *), void *context)
{
    if (!callback)
        return NSERROR_BAD_PARAMETER;

    struct scheduled_job *slot = NULL;
    for (size_t i = 0; i < job_capacity; ++i) {
        struct scheduled_job *job = &jobs[i];
        if (job->callback == callback && job->context == context) {
            slot = job;
            break;
        }
        if (!job->callback && !slot)
            slot = job;
    }
    if (delay_ms < 0) {
        if (slot)
            slot->callback = NULL;
        return NSERROR_OK;
    }
    if (!slot)
        return NSERROR_NOSPACE;

    uint64_t now;
    if (monotonic_ms(&now) != 0)
        return NSERROR_INIT_FAILED;

    *slot = (struct scheduled_job){ callback, context, now + (unsigned)delay_ms };
    return NSERROR_OK;
}

void browser_netsurf_l1_pump(void)
{
    uint64_t now;
    if (monotonic_ms(&now) != 0)
        return;

    // Bound a pump so immediate continuations cannot monopolise the thread.
    for (size_t dispatched = 0; dispatched < job_capacity; ++dispatched) {
        struct scheduled_job *next = NULL;
        for (size_t i = 0; i < job_capacity; ++i) {
            struct scheduled_job *job = &jobs[i];
            if (job->callback && job->deadline <= now &&
                (!next || job->deadline < next->deadline))
                next = job;
        }
        if (!next)
            break;

        const struct scheduled_job job = *next;
        next->callback = NULL;
        job.callback(job.context);
    }
}

nserror browser_netsurf_l1_register(struct gui_window_table *window,
    struct gui_fetch_table *fetch, struct gui_bitmap_table *bitmap,
    struct gui_layout_table *layout)
{
    static struct gui_misc_table misc = { .schedule = browser_netsurf_l1_schedule };
    static struct netsurf_table frontend;
    static int registered;
    if (registered)
        return NSERROR_INIT_FAILED;

    // netsurf_register supplies optional tables, including the null backing
    // store. The llcache itself keeps source objects in memory.
    frontend = (struct netsurf_table){
        .misc = &misc, .window = window, .fetch = fetch,
        .bitmap = bitmap, .layout = layout
    };
    const nserror error = netsurf_register(&frontend);
    if (error != NSERROR_OK)
        return error;
    if (guit != &frontend)
        return NSERROR_INIT_FAILED;
    registered = 1;
    return NSERROR_OK;
}


nserror browser_netsurf_l1_start(struct gui_window_table *window,
    struct gui_fetch_table *fetch, struct gui_bitmap_table *bitmap,
    struct gui_layout_table *layout)
{
    if (guit)
        return NSERROR_INIT_FAILED;

    nserror error = nsoption_init(NULL, NULL, NULL);
    if (error != NSERROR_OK)
        return error;

    nsoption_set_uint(disc_cache_size, 0);
    error = browser_netsurf_l1_register(window, fetch, bitmap, layout);
    if (error != NSERROR_OK) {
        nsoption_finalise(NULL, NULL);
        return error;
    }

    return netsurf_init(NULL);
}
