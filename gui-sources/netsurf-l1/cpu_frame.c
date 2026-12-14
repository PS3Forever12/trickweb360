// SPDX-License-Identifier: GPL-2.0-only
#include "p7_trace.h"
#include <string.h>
#include "cpu_frame.h"
#include <math.h>
#include <time.h>
#include "plutovg-private.h"

/* CPU replay and the vendored compositor run on the browser thread. */
static struct raster_profile *active_profile;
static enum raster_phase active_phase;
static uint64_t last_ns;
static bool profile_plot_ops;

static uint64_t raster_time_ns(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (uint64_t)time.tv_sec * 1000000000 + time.tv_nsec;
}

enum raster_phase netsurf_raster_phase(enum raster_phase phase)
{
    const enum raster_phase previous = active_phase;
    if (active_profile) {
        const uint64_t now = raster_time_ns();
        active_profile->ns[previous] += now - last_ns;
        last_ns = now;
        active_phase = phase;
    }
    return previous;
}

void netsurf_raster_pixels(unsigned count)
{
    if (active_profile && active_phase == RASTER_FILL)
        active_profile->pixels += count;
}

void netsurf_raster_mask(bool hit)
{
    if (active_profile) {
        if (hit)
            ++active_profile->masks_hit;
        else
            ++active_profile->masks_new;
    }
}

void __real_plutovg_blend(plutovg_canvas_t *, const plutovg_span_buffer_t *);
void __wrap_plutovg_blend(plutovg_canvas_t *canvas, const plutovg_span_buffer_t *spans)
{
    /* The clear is outside the plot list, and SVG source surfaces are not the destination. */
    if (!active_profile || !profile_plot_ops || active_phase != RASTER_OTHER) {
        __real_plutovg_blend(canvas, spans);
        return;
    }
    const enum raster_phase previous = netsurf_raster_phase(RASTER_FILL);
    __real_plutovg_blend(canvas, spans);
    netsurf_raster_phase(previous);
}

void __real_plutovg_span_buffer_intersect(plutovg_span_buffer_t *, const plutovg_span_buffer_t *, const plutovg_span_buffer_t *);
void __wrap_plutovg_span_buffer_intersect(plutovg_span_buffer_t *out, const plutovg_span_buffer_t *a,
                                        const plutovg_span_buffer_t *b)
{
    if (active_phase == RASTER_CLIP || active_phase == RASTER_LOCK) {
        __real_plutovg_span_buffer_intersect(out, a, b);
        return;
    }
    const enum raster_phase previous = netsurf_raster_phase(RASTER_CLIP);
    __real_plutovg_span_buffer_intersect(out, a, b);
    netsurf_raster_phase(previous);
}

static void color(plutovg_canvas_t *canvas, colour value)
{
    plutovg_canvas_set_rgba(canvas, (value & 255) / 255.0f,
                            ((value >> 8) & 255) / 255.0f,
                            ((value >> 16) & 255) / 255.0f, (255 - (value >> 24)) / 255.0f);
}

static bool paint(plutovg_canvas_t *canvas, const plot_style_t *style)
{
    const bool fill = style->fill_type != PLOT_OP_TYPE_NONE;
    const bool stroke = style->stroke_type != PLOT_OP_TYPE_NONE;
    if (fill) {
        color(canvas, style->fill_colour);
        plutovg_canvas_fill_preserve(canvas);
    }
    if (stroke) {
        color(canvas, style->stroke_colour);
        float width = plot_style_fixed_to_float(style->stroke_width);
        width = width > 0 ? width : 1;
        plutovg_canvas_set_line_width(canvas, width);
        const float spacing = style->stroke_type == PLOT_OP_TYPE_DOT ? width : 3 * width;
        const float dashes[] = { spacing, spacing };
        const bool dashed = style->stroke_type == PLOT_OP_TYPE_DOT || style->stroke_type == PLOT_OP_TYPE_DASH;
        plutovg_canvas_set_dash(canvas, 0, dashed ? dashes : NULL, dashed ? 2 : 0);
        plutovg_canvas_stroke(canvas);
    }
    return fill || stroke;
}

