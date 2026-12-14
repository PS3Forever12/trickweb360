// SPDX-License-Identifier: GPL-2.0-only
#include "p7_trace.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "utils/errors.h"
#include "utils/nsurl.h"
#include "utils/nsoption.h"
#include "netsurf/content.h"
#include "content/content.h"
#include "netsurf/bitmap.h"
#include "netsurf/browser_window.h"
#include "netsurf/fetch.h"
#include "netsurf/layout.h"
#include "netsurf/netsurf.h"
#include "netsurf/plot_style.h"
#include "netsurf/window.h"
#include "html/box.h"
#include <dom/dom.h>
#include "html/html_save.h"
#include "netsurf_l1_frontend.h"
#include "l1_stylesheets.h"
#include "text_layout.h"
#include "plot_list.h"

#ifdef L1_XENON
#include <unistd.h>
#include "xsdk/log.h"
#ifdef NETSURF_CPU_FRAME
static bool p7_log_buf = true;
static bool p7_perf_lines;
static bool p7_in_output_loop;

enum { PERF_BIN_US = 100, PERF_LAST_BIN = 10000 };
static struct {
    uint32_t period[PERF_LAST_BIN + 1], raster[PERF_LAST_BIN + 1];
    size_t frames, vb1, vb2, vb_more;
    uint64_t period_us, draws, bytes;
} p7_summary;

static void p7_sum_frame(uint64_t period_us, uint32_t vb, uint64_t raster_us,
                         size_t draws, size_t bytes)
{
    const uint64_t period_bin = period_us / PERF_BIN_US;
    const uint64_t raster_bin = raster_us / PERF_BIN_US;
    ++p7_summary.period[period_bin < PERF_LAST_BIN ? period_bin : PERF_LAST_BIN];
    ++p7_summary.raster[raster_bin < PERF_LAST_BIN ? raster_bin : PERF_LAST_BIN];
    ++p7_summary.frames;
    p7_summary.period_us += period_us;
    p7_summary.vb1 += vb == 1;
    p7_summary.vb2 += vb == 2;
    p7_summary.vb_more += vb > 2;
    p7_summary.draws += draws;
    p7_summary.bytes += bytes;
}

static double p7_percentile_ms(const uint32_t *bins, unsigned percent)
{
    size_t rank = (p7_summary.frames * percent + 99) / 100;
    if (!rank)
        return 0.0;
    for (unsigned i = 0; i <= PERF_LAST_BIN; ++i) {
        if (rank <= bins[i])
            return i * PERF_BIN_US / 1000.0;
        rank -= bins[i];
    }
    return 0.0;
}

static void p7_print_summary(void)
{
    const size_t frames = p7_summary.frames;
    xsdk_log_write("perf-sum: frames=%zu period_avg=%.3f period_p50=%.3f period_p95=%.3f vb1=%zu vb2=%zu vb_more=%zu raster_p50=%.3f draws_avg=%.3f upload_bytes=%llu",
                   frames, frames ? p7_summary.period_us / (1000.0 * frames) : 0.0,
                   p7_percentile_ms(p7_summary.period, 50), p7_percentile_ms(p7_summary.period, 95),
                   p7_summary.vb1, p7_summary.vb2, p7_summary.vb_more,
                   p7_percentile_ms(p7_summary.raster, 50),
                   frames ? p7_summary.draws / (double)frames : 0.0,
                   (unsigned long long)p7_summary.bytes);
}

static bool p7_log_buffering;
static char p7_log_bytes[64 * 1024];
static size_t p7_log_used, p7_log_lines, p7_log_total;

static void p7_flush_log(void)
{
    if (p7_log_used) {
        xsdk_log_write_bytes(p7_log_bytes, p7_log_used);
        p7_log_used = 0;
    }
}

static void p7_buffer_log(const char *format, ...)
    __attribute__((format(printf, 1, 2)));

static void p7_buffer_log(const char *format, ...)
{
    /* Match xsdk_log_write's 512-byte line buffer and newline handling. */
    char line[512];
    va_list args;
    va_start(args, format);
    const int written = vsnprintf(line, sizeof(line) - 1, format, args);
    va_end(args);
    if (written < 0)
        return;
    size_t size = (size_t)written;
    if (size > sizeof(line) - 2)
        size = sizeof(line) - 2;
    line[size++] = '\n';
    if (size > sizeof(p7_log_bytes) - p7_log_used)
        p7_flush_log();
    memcpy(p7_log_bytes + p7_log_used, line, size);
    p7_log_used += size;
    ++p7_log_lines;
    p7_log_total += size;
    if (p7_log_used == sizeof(p7_log_bytes))
        p7_flush_log();
}

#define log_line(...) do { \
    if (p7_log_buffering) p7_buffer_log(__VA_ARGS__); \
    else xsdk_log_write(__VA_ARGS__); \
} while (0)
#else
#define log_line xsdk_log_write
#endif
#else
#define log_line(...) do { printf(__VA_ARGS__); puts(""); } while (0)
#endif

#ifdef NETSURF_CPU_FRAME
#include "cpu_frame.h"
#include "cache_log.h"
#include "content/llcache.h"
#include "http_bridge.h"
#include <malloc.h>
#include "image/image_cache.h"
#include "netsurf/core_window.h"
#include "desktop/gui_internal.h"
#ifdef L1_XENON
#include "image_view.h"
#include "xsdk/gpu.h"
#include "xsdk/present.h"
#include "xsdk/xam.h"
#endif
#endif

struct gui_window {
    int scroll_x, scroll_y, extent_width, extent_height;
    struct rect dirty;
    bool invalidated;
#ifdef NETSURF_CPU_FRAME
    int drawn_x, drawn_y, shift_rows, strip_h;
    uint64_t raster_us;
    size_t raster_draws;
    bool surface_valid, scroll_reusable;
#endif
};

#ifdef NETSURF_CPU_FRAME
static struct gui_window *frame_window;
#else
struct bitmap {
    int width, height;
    bool opaque, modified;
    unsigned char rgba[];
};

#endif

static struct gui_window *window_create(struct browser_window *bw,
    struct gui_window *existing, gui_window_create_flags flags)
{
    (void)bw;
    (void)existing;
    (void)flags;
    struct gui_window *window = calloc(1, sizeof(*window));
#ifdef NETSURF_CPU_FRAME
    if (!existing && window)
        frame_window = window;
#endif
    return window;
}

static void window_destroy(struct gui_window *window)
{
#ifdef NETSURF_CPU_FRAME
    if (frame_window == window)
        frame_window = NULL;
#endif
    free(window);
}

static nserror invalidate(struct gui_window *window, const struct rect *region)
{
    const struct rect full = { 0, 0, 1280, 720 };
    window->dirty = region ? *region : full;
    window->invalidated = true;
    return NSERROR_OK;
}

