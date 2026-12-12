/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TRICKWEB360_NETSURF_L1_FRONTEND_H
#define TRICKWEB360_NETSURF_L1_FRONTEND_H

#include <stdint.h>
#include "utils/errors.h"

struct gui_window_table;
struct gui_fetch_table;
struct gui_bitmap_table;
struct gui_layout_table;

/* All calls and callbacks must run on the NetSurf thread. */
nserror browser_netsurf_l1_register(struct gui_window_table *window,
    struct gui_fetch_table *fetch, struct gui_bitmap_table *bitmap,
    struct gui_layout_table *layout);
/* Initialise with a memory-only cache after registering the frontend.
 * A NetSurf initialisation error is terminal for this core instance. */
nserror browser_netsurf_l1_start(struct gui_window_table *window,
    struct gui_fetch_table *fetch, struct gui_bitmap_table *bitmap,
    struct gui_layout_table *layout);
nserror browser_netsurf_l1_schedule(int delay_ms, void (*callback)(void *), void *context);
void browser_netsurf_l1_pump(void);

#endif