static bool draw_bitmap(plutovg_canvas_t *canvas, const struct plot_op *op)
{
    const int w = op->data.bitmap.w, h = op->data.bitmap.h;
    if (w <= 0 || h <= 0 || !op->data.bitmap.image)
        return false;
    const enum raster_phase previous = netsurf_raster_phase(RASTER_LOCK);
    plutovg_surface_t *image = netsurf_cpu_bitmap_surface(op->data.bitmap.image);
    netsurf_raster_phase(previous);
    if (!image)
        return false;
    plutovg_matrix_t matrix;
    plutovg_matrix_init(&matrix, (float)w / plutovg_surface_get_width(image), 0, 0,
                        (float)h / plutovg_surface_get_height(image), op->data.bitmap.x, op->data.bitmap.y);
    plutovg_canvas_set_texture(canvas, image, op->data.bitmap.flags ? PLUTOVG_TEXTURE_TYPE_TILED :
                               PLUTOVG_TEXTURE_TYPE_PLAIN, 1, &matrix);
    const struct rect *r = &op->bbox;
    plutovg_canvas_fill_rect(canvas, r->x0, r->y0, (float)r->x1 - r->x0, (float)r->y1 - r->y0);
    return true;
}

static void polygon(plutovg_canvas_t *canvas, const struct plot_op *op)
{
    const int *p = op->data.polygon.points;
    if (!op->data.polygon.count)
        return;
    plutovg_canvas_move_to(canvas, p[0], p[1]);
    for (unsigned i = 1; i < op->data.polygon.count; ++i)
        plutovg_canvas_line_to(canvas, p[2*i], p[2*i+1]);
    plutovg_canvas_close_path(canvas);
}

static void path(plutovg_canvas_t *canvas, const struct plot_op *op)
{
    const float *p = op->data.path.points;
    const float *m = op->data.path.matrix;
    for (unsigned i = 0; i < op->data.path.count;) {
        const int command = (int)p[i++];
        float x[3], y[3];
        const unsigned pairs = command == PLOTTER_PATH_CLOSE ? 0 : command == PLOTTER_PATH_BEZIER ? 3 : 1;
        for (unsigned j = 0; j < pairs; ++j, i += 2) {
            x[j] = m[0] * p[i] + m[2] * p[i+1] + m[4];
            y[j] = m[1] * p[i] + m[3] * p[i+1] + m[5];
        }
        switch (command) {
        case PLOTTER_PATH_MOVE: plutovg_canvas_move_to(canvas, x[0], y[0]); break;
        case PLOTTER_PATH_LINE: plutovg_canvas_line_to(canvas, x[0], y[0]); break;
        case PLOTTER_PATH_BEZIER: plutovg_canvas_cubic_to(canvas, x[0], y[0], x[1], y[1], x[2], y[2]); break;
        case PLOTTER_PATH_CLOSE: plutovg_canvas_close_path(canvas); break;
        }
    }
}

static bool geometry(plutovg_canvas_t *canvas, const struct plot_op *op)
{
    plutovg_canvas_new_path(canvas);
    switch (op->kind) {
    case PLOT_RECT:
    case PLOT_LINE: {
        const struct rect r = op->data.primitive.coordinates;
        if (op->kind == PLOT_RECT) {
            plutovg_canvas_rect(canvas, r.x0, r.y0, (float)r.x1 - r.x0, (float)r.y1 - r.y0);
        } else {
            plutovg_canvas_move_to(canvas, r.x0 + 0.5f, r.y0 + 0.5f);
            plutovg_canvas_line_to(canvas, r.x1 + 0.5f, r.y1 + 0.5f);
        }
        return paint(canvas, &op->data.primitive.style);
    }
    case PLOT_POLYGON:
        polygon(canvas, op);
        return paint(canvas, &op->data.polygon.style);
    case PLOT_PATH:
        path(canvas, op);
        return paint(canvas, &op->data.path.style);
    case PLOT_DISC:
    case PLOT_ARC:
        if (op->data.circle.radius <= 0)
            return false;
        if (op->kind == PLOT_DISC) {
            plutovg_canvas_circle(canvas, op->data.circle.x, op->data.circle.y, op->data.circle.radius);
        } else {
            const float radians = 0.017453292519943295f;
            plutovg_canvas_arc(canvas, op->data.circle.x, op->data.circle.y, op->data.circle.radius,
                               -(float)op->data.circle.from * radians,
                               -(float)op->data.circle.to * radians, true);
        }
        return paint(canvas, &op->data.circle.style);
    default:
        return false;
    }
}