static bool get_scroll(struct gui_window *window, int *x, int *y)
{
    *x = window->scroll_x;
    *y = window->scroll_y;
    return true;
}

static nserror set_scroll(struct gui_window *window, const struct rect *region)
{
    window->scroll_x = region->x0;
    window->scroll_y = region->y0;
    return invalidate(window, NULL);
}

static nserror dimensions(struct gui_window *window, int *width, int *height)
{
    (void)window;
    *width = 1280;
    *height = 720;
    return NSERROR_OK;
}

static nserror window_event(struct gui_window *window, enum gui_window_event event)
{
    (void)event;
    return invalidate(window, NULL);
}

#ifndef NETSURF_CPU_FRAME
static void *bitmap_create(int width, int height, enum gui_bitmap_flags flags)
{
    if (width <= 0 || height <= 0 || (size_t)width > (SIZE_MAX - sizeof(struct bitmap)) / 4 / (size_t)height)
        return NULL;
    const size_t pixels = (size_t)width * (size_t)height;
    if (pixels > 16u * 1024u * 1024u)
        return NULL;
    struct bitmap *bitmap = calloc(1, sizeof(*bitmap) + pixels * 4);
    if (bitmap) {
        bitmap->width = width;
        bitmap->height = height;
        bitmap->opaque = (flags & BITMAP_OPAQUE) != 0;
        if (bitmap->opaque) {
            for (size_t i = 0; i < pixels; ++i)
                bitmap->rgba[i * 4 + 3] = 255;
        }
    }
    return bitmap;
}

static void bitmap_set_opaque(void *p, bool opaque) { ((struct bitmap *)p)->opaque = opaque; }
static bool bitmap_get_opaque(void *p) { return ((struct bitmap *)p)->opaque; }
static unsigned char *bitmap_buffer(void *p) { return ((struct bitmap *)p)->rgba; }
static int bitmap_width(void *p) { return ((struct bitmap *)p)->width; }
static int bitmap_height(void *p) { return ((struct bitmap *)p)->height; }
static size_t bitmap_stride(void *p) { return (size_t)bitmap_width(p) * 4; }
static void bitmap_modified(void *p) { ((struct bitmap *)p)->modified = true; }

static nserror bitmap_render(struct bitmap *bitmap, struct hlcache_handle *content)
{
    struct bitmap *source = content_get_bitmap(content);
    if (!source)
        return NSERROR_NOT_IMPLEMENTED;
    if (source == bitmap)
        return NSERROR_OK;

    for (int y = 0; y < bitmap->height; ++y) {
        const size_t src_y = (size_t)y * source->height / bitmap->height;
        unsigned char *dest_row = bitmap->rgba + (size_t)y * bitmap_stride(bitmap);
        const unsigned char *src_row = source->rgba + src_y * bitmap_stride(source);
        for (int x = 0; x < bitmap->width; ++x) {
            const size_t src_x = (size_t)x * source->width / bitmap->width;
            memcpy(dest_row + (size_t)x * 4, src_row + src_x * 4, 4);
        }
    }
    bitmap_set_opaque(bitmap, bitmap_get_opaque(source));
    bitmap_modified(bitmap);
    return NSERROR_OK;
}

#endif

static const char *filetype(const char *path)
{
    const char *suffix = strrchr(path, '.');
    if (suffix && strcmp(suffix, ".css") == 0)
        return "text/css";
    if (suffix && strcmp(suffix, ".html") == 0)
        return "text/html";
    return "application/octet-stream";
}

static nserror resource_data(const char *path, const uint8_t **data, size_t *length)
{
    static const struct {
        const char *path;
        const uint8_t *data;
        size_t length;
    } resources[] = {
        { "default.css", css_default, sizeof(css_default) },
        { "quirks.css", css_quirks, sizeof(css_quirks) },
        { "adblock.css", css_adblock, sizeof(css_adblock) },
        { "internal.css", css_internal, sizeof(css_internal) },
    };
    for (size_t i = 0; i < sizeof(resources) / sizeof(*resources); ++i) {
        if (strcmp(path, resources[i].path) == 0) {
            *data = resources[i].data;
            *length = resources[i].length;
            return NSERROR_OK;
        }
    }
    return NSERROR_NOT_FOUND;
}

static nserror release_resource(const uint8_t *data)
{
    (void)data; /* CSS is stored in static read-only arrays. */
    return NSERROR_OK;
}

static unsigned count_boxes(const struct box *box)
{
    unsigned count = 0;
    for (; box; box = box->next)
        count += 1 + count_boxes(box->children);
    return count;
}

static nserror snapshot_url(const char *file, struct nsurl **url)
{
    enum { max_snapshot = 2 * 1024 * 1024 };
    static const char prefix[] = "data:text/html;charset=utf-8,";
    static const char hex[] = "0123456789ABCDEF";
    FILE *stream = fopen(file, "rb");
    if (!stream)
        return NSERROR_NOT_FOUND;
    if (fseek(stream, 0, SEEK_END) != 0) {
        fclose(stream);
        return NSERROR_BAD_PARAMETER;
    }
    const long length = ftell(stream);
    if (length <= 0 || length > max_snapshot || fseek(stream, 0, SEEK_SET) != 0) {
        fclose(stream);
        return NSERROR_BAD_PARAMETER;
    }
    char *uri = malloc(sizeof(prefix) + 3 * (size_t)length);
    if (!uri) {
        fclose(stream);
        return NSERROR_NOMEM;
    }
    memcpy(uri, prefix, sizeof(prefix) - 1);
    char *out = uri + sizeof(prefix) - 1;
    int c;
    long read = 0;
    while (read < length && (c = fgetc(stream)) != EOF) {
        ++read;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~') {
            *out++ = (char)c;
        } else {
            *out++ = '%';
            *out++ = hex[c >> 4];
            *out++ = hex[c & 15];
        }
    }
    fclose(stream);
    *out = 0;
    const nserror error = read == length ? nsurl_create(uri, url) : NSERROR_BAD_PARAMETER;
    free(uri);
    return error;
}

