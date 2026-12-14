// SPDX-License-Identifier: GPL-2.0-only
#include "p7_trace.h"
#include <stdio.h>
#include <libnsbmp.h>
#include <stdlib.h>
#include "utils/nsurl.h"
#ifdef L1_XENON
#include <xsdk/log.h>
#define image_log xsdk_log_write
#else
#define image_log(...) do { printf(__VA_ARGS__); puts(""); } while (0)
#endif
#include <string.h>
#include "cpu_frame.h"
#include "image_decode.h"
#include "netsurf/content.h"
#include "content/content_protected.h"
#include "content/content_factory.h"
#include "html/box.h"
#include "image/image_cache.h"

enum { TILE_SIDE = 64, ATLAS_SIDE = 1024, ATLAS_TILES = 256, NO_TILE = -1 };
static uint8_t *atlas;
static bool used[ATLAS_TILES];

/* Only resolved mask declarations are tracked, for fallback diagnostics. */
static char *mask_urls[512];
static size_t mask_count;
static size_t bitmap_count;
static size_t bitmap_bytes;

void trick_css_mask_trace(void (*callback)(const char *));

static bool is_mask_url(const char *url)
{
    for (size_t i = 0; i < mask_count; ++i) {
        if (strcmp(mask_urls[i], url) == 0)
            return true;
    }
    return false;
}

static void record_mask_url(const char *url)
{
    if (mask_count == sizeof(mask_urls) / sizeof(mask_urls[0]) || is_mask_url(url))
        return;
    char *copy = strdup(url);
    if (copy)
        mask_urls[mask_count++] = copy;
}

struct bitmap {
    int width, height, tile;
    bool opaque;
    uint8_t *rgba;
    plutovg_surface_t *premultiplied;
};

static size_t bitmap_stride(void *ptr)
{
    const struct bitmap *bitmap = ptr;
    return (size_t)(bitmap->tile == NO_TILE ? bitmap->width : ATLAS_SIDE) * 4;
}

static struct bitmap *bitmap_allocate(int width, int height, enum gui_bitmap_flags flags, bool allow_atlas)
{
    if (width <= 0 || height <= 0 || (uint64_t)width * height > 2 * 1024 * 1024)
        return NULL;
    struct bitmap *bitmap = calloc(1, sizeof(*bitmap));
    if (!bitmap)
        return NULL;
    bitmap->width = width;
    bitmap->height = height;
    bitmap->tile = NO_TILE;
    bitmap->opaque = (flags & BITMAP_OPAQUE) != 0;
    if (allow_atlas && width <= TILE_SIDE && height <= TILE_SIDE) {
        if (!atlas)
            atlas = calloc(ATLAS_SIDE * ATLAS_SIDE, 4);
        for (int tile = 0; atlas && tile < ATLAS_TILES; ++tile) {
            if (used[tile])
                continue;
            used[tile] = true;
            bitmap->tile = tile;
            const size_t x = (tile % (ATLAS_SIDE / TILE_SIDE)) * TILE_SIDE;
            const size_t y = (tile / (ATLAS_SIDE / TILE_SIDE)) * TILE_SIDE;
            bitmap->rgba = atlas + (y * ATLAS_SIDE + x) * 4;
            break;
        }
    }
    if (!bitmap->rgba)
        bitmap->rgba = malloc((size_t)width * height * 4);
    if (!bitmap->rgba) {
        free(bitmap);
        return NULL;
    }
    for (int y = 0; y < height; ++y) {
        uint8_t *row = bitmap->rgba + (size_t)y * bitmap_stride(bitmap);
        memset(row, 0, (size_t)width * 4);
        if (bitmap->opaque) {
            for (int x = 0; x < width; ++x)
                row[4 * x + 3] = 255;
        }
    }
    ++bitmap_count;
    if (bitmap->tile == NO_TILE)
        bitmap_bytes += (size_t)width * height * 4;
    return bitmap;
}

static void *bitmap_create(int width, int height, enum gui_bitmap_flags flags)
{
    return bitmap_allocate(width, height, flags, true);
}

static void bitmap_modified(void *ptr)
{
    struct bitmap *bitmap = ptr;
    if (bitmap->premultiplied) {
        bitmap_bytes -= (size_t)bitmap->width * bitmap->height * 4;
        plutovg_surface_destroy(bitmap->premultiplied);
    }
    bitmap->premultiplied = NULL;
}

static void bitmap_destroy(void *ptr)
{
    struct bitmap *bitmap = ptr;
    bitmap_modified(bitmap);
    --bitmap_count;
    if (bitmap->tile == NO_TILE) {
        bitmap_bytes -= (size_t)bitmap->width * bitmap->height * 4;
        free(bitmap->rgba);
    } else
        used[bitmap->tile] = false;
    free(bitmap);
}

