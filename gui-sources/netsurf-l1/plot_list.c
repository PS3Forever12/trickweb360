// SPDX-License-Identifier: GPL-2.0-only
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "plot_list.h"
#include "text_layout.h"

enum { MAX_COMMANDS = 60000, MAX_PAYLOAD = 4 * 1024 * 1024 };

static int low(int a, int b) { return a < b ? a : b; }
static int high(int a, int b) { return a > b ? a : b; }

static int coord(double x)
{
    if (x >= INT_MAX)
        return INT_MAX;
    if (x <= INT_MIN)
        return INT_MIN;
    return (int)x;
}

static struct rect intersection(struct rect a, struct rect b)
{
    const int x0 = low(high(a.x0, b.x0), b.x1);
    const int y0 = low(high(a.y0, b.y0), b.y1);
    return (struct rect){ x0, y0, high(x0, low(a.x1, b.x1)), high(y0, low(a.y1, b.y1)) };
}

static struct rect outset(struct rect r, const plot_style_t *style)
{
    const double pad = style->stroke_type == PLOT_OP_TYPE_NONE ? 0 :
        ceil(plot_style_fixed_to_double(style->stroke_width) / 2);
    return (struct rect){ coord(r.x0 - pad), coord(r.y0 - pad),
                          coord(r.x1 + pad), coord(r.y1 + pad) };
}

void plot_list_reset(struct plot_list *list, struct rect viewport)
{
    for (size_t i = 0; i < list->count; ++i) {
        struct plot_op *op = &list->ops[i];
        switch (op->kind) {
        case PLOT_POLYGON: free(op->data.polygon.points); break;
        case PLOT_PATH: free(op->data.path.points); break;
        case PLOT_GROUP_START: free(op->data.group); break;
        default: break;
        }
    }
    list->count = list->payload = 0;
    memset(list->types, 0, sizeof(list->types));
    list->viewport = list->clip = viewport;
    list->error = NSERROR_OK;
}

void plot_list_destroy(struct plot_list *list)
{
    plot_list_reset(list, (struct rect){0});
    free(list->ops);
    *list = (struct plot_list){0};
}

static nserror append(struct plot_list *list, struct plot_op op)
{
    if (list->error != NSERROR_OK)
        return list->error;
    if (list->count >= MAX_COMMANDS)
        return list->error = NSERROR_NOSPACE;
    if (list->count == list->capacity) {
        const size_t capacity = list->capacity ? list->capacity * 2 : 256;
        const size_t next = capacity < MAX_COMMANDS ? capacity : MAX_COMMANDS;
        struct plot_op *ops = realloc(list->ops, next * sizeof(*ops));
        if (!ops)
            return list->error = NSERROR_NOMEM;
        list->ops = ops;
        list->capacity = next;
    }
    list->ops[list->count++] = op;
    ++list->types[op.kind];
    return NSERROR_OK;
}

static nserror clip(const struct redraw_context *ctx, const struct rect *bounds)
{
    struct plot_list *list = ctx->priv;
    list->clip = intersection(*bounds, list->viewport);
    return append(list, (struct plot_op){ .kind = PLOT_CLIP, .bbox = list->clip });
}

static nserror primitive(const struct redraw_context *ctx, const plot_style_t *style,
                         const struct rect *r, enum plot_kind kind)
{
    const struct rect bounds = { low(r->x0, r->x1), low(r->y0, r->y1),
                                 high(r->x0, r->x1), high(r->y0, r->y1) };
    return append(ctx->priv, (struct plot_op){ .kind = kind, .bbox = outset(bounds, style),
                                              .data.primitive = { *style, *r } });
}

static nserror rectangle(const struct redraw_context *ctx, const plot_style_t *style, const struct rect *r)
{
    return primitive(ctx, style, r, PLOT_RECT);
}

static nserror line(const struct redraw_context *ctx, const plot_style_t *style, const struct rect *r)
{
    return primitive(ctx, style, r, PLOT_LINE);
}

static nserror circle(const struct redraw_context *ctx, const plot_style_t *style,
                      int x, int y, int radius, int from, int to, enum plot_kind kind)
{
    const double r = high(0, radius);
    const struct rect bounds = { coord(x-r), coord(y-r), coord(x+r), coord(y+r) };
    return append(ctx->priv, (struct plot_op){ .kind = kind, .bbox = outset(bounds, style),
                                              .data.circle = { *style, x, y, radius, from, to } });
}

static nserror arc(const struct redraw_context *ctx, const plot_style_t *s, int x, int y, int r, int a, int b)
{
    return circle(ctx, s, x, y, r, a, b, PLOT_ARC);
}

static nserror disc(const struct redraw_context *ctx, const plot_style_t *s, int x, int y, int r)
{
    return circle(ctx, s, x, y, r, 0, 0, PLOT_DISC);
}

static void *copy_payload(struct plot_list *list, const void *data, size_t count, size_t stride)
{
    if (list->error != NSERROR_OK)
        return NULL;
    if (count > (MAX_PAYLOAD - list->payload) / stride) {
        list->error = NSERROR_NOSPACE;
        return NULL;
    }
    const size_t bytes = count * stride;
    void *copy = malloc(bytes ? bytes : 1);
    if (!copy) {
        list->error = NSERROR_NOMEM;
        return NULL;
    }
    if (bytes)
        memcpy(copy, data, bytes);
    list->payload += bytes;
    return copy;
}

