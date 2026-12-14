#include "layout_netsurf_core.h"

#include <stddef.h>
#include <stdio.h>
#include <libcss/libcss.h>
#include "content/handlers/html/box.h"
#include "content/handlers/html/box_inspect.h"

bool browser_netsurf_walk_boxes(struct box *root, browser_netsurf_box_sink sink,
    void *context)
{
    if (!root || !sink)
        return false;

    // Walk the structural tree once. box_coords resolves float containers
    // and scroll offsets without visiting the separate float list twice.
    struct box *node = root;
    for (;;) {
        struct browser_netsurf_box_geometry geometry;
        box_coords(node, &geometry.x, &geometry.y);
        geometry.width = node->width;
        geometry.height = node->height;
        if (!sink(context, node, &geometry))
            return false;

        if (node->children) {
            node = node->children;
            continue;
        }

        while (node != root && !node->next)
            node = node->parent;
        if (node == root)
            return true;
        node = node->next;
    }
}