void netsurf_cpu_release_atlas(void)
{
    trick_css_mask_trace(NULL);
    for (size_t i = 0; i < mask_count; ++i)
        free(mask_urls[i]);
    mask_count = 0;
    for (unsigned i = 0; i < ATLAS_TILES; ++i) {
        if (used[i])
            return;
    }
    free(atlas);
    atlas = NULL;
}

static void bitmap_set_opaque(void *ptr, bool opaque)
{
    struct bitmap *bitmap = ptr;
    if (bitmap->opaque != opaque)
        bitmap_modified(bitmap);
    bitmap->opaque = opaque;
}
static bool bitmap_opaque(void *p) { return ((struct bitmap *)p)->opaque; }
static uint8_t *bitmap_buffer(void *p) { return ((struct bitmap *)p)->rgba; }
static int bitmap_width(void *p) { return ((struct bitmap *)p)->width; }
static int bitmap_height(void *p) { return ((struct bitmap *)p)->height; }

static nserror bitmap_render(struct bitmap *destination, struct hlcache_handle *content)
{
    struct bitmap *source = content_get_bitmap(content);
    if (!source)
        return NSERROR_NOT_IMPLEMENTED;
    if (source == destination)
        return NSERROR_OK;
    for (int y = 0; y < destination->height; ++y) {
        const size_t sy = (size_t)y * source->height / destination->height;
        uint8_t *target = destination->rgba + (size_t)y * bitmap_stride(destination);
        const uint8_t *row = source->rgba + sy * bitmap_stride(source);
        for (int x = 0; x < destination->width; ++x)
            memcpy(target + x * 4, row + (size_t)x * source->width / destination->width * 4, 4);
    }
    destination->opaque = source->opaque;
    bitmap_modified(destination);
    return NSERROR_OK;
}

struct gui_bitmap_table netsurf_cpu_bitmap = {
    .create = bitmap_create, .destroy = bitmap_destroy, .set_opaque = bitmap_set_opaque,
    .get_opaque = bitmap_opaque, .get_buffer = bitmap_buffer, .get_rowstride = bitmap_stride,
    .get_width = bitmap_width, .get_height = bitmap_height, .modified = bitmap_modified,
    .render = bitmap_render,
};

plutovg_surface_t *netsurf_cpu_bitmap_surface(struct bitmap *bitmap)
{
    if (!bitmap->premultiplied) {
        plutovg_surface_t *surface = plutovg_surface_create(bitmap->width, bitmap->height);
        if (!surface)
            return NULL;
        for (int y = 0; y < bitmap->height; ++y) {
            const uint8_t *src = bitmap->rgba + (size_t)y * bitmap_stride(bitmap);
            uint32_t *dst = (void *)(plutovg_surface_get_data(surface) +
                                    (size_t)y * plutovg_surface_get_stride(surface));
            for (int x = 0; x < bitmap->width; ++x) {
                unsigned a = bitmap->opaque ? 255 : src[4*x+3];
                unsigned r = (src[4*x] * a + 127) / 255;
                unsigned g = (src[4*x+1] * a + 127) / 255;
                unsigned b = (src[4*x+2] * a + 127) / 255;
                dst[x] = a << 24 | r << 16 | g << 8 | b;
            }
        }
        bitmap->premultiplied = surface;
        bitmap_bytes += (size_t)bitmap->width * bitmap->height * 4;
    }
    return bitmap->premultiplied;
}

/* libnsbmp writes packed RGBA rows and does not request the atlas stride. */
static void *ico_bitmap_create(int width, int height, unsigned flags)
{
    return bitmap_allocate(width, height, (flags & BMP_OPAQUE) ? BITMAP_OPAQUE : BITMAP_NONE, false);
}

static struct bitmap *decode_ico(const uint8_t *data, size_t size)
{
    ico_collection ico = {0};
    bmp_bitmap_callback_vt callbacks = {
        ico_bitmap_create, bitmap_destroy, bitmap_buffer
    };
    if (ico_collection_create(&ico, &callbacks) != BMP_OK)
        return NULL;
    struct bitmap *bitmap = NULL;
    if (ico_analyse(&ico, size, (uint8_t *)data) == BMP_OK) {
        bmp_image *entry = ico_find(&ico, 32, 32);
        if (entry && bmp_decode(entry) == BMP_OK) {
            bitmap = entry->bitmap;
            entry->bitmap = NULL;
        }
    }
    ico_finalise(&ico);
    return bitmap;
}

