// SPDX-License-Identifier: GPL-2.0-only
#ifndef TRICKWEB_NETSURF_PLOT_LIST_H
#define TRICKWEB_NETSURF_PLOT_LIST_H
#include <stdbool.h>
#include <stddef.h>
#include "utils/errors.h"
#include "netsurf/plotters.h"
#include "netsurf/plot_style.h"

enum plot_kind {
    PLOT_CLIP, PLOT_RECT, PLOT_LINE, PLOT_POLYGON, PLOT_PATH, PLOT_BITMAP,
    PLOT_TEXT, PLOT_ARC, PLOT_DISC, PLOT_GROUP_START, PLOT_GROUP_END, PLOT_COUNT
};

struct plot_op {
    enum plot_kind kind;
    struct rect bbox;
    union {
        struct { plot_style_t style; struct rect coordinates; } primitive;
        struct { plot_style_t style; int x, y, radius, from, to; } circle;
        struct { plot_style_t style; unsigned count; int *points; } polygon;
        struct { plot_style_t style; unsigned count; float *points; float matrix[6]; } path;
        struct { struct bitmap *image; int x, y, w, h; colour bg; bitmap_flags_t flags; } bitmap;
        struct { plot_font_style_t font; int x, y; const char *bytes; size_t length; } text;
        char *group;
    } data;
};

/* Text, font family references and bitmaps are borrowed from the current
 * document. Reset before pumping events, changing layout or destroying it. */
struct plot_list {
    struct plot_op *ops;
    size_t count, capacity, payload;
    size_t types[PLOT_COUNT];
    struct rect viewport, clip;
    nserror error;
};

extern const struct plotter_table browser_netsurf_plotters;
void plot_list_reset(struct plot_list *list, struct rect viewport);
void plot_list_destroy(struct plot_list *list);
#endif
