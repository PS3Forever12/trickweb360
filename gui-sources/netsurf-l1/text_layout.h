// SPDX-License-Identifier: GPL-2.0-only
#ifndef TRICKWEB_NETSURF_TEXT_LAYOUT_H
#define TRICKWEB_NETSURF_TEXT_LAYOUT_H
#include <stddef.h>
#include "utils/errors.h"
#include "netsurf/layout.h"

extern struct gui_layout_table browser_netsurf_text_layout;
nserror browser_netsurf_text_init(void);
void browser_netsurf_text_destroy(void);
struct plot_font_style;
struct rect;
nserror browser_netsurf_text_bounds(const struct plot_font_style *style,
    const char *text, size_t length, struct rect *bounds);
int browser_netsurf_text_test(int *width, size_t *split);
#endif