static struct bitmap *decode(struct content *content)
{
    size_t size;
    const uint8_t *data = content__get_source_data(content, &size);
    lwc_string *mime = content__get_mime_type(content);
    const char *type = mime ? lwc_string_data(mime) : "unknown";
    const bool ico = strcmp(type, "image/x-icon") == 0 ||
                     strcmp(type, "image/vnd.microsoft.icon") == 0;
    const char *url = nsurl_access(content_get_url(content));
    p7_trace("trace: image-decode url=%.*s", (int)strcspn(url, "?#"), url);
    struct browser_image image = {0};
    const bool ready = !ico &&
        browser_image_decode_page((const char *)data, size, &image) == IMAGE_READY;
    struct bitmap *bitmap = ico ? decode_ico(data, size) :
        ready ? bitmap_create(image.width, image.height, BITMAP_NONE) : NULL;
    const char *handler = ico ? "nsbmp" :
        strcmp(type, "image/svg+xml") == 0 ? "plutosvg" : "image_decode";
    image_log("image: url=%.*s mime=%s handler=%s w=%u h=%u bytes=%zu",
              (int)strcspn(url, "?#"), url, type, bitmap ? handler : "none",
              bitmap ? (unsigned)bitmap->width : 0, bitmap ? (unsigned)bitmap->height : 0, size);
    if (is_mask_url(url))
        image_log("css: mask url=%s w=%u h=%u mode=bg fallback=1 found=%d", url,
                  bitmap ? (unsigned)bitmap->width : 0, bitmap ? (unsigned)bitmap->height : 0,
                  bitmap != NULL);
    if (mime)
        lwc_string_unref(mime);
    if (bitmap && !ico) {
        bool opaque = true;
        for (unsigned y = 0; y < image.height; ++y) {
            uint8_t *row = bitmap->rgba + y * bitmap_stride(bitmap);
            for (unsigned x = 0; x < image.width; ++x) {
                const uint32_t pixel = image.pixels[(size_t)y * image.width + x];
                row[x*4] = pixel >> 16;
                row[x*4+1] = pixel >> 8;
                row[x*4+2] = pixel;
                row[x*4+3] = pixel >> 24;
                opaque &= row[x*4+3] == 255;
            }
        }
        bitmap_set_opaque(bitmap, opaque);
    }
    browser_image_release(&image);
    return bitmap;
}

static bool image_complete(struct content *content)
{
    struct bitmap *bitmap = decode(content);
    if (!bitmap)
        return false;
    content->width = bitmap->width;
    content->height = bitmap->height;
    content->size = (size_t)bitmap->width * bitmap->height * 4;
    if (image_cache_add(content, bitmap, decode) != NSERROR_OK) {
        bitmap_destroy(bitmap);
        return false;
    }
    content_set_ready(content);
    content_set_done(content);
    return true;
}

static nserror image_create(const content_handler *handler, lwc_string *mime,
    const struct http_parameter *params, struct llcache_handle *cache,
    const char *charset, bool quirks, struct content **output)
{
    struct content *content = calloc(1, sizeof(*content));
    if (!content)
        return NSERROR_NOMEM;
    const nserror error = content__init(content, handler, mime, params, cache, charset, quirks);
    if (error != NSERROR_OK) {
        free(content);
        return error;
    }
    *output = content;
    return NSERROR_OK;
}

static nserror image_clone(const struct content *source, struct content **output)
{
    struct content *content = calloc(1, sizeof(*content));
    if (!content)
        return NSERROR_NOMEM;
    const nserror error = content__clone(source, content);
    if (error != NSERROR_OK) {
        content_destroy(content);
        return error;
    }
    if ((source->status == CONTENT_STATUS_READY || source->status == CONTENT_STATUS_DONE) &&
        !image_complete(content)) {
        content_destroy(content);
        return NSERROR_CLONE_FAILED;
    }
    *output = content;
    return NSERROR_OK;
}

void netsurf_cpu_bitmap_usage(size_t *count, size_t *bytes)
{
    *count = bitmap_count;
    *bytes = bitmap_bytes + (atlas ? ATLAS_SIDE * ATLAS_SIDE * 4 : 0);
}

nserror netsurf_cpu_register_images(void)
{
    trick_css_mask_trace(record_mask_url);
    static const content_handler handler = {
        .create = image_create, .data_complete = image_complete, .destroy = image_cache_destroy,
        .redraw = image_cache_redraw, .clone = image_clone, .get_internal = image_cache_get_internal,
        .type = image_cache_content_type, .is_opaque = image_cache_is_opaque,
    };
    static const char *const types[] = {
        "image/png", "image/jpeg", "image/gif", "image/bmp", "image/x-icon",
        "image/vnd.microsoft.icon", "image/svg+xml",
#ifdef XB360_WEBP
        "image/webp",
#endif
    };
    for (size_t i = 0; i < sizeof(types) / sizeof(*types); ++i) {
        const nserror error = content_factory_register_handler(types[i], &handler);
        if (error != NSERROR_OK)
            return error;
    }
    return NSERROR_OK;
}