static nserror record_page(struct browser_window *browser)
{
    int width = 1280, height = 720;
    nserror error = NSERROR_OK;
    const struct rect viewport = { 0, 0, width, height };
    const struct rect outside = { -100, -90, -20, -10 };
    struct plot_list list = {0};
    const struct redraw_context ctx = {
        .interactive = false, .background_images = true,
        .plot = &browser_netsurf_plotters, .priv = &list,
    };
    plot_list_reset(&list, viewport);
    error = ctx.plot->clip(&ctx, &outside);
    if (error != NSERROR_OK || list.count != 1 ||
        list.clip.x0 != list.clip.x1 || list.clip.y0 != list.clip.y1) {
        plot_list_destroy(&list);
        return error == NSERROR_OK ? NSERROR_INVALID : error;
    }

    size_t previous[PLOT_COUNT] = {0};
    for (unsigned pass = 0; pass < 2; ++pass) {
        plot_list_reset(&list, viewport);
        struct timespec begin, end;
        clock_gettime(CLOCK_MONOTONIC, &begin);
        const bool ok = browser_window_redraw(browser, 0, 0, &viewport, &ctx);
        clock_gettime(CLOCK_MONOTONIC, &end);
        if (!ok || list.error != NSERROR_OK || !list.types[PLOT_TEXT] ||
            (pass && memcmp(previous, list.types, sizeof(previous)) != 0)) {
            error = list.error == NSERROR_OK ? NSERROR_INVALID : list.error;
            break;
        }
        memcpy(previous, list.types, sizeof(previous));
        const long ms = (end.tv_sec - begin.tv_sec) * 1000 +
            (end.tv_nsec - begin.tv_nsec) / 1000000;
        log_line("netsurf: plot ops=%zu rect=%zu text=%zu bitmap=%zu path=%zu clip=%zu ms=%ld",
            list.count, list.types[PLOT_RECT], list.types[PLOT_TEXT],
            list.types[PLOT_BITMAP], list.types[PLOT_PATH], list.types[PLOT_CLIP], ms);
    }
    plot_list_destroy(&list);
    return error;
}

#ifdef NETSURF_CPU_FRAME
static nserror core_invalidate(struct core_window *window, const struct rect *area)
{
    return invalidate((struct gui_window *)window, area);
}

static nserror core_extent(struct core_window *window, int width, int height)
{
    struct gui_window *view = (struct gui_window *)window;
    if ((width >= 0 && width != view->extent_width) ||
        (height >= 0 && height != view->extent_height))
        invalidate(view, NULL);
    if (width >= 0)
        view->extent_width = width;
    if (height >= 0)
        view->extent_height = height;
    return NSERROR_OK;
}

static struct rect bounded_scroll(struct gui_window *view, int x, int y)
{
    int width, height;
    dimensions(view, &width, &height);
    const int max_x = view->extent_width > width ? view->extent_width - width : 0;
    const int max_y = view->extent_height > height ? view->extent_height - height : 0;
    return (struct rect){ x < 0 ? 0 : x > max_x ? max_x : x,
                          y < 0 ? 0 : y > max_y ? max_y : y, 0, 0 };
}

static nserror core_scroll(struct core_window *window, int x, int y)
{
    struct gui_window *view = (struct gui_window *)window;
    const struct rect scroll = bounded_scroll(view, x, y);
    return set_scroll(view, &scroll);
}

static nserror core_get_scroll(const struct core_window *window, int *x, int *y)
{
    const struct gui_window *view = (const struct gui_window *)window;
    *x = view->scroll_x;
    *y = view->scroll_y;
    return NSERROR_OK;
}

static nserror core_dimensions(const struct core_window *window, int *width, int *height)
{
    (void)window;
    *width = 1280;
    *height = 720;
    return NSERROR_OK;
}

static nserror core_drag(struct core_window *window, core_window_drag_status status)
{
    (void)window;
    (void)status;
    return NSERROR_OK;
}

static struct core_window_table cpu_core = {
    .invalidate = core_invalidate, .set_extent = core_extent, .set_scroll = core_scroll,
    .get_scroll = core_get_scroll, .get_dimensions = core_dimensions, .drag_status = core_drag,
};

/* NetSurf reformats before the first redraw and can also reformat during
 * navigation. Accumulate real layout work until the next CPU frame. */
#include "html/layout.h"

static uint64_t frame_layout_us;

static uint64_t profile_elapsed_us(const struct timespec *start,
                                   const struct timespec *end)
{
    return ((int64_t)(end->tv_sec - start->tv_sec) * 1000000000 +
            end->tv_nsec - start->tv_nsec) / 1000;
}

bool __real_layout_document(struct html_content *, int, int);
bool __wrap_layout_document(struct html_content *content, int width, int height)
{
    struct timespec begin, end;
    p7_trace("trace: before-layout");
    clock_gettime(CLOCK_MONOTONIC, &begin);
    const bool ok = __real_layout_document(content, width, height);
    clock_gettime(CLOCK_MONOTONIC, &end);
    frame_layout_us += profile_elapsed_us(&begin, &end);
    p7_trace("trace: after-layout ok=%d", ok);
    return ok;
}

static bool p7_scroll_shift = true;

/* Only resources decoded as static rasters by this frontend are eligible. */
static bool static_scroll_image(struct hlcache_handle *content)
{
    if (!content)
        return true;
    if (content_get_type(content) != CONTENT_IMAGE ||
        content_get_status(content) != CONTENT_STATUS_DONE)
        return false;
    lwc_string *mime = content_get_mime_type(content);
    if (!mime)
        return false;
    const char *type = lwc_string_data(mime);
    const bool safe = !strcmp(type, "image/png") || !strcmp(type, "image/jpeg") ||
                      !strcmp(type, "image/bmp");
    lwc_string_unref(mime);
    return safe;
}

static bool scrollable_boxes(const struct box *box, unsigned depth)
{
    if (depth == 256)
        return false;
    for (; box; box = box->next) {
        if (box->iframe || box->scroll_x || box->scroll_y ||
            (box->style &&
             (css_computed_position(box->style) == CSS_POSITION_FIXED ||
              css_computed_position(box->style) == CSS_POSITION_STICKY ||
              css_computed_background_attachment(box->style) == CSS_BACKGROUND_ATTACHMENT_FIXED)) ||
            !static_scroll_image(box->object) || !static_scroll_image(box->background) ||
            !scrollable_boxes(box->children, depth + 1) ||
            !scrollable_boxes(box->list_marker, depth + 1))
            return false;
    }
    return true;
}

static bool document_scroll_reusable(struct browser_window *browser)
{
    struct hlcache_handle *content = browser_window_get_content(browser);
    if (!content || browser_window_get_scale(browser) != 1.0f ||
        content_get_type(content) != CONTENT_HTML ||
        content_get_status(content) != CONTENT_STATUS_DONE)
        return false;
    const struct box *root = html_get_box_tree(content);
    return root && scrollable_boxes(root, 0);
}

