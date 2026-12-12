// SPDX-License-Identifier: GPL-2.0-only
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

#ifdef L1_XENON
#include "xsdk/log.h"
#define log_line xsdk_log_write
#else
#define log_line(...) do { printf(__VA_ARGS__); puts(""); } while (0)
#endif

struct gui_window {
    int scroll_x, scroll_y;
    struct rect dirty;
    bool invalidated;
};

struct bitmap {
    int width, height;
    bool opaque, modified;
    unsigned char rgba[];
};

static struct gui_window *window_create(struct browser_window *bw,
    struct gui_window *existing, gui_window_create_flags flags)
{
    (void)bw;
    (void)existing;
    (void)flags;
    return calloc(1, sizeof(struct gui_window));
}

static void window_destroy(struct gui_window *window)
{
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

static nserror text_width(const struct plot_font_style *style, const char *text, size_t length, int *width)
{
    int advance = (style->size / PLOT_STYLE_SCALE) / 2;
    if (advance < 1)
        advance = 1;
    *width = 0;
    for (size_t i = 0; i < length; ++i) {
        if (((unsigned char)text[i] & 0xc0) != 0x80)
            *width += advance;
    }
    return NSERROR_OK;
}

static nserror text_position(const struct plot_font_style *style, const char *text,
    size_t length, int x, size_t *offset, int *actual)
{
    *offset = 0;
    *actual = 0;
    while (*offset < length) {
        size_t next = *offset + 1;
        while (next < length && ((unsigned char)text[next] & 0xc0) == 0x80)
            ++next;
        int width;
        text_width(style, text + *offset, next - *offset, &width);
        if (width > x - *actual)
            break;
        *offset = next;
        *actual += width;
    }
    return NSERROR_OK;
}

static nserror text_split(const struct plot_font_style *style, const char *text,
    size_t length, int x, size_t *offset, int *actual)
{
    text_position(style, text, length, x, offset, actual);
    if (*offset == length)
        return NSERROR_OK;
    size_t space = *offset;
    while (space > 0 && text[space] != ' ')
        --space;
    if (space > 0)
        *offset = space;
    if (*offset == 0 && length) {
        *offset = 1;
        while (*offset < length && ((unsigned char)text[*offset] & 0xc0) == 0x80)
            ++*offset;
    }
    return text_width(style, text, *offset, actual);
}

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

int main(void)
{
#ifdef L1_XENON
    xsdk_log_open();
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
    static struct gui_bitmap_table bitmap = {
        .create = bitmap_create, .destroy = free, .set_opaque = bitmap_set_opaque,
        .get_opaque = bitmap_get_opaque, .get_buffer = bitmap_buffer,
        .get_rowstride = bitmap_stride, .get_width = bitmap_width,
        .get_height = bitmap_height, .modified = bitmap_modified, .render = bitmap_render,
    };
    static struct gui_layout_table layout = {
        .width = text_width, .position = text_position, .split = text_split,
    };
    const bitmap_fmt_t rgba = { .layout = BITMAP_LAYOUT_R8G8B8A8, .pma = false };
    const char *stage = "nsoption_init";
    nserror error = nsoption_init(NULL, NULL, NULL);
    if (error == NSERROR_OK) {
        nsoption_set_uint(disc_cache_size, 0);
        stage = "netsurf_register";
        error = browser_netsurf_l1_register(&window, &fetch, &bitmap, &layout);
    }
    if (error == NSERROR_OK) {
        bitmap_set_format(&rgba);
        stage = "netsurf_init";
        error = netsurf_init(NULL);
    }
    struct browser_window *browser = NULL;
    if (error == NSERROR_OK) {
        struct nsurl *url = NULL;
        stage = "nsurl_create";
        error = nsurl_create("data:text/html,%3Chtml%3E%3Cbody%3E%3Ch1%3EHello%3C/h1%3E%3Cp%3Etext%3C/p%3E%3C/body%3E%3C/html%3E", &url);
        if (error == NSERROR_OK) {
            stage = "browser_window_create";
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
            if (tree && tree->height > 0) {
                log_line("netsurf: l1 boxes=%u height=%d ms=%ld temp=1", count_boxes(tree), tree->height, elapsed);
                browser_window_destroy(browser);
                netsurf_exit();
#ifdef L1_XENON
                xsdk_log_close();
#endif
                return 0;
            }
            if (elapsed >= 5000)
                break;
            const struct timespec pause = { .tv_nsec = 1000000 };
            nanosleep(&pause, NULL);
        } while (true);
        stage = "html_get_box_tree/height";
        error = NSERROR_TIMEOUT;
        browser_window_destroy(browser);
    }
    log_line("L1 failed: %s (%d)", stage, (int)error);
#ifdef L1_XENON
    xsdk_log_close();
#endif
    return 1;
}
