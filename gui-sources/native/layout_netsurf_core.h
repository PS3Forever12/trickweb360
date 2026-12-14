#ifndef TRICKWEB360_LAYOUT_NETSURF_CORE_H
#define TRICKWEB360_LAYOUT_NETSURF_CORE_H

#include <stdbool.h>

struct box;

struct browser_netsurf_box_geometry {
    int x;
    int y;
    int width;
    int height;
};

typedef bool (*browser_netsurf_box_sink)(void *context, const struct box *box,
    const struct browser_netsurf_box_geometry *geometry);

/* Call on the layout thread, with the matched stop after freeing documents. */
bool browser_netsurf_core_start(void);
void browser_netsurf_core_stop(void);

/* Coordinates are padding-edge origins, dimensions are content-box sizes. */
bool browser_netsurf_walk_boxes(struct box *root, browser_netsurf_box_sink sink,
    void *context);

#endif