static bool cpu_draw(struct browser_window *browser, plutovg_surface_t *surface, bool vertical_scroll)
{
    const struct rect viewport = {0, 0, plutovg_surface_get_width(surface),
                                  plutovg_surface_get_height(surface)};
    struct plot_list list = {0};
    const struct redraw_context ctx = {
        .interactive = false, .background_images = true,
        .plot = &browser_netsurf_plotters, .priv = &list,
    };
    struct timespec begin, raster_begin, end;
    clock_gettime(CLOCK_MONOTONIC, &begin);
    int x, y;
    core_get_scroll((struct core_window *)frame_window, &x, &y);
    const int delta = y - frame_window->drawn_y;
    const bool reuse = p7_scroll_shift && vertical_scroll && frame_window->surface_valid &&
        !frame_window->invalidated && frame_window->scroll_reusable &&
        browser_window_get_scale(browser) == 1.0f && x == frame_window->drawn_x &&
        delta != 0 && delta > -viewport.y1 && delta < viewport.y1;
    const int rows = reuse ? abs(delta) : 0;
    struct rect strip = viewport;
    if (reuse && delta > 0)
        strip.y0 = viewport.y1 - rows - 1;
    else if (reuse)
        strip.y1 = rows + 1;
    frame_window->invalidated = false;
    plot_list_reset(&list, strip);
    const bool ready = browser_window_redraw(browser, -x, -y, &strip, &ctx);
    clock_gettime(CLOCK_MONOTONIC, &raster_begin);
    struct raster_profile raster = {0};
    if (ready && list.error == NSERROR_OK) {
        static bool first = true;
        if (first)
            p7_trace("trace: before-first-raster");
        first = false;
    }
    const size_t drawn = ready && list.error == NSERROR_OK ? netsurf_cpu_replay(surface, &list, reuse ? delta : 0, &raster) : 0;
    clock_gettime(CLOCK_MONOTONIC, &end);
    frame_window->raster_us = profile_elapsed_us(&raster_begin, &end);
    frame_window->raster_draws = drawn;
#if defined(L1_XENON)
    if (!p7_in_output_loop || p7_perf_lines) {
#endif
        const long ms = (end.tv_sec - begin.tv_sec) * 1000 + (end.tv_nsec - begin.tv_nsec) / 1000000;
        log_line("netsurf: frame ops=%zu ms=%ld drawn=%zu", list.count, ms, drawn);
        log_line("L5 frame bitmaps=%zu scroll=%d", list.types[PLOT_BITMAP], y);
        /* The XSDK scaler diagnostic is a one-off display setup interval.
         * The asynchronous swap exposes no per-frame duration for this field. */
        log_line("perf: layout=%.3f raster=%.3f present=nan ops=%zu draws=%zu shift_rows=%d strip_h=%d full_redraw=%d",
                 frame_layout_us / 1000.0, frame_window->raster_us / 1000.0,
                 list.count, drawn, rows, strip.y1 - strip.y0, !reuse);
        log_line("perf-raster: draws=%zu clip=%.3f lock=%.3f fill=%.3f unlock=%.3f other=%.3f px=%llu k_solid=%zu k_alpha=%zu k_bitmap=%zu k_text=%zu k_other=%zu masks_new=%zu masks_hit=%zu clip_skips=%zu shift_rows=%d strip_h=%d full_redraw=%d",
                 drawn, raster.ns[RASTER_CLIP] / 1000000.0, raster.ns[RASTER_LOCK] / 1000000.0,
                 raster.ns[RASTER_FILL] / 1000000.0, raster.ns[RASTER_UNLOCK] / 1000000.0,
                 raster.ns[RASTER_OTHER] / 1000000.0, (unsigned long long)raster.pixels,
                 raster.kinds[RASTER_SOLID], raster.kinds[RASTER_ALPHA], raster.kinds[RASTER_BITMAP],
                 raster.kinds[RASTER_TEXT], raster.kinds[RASTER_MISC], raster.masks_new,
                 raster.masks_hit, raster.clip_skips, rows, strip.y1 - strip.y0, !reuse);
#if defined(L1_XENON)
    }
#endif
    frame_layout_us = 0;
    plot_list_destroy(&list);
    frame_window->shift_rows = rows;
    frame_window->strip_h = strip.y1 - strip.y0;
    frame_window->surface_valid = drawn > 0;
    frame_window->drawn_x = x;
    frame_window->drawn_y = y;
    if (!reuse)
        frame_window->scroll_reusable = drawn && p7_scroll_shift && document_scroll_reusable(browser);
    return drawn > 0;
}

static bool update_vertical_scroll(int dy)
{
    const int previous = frame_window->scroll_y;
    const struct rect scroll = bounded_scroll(frame_window, frame_window->scroll_x, previous + dy);
    if (scroll.y0 == previous)
        return false;
    frame_window->scroll_y = scroll.y0;
    return true;
}

#ifndef L1_XENON
static bool cpu_scroll_vertical(struct browser_window *browser, plutovg_surface_t *surface, int dy)
{
    return update_vertical_scroll(dy) && cpu_draw(browser, surface, true);
}
#endif

#ifdef NETSURF_SDL_WINDOW
struct scroll_frame {
    struct browser_window *browser;
    plutovg_surface_t *surface;
};

static bool scroll_frame_by(void *context, int dy)
{
    struct scroll_frame *frame = context;
    return cpu_scroll_vertical(frame->browser, frame->surface, dy);
}
#endif

void trick_llcache_usage(size_t *entries, size_t *bytes);
void trick_llcache_trace(void (*callback)(const char *, const char *));
void trick_llcache_trace_state(void (*callback)(const char *, size_t, bool, bool, size_t, const char *));

static void trace_cache_miss(const char *url, const char *reason)
{
    int has_query;
    char query[9];
    netsurf_query_log(url, &has_query, query);
    log_line("llcache: miss url=%.*s reason=%s has_query=%d q=%s",
             (int)strcspn(url, "?#"), url, reason, has_query, query);
}

static void trace_cache_state(const char *url, size_t entries, bool has_data,
                              bool stale, size_t refs, const char *event)
{
    int has_query;
    char query[9];
    netsurf_query_log(url, &has_query, query);
    log_line("llcache: state url=%.*s entries=%zu has_data=%d stale=%d refs=%zu event=%s has_query=%d q=%s",
             (int)strcspn(url, "?#"), url, entries, has_data, stale, refs, event, has_query, query);
}

static void trace_cache_usage(const char *point)
{
    size_t entries, bytes;
    trick_llcache_usage(&entries, &bytes);
    log_line("llcache: entries=%zu bytes=%zu point=%s", entries, bytes, point);
}

void trick_hlcache_clean(void);
void trick_hlcache_usage(size_t *contents, size_t *images, size_t *css);

static size_t count_dom(dom_node *node, unsigned depth)
{
    if (!node || depth == 512)
        return 0;
    size_t count = 1;
    dom_node *child = NULL;
    if (dom_node_get_first_child(node, &child) != DOM_NO_ERR)
        return count;
    while (child) {
        count += count_dom(child, depth + 1);
        dom_node *next = NULL;
        dom_exception error = dom_node_get_next_sibling(child, &next);
        dom_node_unref(child);
        if (error != DOM_NO_ERR)
            break;
        child = next;
    }
    return count;
}