size_t netsurf_cpu_replay(plutovg_surface_t *surface, const struct plot_list *list, int shift, struct raster_profile *profile)
{
    p7_trace("trace: raster-start");
    active_profile = profile;
    profile_plot_ops = false;
    active_phase = RASTER_LOCK;
    last_ns = raster_time_ns();
    plutovg_canvas_t *canvas = plutovg_canvas_create(surface);
    netsurf_raster_phase(RASTER_LOCK);
    if (!canvas) {
        active_profile = NULL;
        return 0;
    }
    netsurf_raster_phase(RASTER_OTHER);
    plutovg_canvas_set_rgb(canvas, 1, 1, 1);
    if (shift) {
        const int rows = shift > 0 ? shift : -shift;
        const size_t stride = plutovg_surface_get_stride(surface);
        unsigned char *pixels = plutovg_surface_get_data(surface);
        memmove(pixels + (shift < 0 ? rows * stride : 0),
                pixels + (shift > 0 ? rows * stride : 0),
                (size_t)(plutovg_surface_get_height(surface) - rows) * stride);
        const struct rect strip = list->viewport;
        plutovg_canvas_fill_rect(canvas, strip.x0, strip.y0,
                                 strip.x1 - strip.x0, strip.y1 - strip.y0);
    } else {
        plutovg_canvas_paint(canvas);
    }
    plutovg_canvas_save(canvas);
    profile_plot_ops = true;
    struct rect clip = list->viewport;
    plutovg_matrix_t clip_matrix = {0};
    bool has_canvas_clip = false;
    size_t drawn = 0;
    size_t traced_draws = 0;
    for (size_t i = 0; i < list->count; ++i) {
        const struct plot_op *op = &list->ops[i];
        if (op->kind == PLOT_CLIP) {
            netsurf_raster_phase(RASTER_CLIP);
            const struct rect next = op->bbox;
            plutovg_matrix_t matrix;
            plutovg_canvas_get_matrix(canvas, &matrix);
            if (p7_clip_skip && has_canvas_clip && clip.x0 == next.x0 && clip.y0 == next.y0 &&
                clip.x1 == next.x1 && clip.y1 == next.y1 &&
                matrix.a == clip_matrix.a && matrix.b == clip_matrix.b &&
                matrix.c == clip_matrix.c && matrix.d == clip_matrix.d &&
                matrix.e == clip_matrix.e && matrix.f == clip_matrix.f) {
                ++profile->clip_skips;
                netsurf_raster_phase(RASTER_OTHER);
                continue;
            }

            clip = next;
            plutovg_canvas_restore(canvas);
            plutovg_canvas_save(canvas);
            plutovg_canvas_clip_rect(canvas, clip.x0, clip.y0, clip.x1 - clip.x0, clip.y1 - clip.y0);
            plutovg_canvas_get_matrix(canvas, &clip_matrix);
            has_canvas_clip = true;
            netsurf_raster_phase(RASTER_OTHER);
        } else if (clip.x0 < clip.x1 && clip.y0 < clip.y1) {
            if (p7_trace_draws && !(traced_draws % 32))
                p7_trace("trace: draw %zu op=%zu kind=%d", traced_draws, i, op->kind);
            ++traced_draws;
            if (op->kind == PLOT_TEXT && op->data.text.length) {
                netsurf_cpu_glyphs(surface, clip, &op->data.text.font, op->data.text.x,
                                   op->data.text.y, op->data.text.bytes, op->data.text.length);
                ++drawn;
                ++profile->kinds[RASTER_TEXT];
            } else if (op->kind == PLOT_BITMAP) {
                const bool wrote = draw_bitmap(canvas, op);
                drawn += wrote;
                profile->kinds[RASTER_BITMAP] += wrote;
            } else if (geometry(canvas, op)) {
                ++drawn;
                enum raster_kind kind = RASTER_MISC;
                if (op->kind == PLOT_RECT) {
                    const plot_style_t *style = &op->data.primitive.style;
                    const bool alpha = (style->fill_type != PLOT_OP_TYPE_NONE && style->fill_colour >> 24) ||
                                       (style->stroke_type != PLOT_OP_TYPE_NONE && style->stroke_colour >> 24);
                    kind = alpha ? RASTER_ALPHA : RASTER_SOLID;
                }
                ++profile->kinds[kind];
            }
        }
    }
    netsurf_raster_phase(RASTER_UNLOCK);
    plutovg_canvas_restore(canvas);
    plutovg_canvas_destroy(canvas);
    netsurf_raster_phase(RASTER_OTHER);
    active_profile = NULL;
    p7_trace("trace: raster-end draws=%zu", drawn);
    return drawn;
}