static nserror polygon(const struct redraw_context *ctx, const plot_style_t *style,
                       const int *p, unsigned n)
{
    struct plot_list *list = ctx->priv;
    int *points = copy_payload(list, p, n, 2 * sizeof(*p));
    if (!points)
        return list->error;
    struct rect r = {0};
    if (n)
        r = (struct rect){ p[0], p[1], p[0], p[1] };
    for (size_t i = 0; i < n; ++i) {
        r.x0 = low(r.x0, p[i*2]);
        r.y0 = low(r.y0, p[i*2+1]);
        r.x1 = high(r.x1, p[i*2]);
        r.y1 = high(r.y1, p[i*2+1]);
    }
    const nserror error = append(list, (struct plot_op){ .kind = PLOT_POLYGON,
        .bbox = outset(r, style), .data.polygon = { *style, n, points } });
    if (error != NSERROR_OK)
        free(points);
    return error;
}

static bool path_bounds(const float *p, unsigned n, const float m[6], struct rect *r)
{
    bool point = false;
    for (unsigned i = 0; i < n;) {
        const float token = p[i++];
        unsigned pairs;
        if (token == PLOTTER_PATH_CLOSE)
            pairs = 0;
        else if (token == PLOTTER_PATH_MOVE || token == PLOTTER_PATH_LINE)
            pairs = 1;
        else if (token == PLOTTER_PATH_BEZIER)
            pairs = 3;
        else
            return false;
        if (pairs > (n - i) / 2)
            return false;
        while (pairs--) {
            const double x = (double)m[0] * p[i] + (double)m[2] * p[i+1] + m[4];
            const double y = (double)m[1] * p[i] + (double)m[3] * p[i+1] + m[5];
            i += 2;
            if (!isfinite(x) || !isfinite(y))
                return false;
            const struct rect bound = { coord(floor(x)), coord(floor(y)),
                                        coord(ceil(x)), coord(ceil(y)) };
            if (!point) {
                *r = bound;
                point = true;
            } else {
                *r = (struct rect){ low(r->x0, bound.x0), low(r->y0, bound.y0),
                                    high(r->x1, bound.x1), high(r->y1, bound.y1) };
            }
        }
    }
    return true;
}

static nserror path(const struct redraw_context *ctx, const plot_style_t *style,
                    const float *p, unsigned n, const float m[6])
{
    struct plot_list *list = ctx->priv;
    float *points = copy_payload(list, p, n, sizeof(*p));
    if (!points)
        return list->error;
    static const float identity[6] = { 1, 0, 0, 1, 0, 0 };
    if (!m)
        m = identity;
    struct rect r = {0};
    if (!path_bounds(p, n, m, &r)) {
        free(points);
        return list->error = NSERROR_BAD_PARAMETER;
    }
    struct plot_op op = { .kind = PLOT_PATH, .bbox = outset(r, style),
                           .data.path = { .style = *style, .count = n, .points = points } };
    memcpy(op.data.path.matrix, m, sizeof(op.data.path.matrix));
    const nserror error = append(list, op);
    if (error != NSERROR_OK)
        free(points);
    return error;
}

static nserror bitmap(const struct redraw_context *ctx, struct bitmap *image, int x, int y,
                      int w, int h, colour bg, bitmap_flags_t flags)
{
    struct plot_list *list = ctx->priv;
    struct rect bounds = { x, y, coord((double)x + w), coord((double)y + h) };
    if (flags & BITMAPF_REPEAT_X) {
        bounds.x0 = list->clip.x0;
        bounds.x1 = list->clip.x1;
    }
    if (flags & BITMAPF_REPEAT_Y) {
        bounds.y0 = list->clip.y0;
        bounds.y1 = list->clip.y1;
    }
    return append(list, (struct plot_op){ .kind = PLOT_BITMAP, .bbox = bounds,
        .data.bitmap = { image, x, y, w, h, bg, flags } });
}

static nserror text(const struct redraw_context *ctx, const plot_font_style_t *font,
                    int x, int y, const char *bytes, size_t length)
{
    struct plot_list *list = ctx->priv;
    if (list->error != NSERROR_OK)
        return list->error;
    struct rect bounds;
    const nserror error = browser_netsurf_text_bounds(font, bytes, length, &bounds);
    if (error != NSERROR_OK)
        return list->error = error;
    return append(list, (struct plot_op){ .kind = PLOT_TEXT,
        .bbox = { coord((double)x + bounds.x0), coord((double)y + bounds.y0),
                  coord((double)x + bounds.x1), coord((double)y + bounds.y1) },
        .data.text = { *font, x, y, bytes, length } });
}

static nserror group_start(const struct redraw_context *ctx, const char *name)
{
    struct plot_list *list = ctx->priv;
    char *copy = copy_payload(list, name, strlen(name) + 1, 1);
    if (!copy)
        return list->error;
    const nserror error = append(list, (struct plot_op){ .kind = PLOT_GROUP_START,
        .bbox = list->clip, .data.group = copy });
    if (error != NSERROR_OK)
        free(copy);
    return error;
}

static nserror group_end(const struct redraw_context *ctx)
{
    const struct plot_list *list = ctx->priv;
    return append(ctx->priv, (struct plot_op){ .kind = PLOT_GROUP_END, .bbox = list->clip });
}

const struct plotter_table browser_netsurf_plotters = {
    .clip = clip, .rectangle = rectangle, .line = line, .polygon = polygon,
    .path = path, .bitmap = bitmap, .text = text, .arc = arc, .disc = disc,
    .group_start = group_start, .group_end = group_end, .flush = NULL, .option_knockout = false,
};