static void trace_memory(const char *point, struct hlcache_handle *page)
{
    static size_t heap_peak;
#ifdef L1_XENON
    const struct mallinfo heap = mallinfo();
#else
    const struct mallinfo2 heap = mallinfo2();
#endif
    const size_t heap_used = (size_t)heap.uordblks + (size_t)heap.hblkhd;
    if (heap_used > heap_peak)
        heap_peak = heap_used;
    size_t entries, llcache_bytes;
    trick_llcache_usage(&entries, &llcache_bytes);
    char image_bytes[32] = "0";
    image_cache_snsummaryf(image_bytes, sizeof image_bytes, "%c");
    size_t contents, images, css, bitmaps, bitmap_bytes;
    trick_hlcache_usage(&contents, &images, &css);
    netsurf_cpu_bitmap_usage(&bitmaps, &bitmap_bytes);
    const bool html = page && content_get_type(page) == CONTENT_HTML;
    const size_t dom = html ? count_dom((dom_node *)html_get_document(page), 0) : 0;
    const unsigned layout = html ? count_boxes(html_get_box_tree(page)) : 0;
    log_line("mem: point=%s heap_used=%zu heap_peak=%zu llcache_bytes=%zu image_cache_bytes=%s peak_scope=samples"
             " contents=%zu images=%zu bitmaps=%zu css=%zu dom=%zu layout=%u transport=%u bitmap_bytes=%zu",
             point, heap_used, heap_peak, llcache_bytes, image_bytes,
             contents, images, bitmaps, css, dom, layout, netsurf_http_pending(), bitmap_bytes);
}

static bool cpu_page(struct browser_window *browser, unsigned visit)
{
    if (!frame_window)
        return false;
    plutovg_surface_t *surface = plutovg_surface_create(1280, 720);
    if (!surface)
        return false;
    int width, height;
    if (browser_window_get_extents(browser, false, &width, &height) == NSERROR_OK)
        core_extent((struct core_window *)frame_window, width, height);
#ifndef L1_XENON
    const char *y = getenv("NETSURF_FRAME_SCROLL");
    if (y)
        core_scroll((struct core_window *)frame_window, 0, atoi(y));
#endif
    bool ok = cpu_draw(browser, surface, false);
    if (visit == 1) {
        trace_cache_usage("first-frame");
        trace_memory("first-frame", browser_window_get_content(browser));
    } else {
        trace_memory("second-frame", browser_window_get_content(browser));
    }
#ifdef L1_XENON
    if (visit == 2) {
        netsurf_cpu_glyph_cache_clear();
        plutovg_surface_destroy(surface);
        return ok;
    }
    ok = ok && NT_SUCCESS(xsdk_gpu_open());
    if (ok) {
        uint32_t width_out, height_out;
        if (NT_SUCCESS(xsdk_present_open(XSDK_DISPLAY_720P, 2, 1, &width_out, &height_out))) {
            struct browser_image image = {
                .pixels = (void *)plutovg_surface_get_data(surface), .width = 1280,
                .height = 720, .revision = 1,
            };
            browser_image_new_generation(&image);
            const struct media_rect destination = {0, 0, width_out, height_out};
            uint32_t address;
            bool profile_output = true;
            bool previous_profile = false;
            unsigned startup_frames = 0;
            struct timespec previous_begin = {0};
            XsdkPresentStats previous_stats = {0};
            double previous_log = 0.0;
            p7_log_lines = p7_log_total = 0;
            p7_log_buffering = p7_log_buf;
            p7_in_output_loop = true;
            bool previous_scroll = false;
            uint64_t scroll_raster_us = 0;
            size_t scroll_draws = 0, scroll_upload_bytes = 0;
            memset(&p7_summary, 0, sizeof(p7_summary));
            for (;;) {
                struct timespec wait_start, now;
                clock_gettime(CLOCK_MONOTONIC, &wait_start);
                if (!NT_SUCCESS(xsdk_present_begin(&address, 1000)))
                    break;
                clock_gettime(CLOCK_MONOTONIC, &now);
                const double waits = profile_elapsed_us(&wait_start, &now) / 1000.0;
                XsdkPresentStats stats;
                xsdk_present_stats(&stats);
                const uint64_t period_us = startup_frames
                    ? profile_elapsed_us(&previous_begin, &now) : 0;
                const double period = startup_frames ? period_us / 1000.0 : -1.0;
                const uint32_t flips = startup_frames ? stats.flips - previous_stats.flips : 0;
                const uint32_t vb = startup_frames ? stats.vblanks - previous_stats.vblanks : 0;
                const uint32_t missed = startup_frames ? stats.missed - previous_stats.missed : 0;
                const uint32_t late = startup_frames ? stats.late - previous_stats.late : 0;
                if (previous_scroll)
                    p7_sum_frame(period_us, vb, scroll_raster_us, scroll_draws, scroll_upload_bytes);
                previous_begin = now;
                previous_stats = stats;
                const bool startup = startup_frames < 5;
                startup_frames += startup;

                INPUT_STATE input = {0};
                struct timespec input_start, input_end;
                clock_gettime(CLOCK_MONOTONIC, &input_start);
                XamInputGetState(0, 0, &input);
                clock_gettime(CLOCK_MONOTONIC, &input_end);
                if (input.gamepad.buttons & INPUT_GAMEPAD_B)
                    break;
                const int stick = input.gamepad.thumb_ly;
                const bool scrolling = stick > 8000 || stick < -8000;
                struct timespec scroll_start, scroll_end;
                bool moved = false;
                double sc = 0.0, cpu = 0.0;
                if (scrolling) {
                    clock_gettime(CLOCK_MONOTONIC, &scroll_start);
                    moved = update_vertical_scroll(-stick / 1024);
                    clock_gettime(CLOCK_MONOTONIC, &scroll_end);
                    sc = profile_elapsed_us(&scroll_start, &scroll_end) / 1000.0;
                }
                bool drew_frame = false;
                if (moved || (!scrolling && frame_window->invalidated)) {
                    struct timespec cpu_start, cpu_end;
                    clock_gettime(CLOCK_MONOTONIC, &cpu_start);
                    drew_frame = cpu_draw(browser, surface, moved);
                    clock_gettime(CLOCK_MONOTONIC, &cpu_end);
                    cpu = profile_elapsed_us(&cpu_start, &cpu_end) / 1000.0;
                }
                if (drew_frame) {
                    ++image.revision;
                    profile_output = true;
                }
                const bool log_output = p7_perf_lines && (profile_output || startup || previous_profile);
                previous_scroll = moved && drew_frame;
                const bool measure_output = log_output || previous_scroll;
                struct timespec gpu_start, draw_start, resolve_start, swap_start, swap_end;
                if (log_output)
                    clock_gettime(CLOCK_MONOTONIC, &gpu_start);
                xsdk_gpu_set_target(width_out, height_out);
                if (measure_output)
                    browser_image_profile_begin();
                if (log_output)
                    clock_gettime(CLOCK_MONOTONIC, &draw_start);
                browser_image_draw_rect(&image, width_out, height_out, destination);
                if (log_output)
                    clock_gettime(CLOCK_MONOTONIC, &resolve_start);
                xsdk_gpu_resolve(address, width_out, height_out, 0xff000000);
                if (log_output)
                    clock_gettime(CLOCK_MONOTONIC, &swap_start);
                xsdk_present_end();
                if (log_output)
                    clock_gettime(CLOCK_MONOTONIC, &swap_end);
                struct image_view_profile p = {0};
                if (measure_output)
                    p = browser_image_profile_end();
                if (previous_scroll) {
                    scroll_raster_us = frame_window->raster_us;
                    scroll_draws = frame_window->raster_draws;
                    scroll_upload_bytes = p.upload_bytes;
                }
                if (log_output) {
                    struct timespec log_start, log_end;
                    clock_gettime(CLOCK_MONOTONIC, &log_start);
                    log_line("perf: draws=%zu quad=%.3f upload=%.3f state=%.3f submit=%.3f flush=%.3f upload_tex=%zu upload_bytes=%zu shift_rows=%d strip_h=%d full_redraw=%d period=%.3f flips=%u vb=%u draw=%.3f resolve=%.3f swap=%.3f waits=%.3f missed=%u late=%u lw_us=%u in=%.3f sc=%.3f cpu=%.3f gpu=%.3f log=%.3f",
                             p.draws, p.quad_ns / 1000000.0, p.upload_ns / 1000000.0,
                             p.state_ns / 1000000.0, p.submit_ns / 1000000.0,
                             p.flush_ns / 1000000.0, p.upload_tex, p.upload_bytes,
                             frame_window->shift_rows, frame_window->strip_h,
                             frame_window->shift_rows == 0, period, (unsigned)flips, (unsigned)vb,
                             profile_elapsed_us(&draw_start, &resolve_start) / 1000.0,
                             profile_elapsed_us(&resolve_start, &swap_start) / 1000.0,
                             profile_elapsed_us(&swap_start, &swap_end) / 1000.0, waits,
                             (unsigned)missed, (unsigned)late, (unsigned)stats.longest_wait_us,
                             profile_elapsed_us(&input_start, &input_end) / 1000.0, sc, cpu,
                             profile_elapsed_us(&gpu_start, &draw_start) / 1000.0, previous_log);
                    clock_gettime(CLOCK_MONOTONIC, &log_end);
                    previous_log = profile_elapsed_us(&log_start, &log_end) / 1000.0;
                } else {
                    previous_log = 0.0;
                }
                /* Capture the interval following the last scroll frame, even when idle. */
                previous_profile = profile_output;
                profile_output = false;
            }
            p7_in_output_loop = false;
            p7_log_buffering = false;
            p7_flush_log();
            p7_print_summary();
            log_line("log: buffered lines=%zu bytes=%zu", p7_log_lines, p7_log_total);
            browser_image_view_close();
            xsdk_present_close();
        } else {
            ok = false;
        }
        xsdk_gpu_close();
    }
#else
    const char *png = getenv(visit == 1 ? "NETSURF_FRAME_PNG" : "NETSURF_FRAME_SECOND_PNG");
    if (ok && png)
        ok = plutovg_surface_write_to_png(surface, png);
    const char *scrolled = visit == 1 ? getenv("NETSURF_FRAME_SCROLL_PNG") : NULL;
    if (ok && scrolled) {
        ok = cpu_scroll_vertical(browser, surface, 360) &&
             plutovg_surface_write_to_png(surface, scrolled);
    }
#endif
#ifdef NETSURF_SDL_WINDOW
    if (ok && visit == 1 && getenv("NETSURF_FRAME_WINDOW")) {
        struct scroll_frame frame = { browser, surface };
        ok = netsurf_cpu_sdl(surface, &frame, scroll_frame_by);
    }
#endif
    netsurf_cpu_glyph_cache_clear();
    plutovg_surface_destroy(surface);
    return ok;
}
#endif

