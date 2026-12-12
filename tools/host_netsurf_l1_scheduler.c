/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "netsurf_l1_frontend.h"

static void increment(void *context)
{
    ++*(unsigned *)context;
}

int main(void)
{
    unsigned fired = 0, canceled = 0;
    assert(browser_netsurf_l1_schedule(60000, increment, &fired) == NSERROR_OK);
    assert(browser_netsurf_l1_schedule(0, increment, &fired) == NSERROR_OK);
    assert(browser_netsurf_l1_schedule(0, increment, &canceled) == NSERROR_OK);
    assert(browser_netsurf_l1_schedule(-1, increment, &canceled) == NSERROR_OK);
    browser_netsurf_l1_pump();
    browser_netsurf_l1_pump();
    assert(fired == 1 && canceled == 0);
    puts("P1 scheduler: reschedule, cancellation and single dispatch OK");
}