#ifdef NETSURF_HTTP_BRIDGE
#include "http_bridge.h"
#include <strings.h>

static int run_http(int argc, char **argv)
{
    char input[2048];
    const char *target = argc > 1 ? argv[1] : "https://example.com/";
    const char *ca = argc > 2 ? argv[2] : NULL;
#ifdef L1_XENON
    ca = "game:/cacert.pem";
    FILE *urls = fopen("game:/netsurf-url.txt", "rb");
    if (urls) {
        if (fgets(input, sizeof(input), urls)) {
            input[strcspn(input, "\r\n")] = 0;
            target = input;
        }
        fclose(urls);
    }
#else
    (void)input;
#endif
    const bool https = strncasecmp(target, "https://", 8) == 0;
    if (!https && strncasecmp(target, "http://", 7) != 0)
        return 2;
#ifdef L1_XENON
    if (https) {
        FILE *certificate = fopen(ca, "rb");
        if (!certificate) {
            log_line("L4 failed: missing %s", ca);
            return 1;
        }
        fclose(certificate);
    }
#endif
    nserror error = netsurf_http_open(ca);
    if (error != NSERROR_OK) {
        log_line("L4 failed: netsurf_http_open (%d)", (int)error);
        return 1;
    }
    struct nsurl *url = NULL;
    error = nsurl_create(target, &url);
    unsigned visits = 2;
#ifndef L1_XENON
    if (error == NSERROR_OK && argc > 3 && strcmp(argv[3], "--cache-policy") == 0) {
        extern bool trick_llcache_url_persistable(const nsurl *);
        log_line("llcache: disk_allowed=%d", trick_llcache_url_persistable(url));
    }
    if (argc > 3 && strcmp(argv[3], "--repeat") == 0)
        visits = 25;
#endif
#ifdef NETSURF_CPU_FRAME
    trick_llcache_trace(trace_cache_miss);
#endif
    for (unsigned visit = 1; error == NSERROR_OK && visit <= visits; ++visit) {
        struct browser_window *browser = NULL;
        log_line("L4 visit=%u", visit);
#ifdef NETSURF_CPU_FRAME
        if (visit == 2) {
            trace_cache_usage("visit2-start");
            trace_memory("visit2-start", NULL);
        }
#endif
#ifdef NETSURF_CPU_FRAME
        frame_layout_us = 0;
#endif
        netsurf_http_main_document(url);
        error = browser_window_create(BW_CREATE_HISTORY, url, NULL, NULL, &browser);
        if (error != NSERROR_OK)
            break;

#ifndef L1_XENON
        if (visit == 1 && argc > 3 && strcmp(argv[3], "--cancel") == 0) {
            for (unsigned poll = 0; poll < 250; ++poll) {
                browser_netsurf_l1_pump();
                const struct timespec pause = { .tv_nsec = 1000000 };
                nanosleep(&pause, NULL);
            }
            browser_window_stop(browser);
            browser_window_destroy(browser);
            log_line("L4 cancelled visit=1");
            continue;
        }
#endif
        const time_t deadline = time(NULL) + 60;
        error = NSERROR_TIMEOUT;
        while (time(NULL) <= deadline) {
            browser_netsurf_l1_pump();
            struct hlcache_handle *content = browser_window_get_content(browser);
            if (content && content_get_status(content) == CONTENT_STATUS_DONE) {
                size_t size = 0;
                content_get_source_data(content, &size);
                log_line("L4 document visit=%u bytes=%zu", visit, size);
#ifndef L1_XENON
                if (visits > 2) {
                    const struct timespec observer_pause = { .tv_nsec = 5000000 };
                    nanosleep(&observer_pause, NULL);
                }
#endif
                error = size ? NSERROR_OK : NSERROR_INVALID;
#ifdef NETSURF_CPU_FRAME
                if (visit <= 2 && error == NSERROR_OK && !cpu_page(browser, visit))
                    error = NSERROR_INVALID;
#endif
                break;
            }
            const struct timespec pause = { .tv_nsec = 1000000 };
            nanosleep(&pause, NULL);
        }
        log_line("L4 visit=%u closing", visit);
        browser_window_destroy(browser);
#ifdef NETSURF_CPU_FRAME
        if (visit == 1) {
            trace_cache_usage("visit1-closed");
            trace_memory("visit1-closed", NULL);
            trick_hlcache_clean();
            trace_memory("after-clean", NULL);
            trick_llcache_trace_state(trace_cache_state);
#ifndef L1_XENON
            if (argc > 3 && strcmp(argv[3], "--clean-before-revisit") == 0) {
                trick_hlcache_clean();
                llcache_clean(false);
                trace_cache_usage("after-llcache-clean");
            }
#endif
        }
#endif
    }
#ifdef NETSURF_CPU_FRAME
    trick_llcache_trace_state(NULL);
    trick_llcache_trace(NULL);
#endif
    log_line("L4 transport: shutdown");
    if (url)
        nsurl_unref(url);
    netsurf_http_close();
    if (error != NSERROR_OK)
        log_line("L4 failed: document (%d)", (int)error);
    return error == NSERROR_OK ? 0 : 1;
}
#endif

bool p7_clip_skip;
bool p7_mask_cache;
bool p7_trace_draws;
size_t p7_mask_cache_limit = P7_MASK_CACHE_MAX;
static FILE *p7_trace_stream;

void p7_trace(const char *format, ...)
{
    if (!p7_trace_stream)
        return;
    va_list args;
    va_start(args, format);
    vfprintf(p7_trace_stream, format, args);
    va_end(args);
    fputc('\n', p7_trace_stream);
    fflush(p7_trace_stream);
#ifdef L1_XENON
    fsync(fileno(p7_trace_stream));
#endif
}

static void p7_options_init(void)
{
#ifdef L1_XENON
    const char *directory = "game:/";
#else
    const char *directory = "";
#endif
    char path[64];
    snprintf(path, sizeof(path), "%sp7.opts", directory);
    FILE *options = fopen(path, "rb");
    bool trace = false;
    unsigned upload_repeat = 1;
    if (options) {
        char line[128];
        while (fgets(line, sizeof(line), options)) {
            line[strcspn(line, "\r\n")] = '\0';
            if (!strcmp(line, "clip_skip=0") || !strcmp(line, "clip_skip=1"))
                p7_clip_skip = line[10] == '1';
            if (!strcmp(line, "mask_cache=0") || !strcmp(line, "mask_cache=1"))
                p7_mask_cache = line[11] == '1';
            if (!strcmp(line, "trace=0") || !strcmp(line, "trace=1"))
                trace = line[6] == '1';
            if (!strcmp(line, "trace_draws=0") || !strcmp(line, "trace_draws=1"))
                p7_trace_draws = line[12] == '1';
#ifdef NETSURF_CPU_FRAME
#ifdef L1_XENON
            if (!strcmp(line, "log_buf=0") || !strcmp(line, "log_buf=1"))
                p7_log_buf = line[8] == '1';
            if (!strcmp(line, "perf_lines=0") || !strcmp(line, "perf_lines=1"))
                p7_perf_lines = line[11] == '1';
#endif
            if (!strcmp(line, "scroll_shift=0") || !strcmp(line, "scroll_shift=1"))
                p7_scroll_shift = line[13] == '1';
#endif
            if (!strcmp(line, "upload_repeat=1") || !strcmp(line, "upload_repeat=2"))
                upload_repeat = (unsigned)(line[14] - '0');
            const char *number = line + sizeof("mask_cache_bytes=") - 1;
            if (!strncmp(line, "mask_cache_bytes=", sizeof("mask_cache_bytes=") - 1) &&
                *number >= '0' && *number <= '9') {
                char *end;
                unsigned long size = strtoul(number, &end, 10);
                if (!*end && size <= P7_MASK_CACHE_MAX)
                    p7_mask_cache_limit = size;
            }
        }
        fclose(options);
    }
    if (trace) {
        snprintf(path, sizeof(path), "%sTrickWeb360-P7-text.trace", directory);
        p7_trace_stream = fopen(path, "w");
        if (!p7_trace_stream)
            log_line("trace: cannot open %s", path);
    }
#if defined(L1_XENON) && defined(NETSURF_CPU_FRAME)
    browser_image_profile_set_upload_repeat(upload_repeat);
#endif
    p7_trace_draws = p7_trace_stream && p7_trace_draws;
    log_line("trace: options clip_skip=%d mask_cache=%d mask_cache_bytes=%zu trace=%d trace_draws=%d upload_repeat=%u",
             p7_clip_skip, p7_mask_cache, p7_mask_cache_limit,
             p7_trace_stream != NULL, p7_trace_draws, upload_repeat);
    p7_trace("trace: options clip_skip=%d mask_cache=%d mask_cache_bytes=%zu trace=1 trace_draws=%d",
             p7_clip_skip, p7_mask_cache, p7_mask_cache_limit, p7_trace_draws);
}

int main(int argc, char **argv)
{
    p7_options_init();
#ifdef NETSURF_HTTP_BRIDGE
#ifndef L1_XENON
    setvbuf(stdout, NULL, _IOLBF, 0);
#endif
    log_line("L4 start: text and fonts");
#endif
    static struct gui_window_table window = {
        .create = window_create, .destroy = window_destroy,
        .invalidate = invalidate, .get_scroll = get_scroll, .set_scroll = set_scroll,
        .get_dimensions = dimensions, .event = window_event,
    };
    static struct gui_fetch_table fetch = {
        .filetype = filetype, .get_resource_data = resource_data,
        .release_resource_data = release_resource,
    };
#ifndef NETSURF_CPU_FRAME
    static struct gui_bitmap_table bitmap = {
        .create = bitmap_create, .destroy = free, .set_opaque = bitmap_set_opaque,
        .get_opaque = bitmap_get_opaque, .get_buffer = bitmap_buffer,
        .get_rowstride = bitmap_stride, .get_width = bitmap_width,
        .get_height = bitmap_height, .modified = bitmap_modified, .render = bitmap_render,
    };
#endif
    int width;
    size_t split;
    struct timespec layout_begin, layout_end;
    clock_gettime(CLOCK_MONOTONIC, &layout_begin);
    nserror font_error = browser_netsurf_text_init();
    if (font_error != NSERROR_OK) {
        log_line("L2 failed: loading reader.ttf and web-mono.ttf (%d)", (int)font_error);
        return 1;
    }
    if (browser_netsurf_text_test(&width, &split)) {
        log_line("L2 failed: text metrics regression");
        browser_netsurf_text_destroy();
        return 1;
    }
    clock_gettime(CLOCK_MONOTONIC, &layout_end);
    const long layout_ms = (layout_end.tv_sec - layout_begin.tv_sec) * 1000
        + (layout_end.tv_nsec - layout_begin.tv_nsec) / 1000000;
    log_line("netsurf: layout width=%d split=%zu ms=%ld", width, split, layout_ms);
    const bitmap_fmt_t rgba = { .layout = BITMAP_LAYOUT_R8G8B8A8, .pma = false };
    log_line("L1 start: nsoption_init");
    const char *stage = "nsoption_init";
    nserror error = nsoption_init(NULL, NULL, NULL);
    if (error == NSERROR_OK) {
        nsoption_set_uint(disc_cache_size, 0);
#ifdef NETSURF_HTTP_BRIDGE
        /* The bridge owns the one retry for the main document. */
        nsoption_set_uint(max_retried_fetches, 1);
#endif
        stage = "netsurf_register";
        log_line("L1 start: netsurf_register");
#ifdef NETSURF_CPU_FRAME
        error = browser_netsurf_l1_register(&window, &fetch, &netsurf_cpu_bitmap, &browser_netsurf_text_layout);
        if (error == NSERROR_OK)
            guit->corewindow = &cpu_core;
#else
        error = browser_netsurf_l1_register(&window, &fetch, &bitmap, &browser_netsurf_text_layout);
#endif
    }
    if (error == NSERROR_OK) {
        bitmap_set_format(&rgba);
        stage = "netsurf_init";
        log_line("L1 start: netsurf_init");
        error = netsurf_init(NULL);
#ifdef NETSURF_CPU_FRAME
        if (error == NSERROR_OK) {
            trace_memory("netsurf-init", NULL);
            error = netsurf_cpu_register_images();
        }
#endif
    }
#ifdef NETSURF_HTTP_BRIDGE
    if (error == NSERROR_OK) {
        const int result = run_http(argc, argv);
        netsurf_exit();
#ifdef NETSURF_CPU_FRAME
        netsurf_cpu_release_atlas();
#endif
        browser_netsurf_text_destroy();
        return result;
    }
#endif
    struct browser_window *browser = NULL;
    const char *snapshot = argc > 1 ? argv[1] : NULL;
    if (error == NSERROR_OK) {
        struct nsurl *url = NULL;
        stage = "nsurl_create";
#ifdef L1_XENON
        if (!snapshot) {
            FILE *probe = fopen("game:/plot.html", "rb");
            if (probe) {
                fclose(probe);
                snapshot = "game:/plot.html";
            }
        }
#endif
        if (snapshot)
            error = snapshot_url(snapshot, &url);
        else {
            error = nsurl_create(
                "data:text/html;charset=utf-8,%3C!doctype%20html%3E"
                "%3Cmeta%20charset%3D%22utf-8%22%3E"
                "%3Cp%3EAV%20office%20Latin%3C/p%3E"
                "%3Cp%3E%D0%9F%D1%80%D0%B8%D0%B2%D0%B5%D1%82"
                "%20%D0%BC%D0%B8%D1%80%3C/p%3E"
                "%3Cpre%3Emono%20width%3C/pre%3E"
                "%3Cp%20style%3D%22font-size%3A150%25%22%3ELatin%20"
                "%D0%9A%D0%B8%D1%80%D0%B8%D0%BB%D0%BB%D0%B8%D1%86%D0%B0%20e%CC%81%3C/p%3E",
                &url);
        }
        if (error == NSERROR_OK) {
            stage = "browser_window_create";
            log_line("L1 start: browser_window_create");
            error = browser_window_create(BW_CREATE_HISTORY, url, NULL, NULL, &browser);
            nsurl_unref(url);
        }
    }
    if (error == NSERROR_OK) {
        struct timespec begin, now;
        clock_gettime(CLOCK_MONOTONIC, &begin);
        do {
            browser_netsurf_l1_pump();
            struct hlcache_handle *content = browser_window_get_content(browser);
            struct box *tree = content && content_get_type(content) == CONTENT_HTML
                ? html_get_box_tree(content) : NULL;
            clock_gettime(CLOCK_MONOTONIC, &now);
            const long elapsed = (now.tv_sec - begin.tv_sec) * 1000
                + (now.tv_nsec - begin.tv_nsec) / 1000000;
            if (tree && tree->height > 0 && browser_window_redraw_ready(browser)) {
                log_line("netsurf: l1 boxes=%u height=%d ms=%ld temp=0", count_boxes(tree), tree->height, elapsed);
                error = record_page(browser);
                browser_window_destroy(browser);
                netsurf_exit();
                if (error != NSERROR_OK)
                    log_line("L3 failed: record_page (%d)", (int)error);
                browser_netsurf_text_destroy();
                return error == NSERROR_OK ? 0 : 1;
            }
            if (elapsed >= (snapshot ? 30000 : 5000))
                break;
            const struct timespec pause = { .tv_nsec = 1000000 };
            nanosleep(&pause, NULL);
        } while (true);
        stage = "html_get_box_tree/height";
        error = NSERROR_TIMEOUT;
        browser_window_destroy(browser);
    }
    browser_netsurf_text_destroy();
    log_line("L1 failed: %s (%d)", stage, (int)error);
    return 1;
}
