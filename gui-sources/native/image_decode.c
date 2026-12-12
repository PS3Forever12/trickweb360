/* SPDX-License-Identifier: GPL-2.0-only */
#include "image_decode.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef XB360_WEBP
#include "src/webp/decode.h"
#endif
#ifdef XB360_WEBP_DEMUX
#include "src/webp/demux.h"
#endif
#ifdef XB360_NETSURF_IMAGES
#include <nsgif.h>
#include <libnsbmp.h>
#endif
#ifdef XB360_JPEG_TURBO
#include <setjmp.h>
#include <stdio.h>
#include "jpeglib.h"
#endif

enum {
    IMAGE_SOURCE_SIDE = 2048,
    IMAGE_SOURCE_PIXELS = 2 * 1024 * 1024,
    IMAGE_TEXTURE_SIDE = 2048,
    IMAGE_TEXTURE_PIXELS = IMAGE_SOURCE_PIXELS,
    IMAGE_ALLOC_LIMIT = 12 * 1024 * 1024
};

static void *image_alloc(size_t bytes)
{
    return bytes <= IMAGE_ALLOC_LIMIT ? malloc(bytes) : NULL;
}

static void *image_realloc(void *ptr, size_t bytes)
{
    return bytes <= IMAGE_ALLOC_LIMIT ? realloc(ptr, bytes) : NULL;
}

/* Множитель растра для векторных картинок: задаёт layout перед декодом, чтобы SVG
 * rasterизовался сразу под конечный размер на экране, а не растягивался потом. */
float g_svg_render_scale = 1.0f;

void browser_image_set_svg_scale(float scale)
{
    g_svg_render_scale = scale >= 1.0f ? (scale <= 4.0f ? scale : 4.0f) : 1.0f;
}

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_MAX_DIMENSIONS IMAGE_SOURCE_SIDE
#define STBI_MALLOC(n) image_alloc(n)
#define STBI_REALLOC(p, n) image_realloc(p, n)
#define STBI_FREE(p) free(p)
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define NANOSVG_IMPLEMENTATION
#include "plutosvg.h"
#include "plutovg.h"
#define NANOSVGRAST_IMPLEMENTATION


void browser_image_new_generation(struct browser_image *image)
{
    static atomic_uint generation;
    image->generation = atomic_fetch_add_explicit(&generation, 1, memory_order_relaxed) + 1;
}

void browser_image_release(struct browser_image *image)
{
    stbi_image_free(image->pixels);
    stbi_image_free(image->frame_delays);
    *image = (struct browser_image){0};
}

static void resample_argb(const unsigned char *rgba, unsigned width, unsigned height,
                          uint32_t *pixels, unsigned out_width, unsigned out_height, bool preserve_alpha)
{
    for (unsigned y = 0; y < out_height; ++y) {
        unsigned y0 = y * height / out_height, y1 = (y + 1) * height / out_height;
        for (unsigned x = 0; x < out_width; ++x) {
            unsigned x0 = x * width / out_width, x1 = (x + 1) * width / out_width;
            unsigned red = 0, green = 0, blue = 0, opacity = 0;
            for (unsigned row = y0; row < y1; ++row) {
                for (unsigned col = x0; col < x1; ++col) {
                    const unsigned char *p = rgba + ((size_t)row * width + col) * 4;
                    unsigned alpha = p[3], inverse = 255 - alpha;
                    if (preserve_alpha) {
                        opacity += alpha;
                        red += p[0] * alpha;
                        green += p[1] * alpha;
                        blue += p[2] * alpha;
                    } else {
                        red += (p[0] * alpha + 16 * inverse) / 255;
                        green += (p[1] * alpha + 23 * inverse) / 255;
                        blue += (p[2] * alpha + 34 * inverse) / 255;
                    }
                }
            }
            unsigned area = (x1 - x0) * (y1 - y0);
            uint32_t alpha = preserve_alpha ? opacity / area : 255;
            unsigned divisor = preserve_alpha ? opacity : area;
            pixels[(size_t)y * out_width + x] = divisor ? alpha << 24 |
                (red / divisor) << 16 | (green / divisor) << 8 | (blue / divisor) : 0;
        }
    }
}

/* NetSurf отдаёт готовые uint32-пиксели (на big-endian это 0xAARRGGBB), поэтому
 * для его результатов нужен отдельный ресемплер: resample_argb читает байты RGBA. */
static void resample_argb32(const uint32_t *source, unsigned width, unsigned height,
                            uint32_t *pixels, unsigned out_width, unsigned out_height,
                            bool preserve_alpha)
{
    for (unsigned y = 0; y < out_height; ++y) {
        unsigned y0 = y * height / out_height, y1 = (y + 1) * height / out_height;
        for (unsigned x = 0; x < out_width; ++x) {
            unsigned x0 = x * width / out_width, x1 = (x + 1) * width / out_width;
            unsigned red = 0, green = 0, blue = 0, opacity = 0;
            for (unsigned row = y0; row < y1; ++row) {
                for (unsigned col = x0; col < x1; ++col) {
                    uint32_t value = source[(size_t)row * width + col];
                    unsigned alpha = (value >> 24) & 0xffu, inverse = 255 - alpha;
                    unsigned r = (value >> 16) & 0xffu, g = (value >> 8) & 0xffu, b = value & 0xffu;
                    if (preserve_alpha) {
                        opacity += alpha;
                        red += r * alpha;
                        green += g * alpha;
                        blue += b * alpha;
                    } else {
                        red += (r * alpha + 16 * inverse) / 255;
                        green += (g * alpha + 23 * inverse) / 255;
                        blue += (b * alpha + 34 * inverse) / 255;
                    }
                }
            }
            unsigned area = (x1 - x0) * (y1 - y0);
            uint32_t alpha = preserve_alpha ? opacity / area : 255;
            unsigned divisor = preserve_alpha ? opacity : area;
            pixels[(size_t)y * out_width + x] = divisor ? alpha << 24 |
                (red / divisor) << 16 | (green / divisor) << 8 | (blue / divisor) : 0;
        }
    }
}

enum { GIF_DECODE_LIMIT = 2 * 1024 * 1024, GIF_FRAME_LIMIT = 64 };

static bool skip_gif_blocks(const unsigned char *data, size_t size, size_t *at)
{
    while (*at < size) {
        size_t bytes = data[(*at)++];
        if (!bytes)
            return true;
        if (bytes > size - *at)
            return false;
        *at += bytes;
    }
    return false;
}

static unsigned gif_frames(const unsigned char *data, size_t size, unsigned max_frames)
{
    if (size < 13 || !max_frames)
        return 0;
    size_t at = 13;
    if (data[10] & 0x80)
        at += 3u << ((data[10] & 7) + 1);
    unsigned frames = 0;
    while (at < size) {
        unsigned block = data[at++];
        if (block == 0x3B)
            return frames;
        if (block == 0x21) {
            if (at == size)
                break;
            ++at;
        } else if (block == 0x2C) {
            if (++frames > max_frames || size - at < 9)
                return 0;
            unsigned flags = data[at + 8];
            at += 9;
            if (flags & 0x80)
                at += 3u << ((flags & 7) + 1);
            if (at >= size)
                return 0;
            ++at;
        } else {
            return 0;
        }
        if (!skip_gif_blocks(data, size, &at))
            break;
    }
    return 0;
}

static bool decode_animated_gif(const unsigned char *data, size_t size, unsigned width,
                                unsigned height, struct browser_image *image)
{
    size_t pixels_per_frame = (size_t)width * height;
    unsigned allowed = GIF_DECODE_LIMIT / (pixels_per_frame * 4);
    if (allowed > GIF_FRAME_LIMIT)
        allowed = GIF_FRAME_LIMIT;
    unsigned expected = gif_frames(data, size, allowed);
    if (expected < 2)
        return false;
    int *delays = NULL, frames = 0, decoded_width, decoded_height, channels;
    unsigned char *rgba = stbi_load_gif_from_memory(data, (int)size, &delays, &decoded_width,
                                                   &decoded_height, &frames, &channels, 4);
    if (!rgba || !delays || decoded_width != (int)width || decoded_height != (int)height ||
        frames != (int)expected) {
        stbi_image_free(rgba);
        stbi_image_free(delays);
        return false;
    }
    unsigned duration = 0;
    uint32_t *pixels = (uint32_t *)rgba;
    for (unsigned i = 0; i < expected; ++i) {
        size_t offset = i * pixels_per_frame;
        resample_argb(rgba + offset * 4, width, height, pixels + offset, width, height, false);
        if (delays[i] < 30)
            delays[i] = 100;
        duration += (unsigned)delays[i];
    }
    browser_image_release(image);
    *image = (struct browser_image){.pixels = pixels, .width = width, .height = height,
                                   .source_width = width, .source_height = height,
                                   .frame_count = expected, .frame_delays = delays,
                                   .duration_ms = duration};
    return true;
}


#ifdef XB360_NETSURF_IMAGES
/* Test69: libnsgif из NetSurf вместо стb-декодера GIF.  stb требует, чтобы число
 * кадров совпадало с подсчитанным вручную, и не разбирает disposal method —
 * из-за этого анимации на форумах обрываются на первом кадре.  libnsgif отдаёт
 * готовые ARGB8888-битмапы (на big-endian это наш 0xAARRGGBB) и сам считает
 * задержки. */
struct netsurf_bitmap {
    uint32_t *pixels;
    uint32_t rowspan;
    int width, height;
};

static void netsurf_bitmap_free(struct netsurf_bitmap *bitmap)
{
    if (!bitmap)
        return;
    free(bitmap->pixels);
    free(bitmap);
}

/* --- GIF --- */
static nsgif_bitmap_t *gif_bitmap_create(int width, int height)
{
    if (width <= 0 || height <= 0 || (size_t)width * (size_t)height > IMAGE_SOURCE_PIXELS)
        return NULL;
    struct netsurf_bitmap *bitmap = calloc(1, sizeof(*bitmap));
    if (!bitmap)
        return NULL;
    bitmap->pixels = calloc((size_t)width * height, sizeof(uint32_t));
    if (!bitmap->pixels) {
        free(bitmap);
        return NULL;
    }
    bitmap->width = width;
    bitmap->height = height;
    bitmap->rowspan = (uint32_t)width;
    return (nsgif_bitmap_t *)bitmap;
}

static void gif_bitmap_destroy(nsgif_bitmap_t *bitmap)
{
    netsurf_bitmap_free((struct netsurf_bitmap *)bitmap);
}

static uint8_t *gif_bitmap_get_buffer(nsgif_bitmap_t *bitmap)
{
    struct netsurf_bitmap *own = (struct netsurf_bitmap *)bitmap;
    return own && own->pixels ? (uint8_t *)own->pixels : NULL;
}

static uint32_t gif_bitmap_get_rowspan(nsgif_bitmap_t *bitmap)
{
    struct netsurf_bitmap *own = (struct netsurf_bitmap *)bitmap;
    return own ? own->rowspan : 0;
}

static const nsgif_bitmap_cb_vt gif_callbacks = {
    gif_bitmap_create, gif_bitmap_destroy, gif_bitmap_get_buffer,
    NULL, NULL, NULL, gif_bitmap_get_rowspan
};

static bool decode_animated_gif_netsurf(const unsigned char *data, size_t size,
                                        unsigned max_frames, struct browser_image *image)
{
    nsgif_t *gif = NULL;
    if (nsgif_create(&gif_callbacks, NSGIF_BITMAP_FMT_ARGB8888, &gif) != NSGIF_OK || !gif)
        return false;
    /* data_scan может сообщить о неполных данных — это не причина отказываться:
     * кадры, разобранные до ошибки, пригодны. */
    (void)nsgif_data_scan(gif, size, data);
    nsgif_data_complete(gif);
    const nsgif_info_t *info = nsgif_get_info(gif);
    if (!info || !info->width || !info->height || info->width > IMAGE_SOURCE_SIDE ||
        info->height > IMAGE_SOURCE_SIDE ||
        (size_t)info->width * info->height > IMAGE_SOURCE_PIXELS) {
        nsgif_destroy(gif);
        return false;
    }
    unsigned out_width = info->width, out_height = info->height;
    while (out_width > IMAGE_TEXTURE_SIDE || out_height > IMAGE_TEXTURE_SIDE ||
           (size_t)out_width * out_height > IMAGE_TEXTURE_PIXELS / 4) {
        out_width = (out_width + 1) / 2;
        out_height = (out_height + 1) / 2;
    }
    unsigned count = info->frame_count;
    const unsigned gif_width = info->width, gif_height = info->height;
    const uint32_t gif_background = info->background | 0xff000000u;
    if (count < 2 || count > max_frames) {
        nsgif_destroy(gif);
        return false;
    }
    size_t pixels_per_frame = (size_t)info->width * info->height;
    uint32_t *frames = image_alloc(pixels_per_frame * count * sizeof(uint32_t));
    if ((size_t)pixels_per_frame * count * sizeof(uint32_t) > 12 * 1024 * 1024) {
        nsgif_destroy(gif);
        return false;
    }
    int *delays = image_alloc(count * sizeof(int));
    uint32_t *canvas = image_alloc(pixels_per_frame * sizeof(uint32_t));
    if (!frames || !delays || !canvas) {
        free(frames);
        free(delays);
        free(canvas);
        nsgif_destroy(gif);
        return false;
    }
    /* стартовый холст — фон палитры GIF */
    uint32_t background = gif_background;
    for (size_t i = 0; i < pixels_per_frame; ++i)
        canvas[i] = background;
    uint32_t *history = image_alloc(pixels_per_frame * sizeof(uint32_t));

    bool okay = true;
    unsigned duration = 0, produced = 0;
    for (unsigned step = 0; step < count; ++step) {
        nsgif_rect_t area = {0, 0, 0, 0};
        uint32_t delay_cs = 0, frame = 0;
        if (nsgif_frame_prepare(gif, &area, &delay_cs, &frame) != NSGIF_OK) {
            okay = produced >= 2;
            break;
        }
        nsgif_bitmap_t *bitmap = NULL;
        if (nsgif_frame_decode(gif, frame, &bitmap) != NSGIF_OK || !bitmap) {
            okay = produced >= 2;
            break;
        }
        const uint32_t *source = (const uint32_t *)gif_bitmap_get_buffer(bitmap);
        uint32_t span = gif_bitmap_get_rowspan(bitmap);
        const nsgif_frame_info_t *detail = nsgif_get_frame_info(gif, frame);
        if (history && detail &&
            (detail->disposal == NSGIF_DISPOSAL_RESTORE_PREV ||
             detail->disposal == NSGIF_DISPOSAL_RESTORE_QUIRK))
            for (uint32_t y = area.y0; y < area.y1 && y < info->height; ++y)
                memcpy(history + (size_t)y * info->width,
                       canvas + (size_t)y * info->width,
                       (size_t)(area.x1 - area.x0 < info->width ? area.x1 - area.x0
                                                                : info->width) * sizeof(uint32_t));
        for (uint32_t y = area.y0; y < area.y1 && y < info->height; ++y)
            for (uint32_t x = area.x0; x < area.x1 && x < info->width; ++x) {
                uint32_t pixel = source[(size_t)y * span + x];
                if (pixel >> 24)                            /* не прозрачный */
                    canvas[(size_t)y * info->width + x] = pixel;
            }
        memcpy(frames + (size_t)produced * pixels_per_frame, canvas,
               pixels_per_frame * sizeof(uint32_t));
        unsigned delay = delay_cs * 10u;
        if (delay < 30u)
            delay = 100u;
        delays[produced] = (int)delay;
        duration += delay;
        ++produced;
        if (detail && (detail->disposal == NSGIF_DISPOSAL_RESTORE_BG))
            for (uint32_t y = area.y0; y < area.y1 && y < info->height; ++y)
                for (uint32_t x = area.x0; x < area.x1 && x < info->width; ++x)
                    canvas[(size_t)y * info->width + x] = background;
        else if (history && detail &&
                 (detail->disposal == NSGIF_DISPOSAL_RESTORE_PREV ||
                  detail->disposal == NSGIF_DISPOSAL_RESTORE_QUIRK))
            for (uint32_t y = area.y0; y < area.y1 && y < info->height; ++y)
                memcpy(canvas + (size_t)y * info->width,
                       history + (size_t)y * info->width,
                       (size_t)(area.x1 - area.x0 < info->width ? area.x1 - area.x0
                                                                : info->width) * sizeof(uint32_t));
    }
    free(history);
    nsgif_destroy(gif);
    if (!okay || produced < 2) {
        free(frames);
        free(delays);
        free(canvas);
        return false;
    }
    free(canvas);
    uint32_t *pixels = frames;
    if (out_width != gif_width || out_height != gif_height) {
        uint32_t *scaled = image_alloc((size_t)out_width * out_height * produced * sizeof(uint32_t));
        if (scaled) {
            for (unsigned i = 0; i < produced; ++i)
                resample_argb32(frames + (size_t)i * gif_width * gif_height, gif_width, gif_height,
                                scaled + (size_t)i * out_width * out_height,
                                out_width, out_height, true);
            free(frames);
            pixels = scaled;
        } else {
            out_width = gif_width;
            out_height = gif_height;
        }
    }
    browser_image_release(image);
    *image = (struct browser_image){.pixels = pixels, .width = out_width, .height = out_height,
                                   .source_width = gif_width, .source_height = gif_height,
                                   .frame_count = produced, .frame_delays = delays,
                                   .duration_ms = duration};
    return true;
}
#endif /* XB360_NETSURF_IMAGES */


#ifdef XB360_NETSURF_IMAGES
/* --- BMP/ICO (libnsbmp).  До этого BMP вообще не декодировался: stb-путь в
 * decode_image принимает только png/jpeg/gif.  libnsbmp пишет ARGB в нативный
 * uint32, то есть на big-endian это ровно наш 0xAARRGGBB. */
struct bmp_bitmap {
    uint32_t *pixels;
    int width, height;
};

static void *bmp_bitmap_create(int width, int height, unsigned int state)
{
    (void)state;
    if (width <= 0 || height <= 0 || (size_t)width * (size_t)height > IMAGE_SOURCE_PIXELS)
        return NULL;
    struct bmp_bitmap *bitmap = calloc(1, sizeof(*bitmap));
    if (!bitmap)
        return NULL;
    bitmap->pixels = calloc((size_t)width * height, sizeof(uint32_t));
    if (!bitmap->pixels) {
        free(bitmap);
        return NULL;
    }
    bitmap->width = width;
    bitmap->height = height;
    return bitmap;
}

static void bmp_bitmap_destroy(void *bitmap)
{
    struct bmp_bitmap *own = bitmap;
    if (!own)
        return;
    free(own->pixels);
    free(own);
}

static unsigned char *bmp_bitmap_get_buffer(void *bitmap)
{
    struct bmp_bitmap *own = bitmap;
    return own && own->pixels ? (unsigned char *)own->pixels : NULL;
}

/* В этой версии libnsbmp в таблице колбэков только create/destroy/get_buffer. */
static const bmp_bitmap_callback_vt bmp_callbacks = {
    bmp_bitmap_create, bmp_bitmap_destroy, bmp_bitmap_get_buffer
};

static enum image_result decode_bmp(const char *data, size_t size,
                                    struct browser_image *image, bool page)
{
    bmp_image bmp = {0};
    if (bmp_create(&bmp, (bmp_bitmap_callback_vt *)&bmp_callbacks) != BMP_OK)
        return IMAGE_REJECTED;
    /* libnsbmp не изменяет вход — const снимается из- сигнатуры библиотеки. */
    if (bmp_analyse(&bmp, size, (uint8_t *)(uintptr_t)data) != BMP_OK) {
        bmp_finalise(&bmp);
        return IMAGE_REJECTED;
    }
    if (!bmp.width || !bmp.height || bmp.width > IMAGE_SOURCE_SIDE ||
        bmp.height > IMAGE_SOURCE_SIDE ||
        (size_t)bmp.width * bmp.height > IMAGE_SOURCE_PIXELS) {
        bmp_finalise(&bmp);
        return IMAGE_REJECTED;
    }
    bmp_result result = bmp_decode(&bmp);
    if (result != BMP_OK && result != BMP_INSUFFICIENT_DATA) {
        bmp_finalise(&bmp);
        return IMAGE_REJECTED;
    }
    struct bmp_bitmap *bitmap = bmp.bitmap;
    uint32_t *source = bitmap ? bitmap->pixels : NULL;
    if (!source) {
        bmp_finalise(&bmp);
        return IMAGE_REJECTED;
    }
    unsigned width = bmp.width, height = bmp.height;
    unsigned out_width = width, out_height = height;
    while (out_width > IMAGE_TEXTURE_SIDE || out_height > IMAGE_TEXTURE_SIDE ||
           (size_t)out_width * out_height > IMAGE_TEXTURE_PIXELS) {
        out_width = (out_width + 1) / 2;
        out_height = (out_height + 1) / 2;
    }
    uint32_t *pixels = image_alloc((size_t)out_width * out_height * sizeof(*pixels));
    if (!pixels) {
        bmp_finalise(&bmp);
        return IMAGE_REJECTED;
    }
    resample_argb32(source, width, height, pixels, out_width, out_height, page);
    browser_image_release(image);
    *image = (struct browser_image){.pixels = pixels, .width = out_width, .height = out_height,
                                   .source_width = width, .source_height = height};
    bmp_finalise(&bmp);
    browser_image_new_generation(image);
    return IMAGE_READY;
}
#endif /* XB360_NETSURF_IMAGES */

unsigned browser_image_frame_at(const struct browser_image *image, uint64_t elapsed_ms)
{
    if (!image->duration_ms)
        return 0;
    unsigned time = (unsigned)(elapsed_ms % image->duration_ms);
    for (unsigned i = 0; i < image->frame_count; ++i) {
        unsigned delay = (unsigned)image->frame_delays[i];
        if (time < delay)
            return i;
        time -= delay;
    }
    return 0;
}

#ifdef XB360_WEBP
#ifdef XB360_WEBP_DEMUX
enum { WEBP_ANIM_LIMIT = 4 * 1024 * 1024, WEBP_ANIM_FRAMES = 48 };

static enum image_result decode_animated_webp(const char *data, size_t size,
                                               struct browser_image *image, bool page)
{
    WebPData webp_data = {.bytes = (const uint8_t *)data, .size = size};
    WebPAnimDecoderOptions options;
    if (!WebPAnimDecoderOptionsInit(&options))
        return IMAGE_REJECTED;
    options.color_mode = MODE_RGBA;
    options.use_threads = 0;
    WebPAnimDecoder *decoder = WebPAnimDecoderNew(&webp_data, &options);
    if (!decoder)
        return IMAGE_REJECTED;
    WebPAnimInfo info;
    if (!WebPAnimDecoderGetInfo(decoder, &info) || !info.canvas_width || !info.canvas_height ||
        !info.frame_count || info.canvas_width > 4096 || info.canvas_height > 4096 ||
        (uint64_t)info.canvas_width * info.canvas_height > IMAGE_SOURCE_PIXELS) {
        WebPAnimDecoderDelete(decoder);
        return IMAGE_REJECTED;
    }
    unsigned width = info.canvas_width, height = info.canvas_height;
    while (width > IMAGE_TEXTURE_SIDE || height > IMAGE_TEXTURE_SIDE ||
           width * height > IMAGE_TEXTURE_PIXELS) {
        width = (width + 1) / 2;
        height = (height + 1) / 2;
    }
    size_t frame_pixels = (size_t)width * height;
    unsigned allowed = (unsigned)(WEBP_ANIM_LIMIT / (frame_pixels * 4));
    if (allowed < 1)
        allowed = 1;
    if (allowed > WEBP_ANIM_FRAMES)
        allowed = WEBP_ANIM_FRAMES;
    unsigned wanted = info.frame_count < allowed ? info.frame_count : allowed;
    uint32_t *pixels = image_alloc(frame_pixels * wanted * sizeof(uint32_t));
    int *delays = calloc(wanted, sizeof(int));
    if (!pixels || !delays) {
        free(pixels);
        free(delays);
        WebPAnimDecoderDelete(decoder);
        return IMAGE_REJECTED;
    }
    unsigned frames = 0, duration = 0, previous = 0;
    while (frames < wanted && WebPAnimDecoderHasMoreFrames(decoder)) {
        uint8_t *buffer = NULL;
        int timestamp = 0;
        if (!WebPAnimDecoderGetNext(decoder, &buffer, &timestamp) || !buffer)
            break;
        uint32_t *target = pixels + frames * frame_pixels;
        if (width == info.canvas_width && height == info.canvas_height)
            memcpy(target, buffer, frame_pixels * sizeof(uint32_t));
        else
            resample_argb(buffer, info.canvas_width, info.canvas_height, target, width, height, page);
        unsigned delay = (unsigned)(timestamp - (int)previous);
        previous = (unsigned)timestamp;
        if (delay < 10)
            delay = 100;
        if (delay > 10000)
            delay = 10000;
        delays[frames] = (int)delay;
        duration += delay;
        ++frames;
    }
    WebPAnimDecoderDelete(decoder);
    if (!frames) {
        free(pixels);
        free(delays);
        return IMAGE_REJECTED;
    }
    browser_image_release(image);
    if (frames == 1) {
        free(delays);
        *image = (struct browser_image){.pixels = pixels, .width = width, .height = height,
                                       .source_width = info.canvas_width,
                                       .source_height = info.canvas_height};
    } else {
        *image = (struct browser_image){.pixels = pixels, .width = width, .height = height,
                                       .source_width = info.canvas_width,
                                       .source_height = info.canvas_height,
                                       .frame_count = frames, .frame_delays = delays,
                                       .duration_ms = duration};
    }
    browser_image_new_generation(image);
    return IMAGE_READY;
}
#endif

static enum image_result decode_webp(const char *data, size_t size, struct browser_image *image, bool page)
{
    enum { WEBP_SOURCE_SIDE = 4096, WEBP_SOURCE_PIXELS = 8 * 1024 * 1024 };
    WebPDecoderConfig config;
    if (!WebPInitDecoderConfig(&config) ||
        WebPGetFeatures((const uint8_t *)data, size, &config.input) != VP8_STATUS_OK ||
        config.input.width <= 0 || config.input.height <= 0 ||
        config.input.width > WEBP_SOURCE_SIDE || config.input.height > WEBP_SOURCE_SIDE ||
        config.input.width * config.input.height > WEBP_SOURCE_PIXELS)
        return IMAGE_REJECTED;
#ifdef XB360_WEBP_DEMUX
    if (config.input.has_animation)
        return decode_animated_webp(data, size, image, page);
#else
    if (config.input.has_animation)
        return IMAGE_REJECTED;
#endif

    unsigned width = (unsigned)config.input.width, height = (unsigned)config.input.height;
    while (width > IMAGE_TEXTURE_SIDE || height > IMAGE_TEXTURE_SIDE ||
           width * height > IMAGE_TEXTURE_PIXELS) {
        width = (width + 1) / 2;
        height = (height + 1) / 2;
    }
    size_t bytes = (size_t)width * height * 4;
    uint32_t *pixels = image_alloc(bytes);
    if (!pixels)
        return IMAGE_REJECTED;
    config.options.use_scaling = width != (unsigned)config.input.width ||
                                 height != (unsigned)config.input.height;
    config.options.scaled_width = (int)width;
    config.options.scaled_height = (int)height;
    config.output.colorspace = MODE_RGBA;
    config.output.is_external_memory = 1;
    config.output.u.RGBA.rgba = (uint8_t *)pixels;
    config.output.u.RGBA.stride = (int)width * 4;
    config.output.u.RGBA.size = bytes;
    VP8StatusCode status = WebPDecode((const uint8_t *)data, size, &config);
    WebPFreeDecBuffer(&config.output);
    if (status != VP8_STATUS_OK) {
        free(pixels);
        return IMAGE_REJECTED;
    }

    resample_argb((const unsigned char *)pixels, width, height, pixels, width, height, page);
    browser_image_release(image);
    *image = (struct browser_image){.pixels = pixels, .width = width, .height = height,
                                   .source_width = config.input.width,
                                   .source_height = config.input.height};
    return IMAGE_READY;
}
#endif

static bool is_svg(const char *data, size_t size)
{
    size_t i = size >= 3 && !memcmp(data, "\xef\xbb\xbf", 3) ? 3 : 0;
    while (i < size && isspace((unsigned char)data[i]))
        ++i;
    if (size - i >= 2 && data[i] == '<' && (data[i + 1] == '?' || data[i + 1] == '!')) {
        // Skip a bounded XML prologue, comment or doctype before the root.
        for (; i + 4 < size && i < 2048; ++i) {
            if (data[i] == '<' && isalpha((unsigned char)data[i + 1]))
                break;
        }
    }
    return size - i >= 5 && !memcmp(data + i, "<svg", 4) &&
           (isspace((unsigned char)data[i + 4]) || data[i + 4] == '>');
}

/* Test66: PlutoSVG/PlutoVG вместо nanosvg — градиенты, clipPath, маски. */
static enum image_result decode_svg(const char *data, size_t size, struct browser_image *image, bool page)
{
    /* 64 КиБ отсекал реальные векторные логотипы: Wikipedia enwiki-25.svg — 115 918
     * байт, и в логе он уходил в image rejected. 512 КиБ — за глаза для иконок и
     * геральдики, а взрывной памяти не даёт: растер всё равно ограничен стороной. */
    if (size > 512 * 1024 || memchr(data, 0, size))
        return IMAGE_REJECTED;
    char *xml = malloc(size + 1);
    if (!xml)
        return IMAGE_REJECTED;
    memcpy(xml, data, size);
    xml[size] = 0;
    plutosvg_document_t *document =
        plutosvg_document_load_from_data(xml, (int)size, -1.f, -1.f, NULL, NULL);
    if (!document) {
        free(xml);
        return IMAGE_REJECTED;
    }
    float source_w = plutosvg_document_get_width(document);
    float source_h = plutosvg_document_get_height(document);
    unsigned width = 0, height = 0;
    uint32_t *pixels = NULL;
    if (isfinite(source_w) && isfinite(source_h) && source_w >= 1 && source_h >= 1 &&
        source_w <= 8192 && source_h <= 8192) {
        float longest = fmaxf(source_w, source_h);
        /* Растр считаем сразу под конечный размер: при increase zoom картинка
         * тянется по экрану, и вектор надо растеризовать крупнее, а не апскейлить. */
        float max_side = (page ? 640.0f : 1024.0f) * g_svg_render_scale;
        float scale = fminf(1.0f, max_side / longest);
        width = (unsigned)ceilf(source_w * scale);
        height = (unsigned)ceilf(source_h * scale);
        if (width && height && (size_t)width * height <= 4 * 1024 * 1024) {
            plutovg_surface_t *surface = plutosvg_document_render_to_surface(
                document, NULL, (int)width, (int)height, NULL, NULL, NULL);
            if (surface) {
                const unsigned char *src = plutovg_surface_get_data(surface);
                int stride = plutovg_surface_get_stride(surface);
                pixels = image_alloc((size_t)width * height * 4);
                if (pixels && src) {
                    for (unsigned y = 0; y < height; ++y)
                        memcpy((unsigned char *)pixels + (size_t)y * width * 4,
                               src + (size_t)y * stride, (size_t)width * 4);
                } else {
                    free(pixels);
                    pixels = NULL;
                }
                plutovg_surface_destroy(surface);
            }
        }
    }
    if (pixels) {
        /* PlutoVG writes native-endian, premultiplied 0xAARRGGBB. */
        for (size_t i = 0, count = (size_t)width * height; i < count; ++i) {
            uint32_t color = pixels[i];
            unsigned alpha = color >> 24;
            if (!alpha || alpha == 255)
                continue;
            uint32_t straight = color & 0xFF000000u;
            for (unsigned shift = 0; shift < 24; shift += 8) {
                unsigned value = ((color >> shift) & 255) * 255 / alpha;
                straight |= (value > 255 ? 255 : value) << shift;
            }
            pixels[i] = straight;
        }
        if (!page)
            resample_argb32(pixels, width, height, pixels, width, height, false);
        browser_image_release(image);
        *image = (struct browser_image){.pixels = pixels, .width = width, .height = height,
                                       .source_width = (unsigned)ceilf(source_w),
                                       .source_height = (unsigned)ceilf(source_h)};
        browser_image_new_generation(image);
    }
    plutosvg_document_destroy(document);
    free(xml);
    return pixels ? IMAGE_READY : IMAGE_REJECTED;
}

#ifdef XB360_JPEG_TURBO
struct jpeg_failure {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
};

static void jpeg_fail(j_common_ptr info)
{
    struct jpeg_failure *failure = (struct jpeg_failure *)info->err;
    longjmp(failure->jump, 1);
}

static void jpeg_silent(j_common_ptr info) { (void)info; }

/* Decode JPEG/Progressive JPEG and let libjpeg downscale by 1/2, 1/4 or 1/8
 * before the pixels reach RAM. */
static enum image_result decode_jpeg(const char *data, size_t size,
                                     struct browser_image *image, bool page)
{
    (void)page;
    struct jpeg_decompress_struct info;
    struct jpeg_failure failure;
    memset(&info, 0, sizeof(info));
    info.err = jpeg_std_error(&failure.pub);
    failure.pub.error_exit = jpeg_fail;
    failure.pub.output_message = jpeg_silent;
    jpeg_create_decompress(&info);
    if (setjmp(failure.jump)) {
        jpeg_destroy_decompress(&info);
        return IMAGE_REJECTED;
    }
    jpeg_mem_src(&info, (const unsigned char *)data, (unsigned long)size);
    if (jpeg_read_header(&info, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&info);
        return IMAGE_REJECTED;
    }
    unsigned source_width = info.image_width, source_height = info.image_height;
    if (!source_width || !source_height || source_width > IMAGE_SOURCE_SIDE ||
        source_height > IMAGE_SOURCE_SIDE ||
        (uint64_t)source_width * source_height > IMAGE_SOURCE_PIXELS) {
        jpeg_destroy_decompress(&info);
        return IMAGE_REJECTED;
    }
    unsigned denom = 1;
    while (denom < 8) {
        unsigned width = (source_width + denom - 1) / denom;
        unsigned height = (source_height + denom - 1) / denom;
        if (width <= IMAGE_TEXTURE_SIDE && height <= IMAGE_TEXTURE_SIDE &&
            width * height <= IMAGE_TEXTURE_PIXELS)
            break;
        denom *= 2;
    }
    info.scale_num = 1;
    info.scale_denom = denom;
    info.out_color_space = JCS_RGB;
    jpeg_start_decompress(&info);
    unsigned width = info.output_width, height = info.output_height;
    if (!width || !height || !width || width > IMAGE_TEXTURE_SIDE || height > IMAGE_TEXTURE_SIDE) {
        jpeg_destroy_decompress(&info);
        return IMAGE_REJECTED;
    }
    size_t row_bytes = (size_t)width * 3;
    unsigned char *rgb = image_alloc(row_bytes * height);
    if (!rgb) {
        jpeg_destroy_decompress(&info);
        return IMAGE_REJECTED;
    }
    while (info.output_scanline < height) {
        JSAMPROW row = rgb + (size_t)info.output_scanline * row_bytes;
        if (jpeg_read_scanlines(&info, &row, 1) != 1) {
            free(rgb);
            jpeg_destroy_decompress(&info);
            return IMAGE_REJECTED;
        }
    }
    jpeg_finish_decompress(&info);
    jpeg_destroy_decompress(&info);

    uint32_t *pixels = image_alloc((size_t)width * height * sizeof(uint32_t));
    if (!pixels) {
        free(rgb);
        return IMAGE_REJECTED;
    }
    size_t count = (size_t)width * height;
    for (size_t i = 0; i < count; ++i)
        pixels[i] = 0xff000000u | (unsigned)rgb[i * 3] << 16 |
                    (unsigned)rgb[i * 3 + 1] << 8 | (unsigned)rgb[i * 3 + 2];
    free(rgb);
    browser_image_release(image);
    *image = (struct browser_image){.pixels = pixels, .width = width, .height = height,
                                   .source_width = source_width, .source_height = source_height};
    browser_image_new_generation(image);
    return IMAGE_READY;
}
#endif

static enum image_result decode_image(const char *data, size_t size, struct browser_image *image, bool page)
{
    if (size >= 5 && is_svg(data, size))
        return decode_svg(data, size, image, page);
#ifdef XB360_WEBP
    if (size >= 12 && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WEBP", 4)) {
        enum image_result status = decode_webp(data, size, image, page);
        if (status == IMAGE_READY)
            browser_image_new_generation(image);
        return status;
    }
#endif
#ifdef XB360_JPEG_TURBO
    if (size >= 3 && (unsigned char)data[0] == 255 && (unsigned char)data[1] == 216 &&
        (unsigned char)data[2] == 255)
        return decode_jpeg(data, size, image, page);
#endif
    static const unsigned char png[] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
    static const unsigned char jpeg[] = {255, 216, 255};
    bool gif = size >= 6 && (!memcmp(data, "GIF87a", 6) || !memcmp(data, "GIF89a", 6));
#ifdef XB360_NETSURF_IMAGES
    if (size >= 14 && data[0] == 'B' && data[1] == 'M')
        return decode_bmp(data, size, image, page);
#endif
    if ((size < sizeof(png) || memcmp(data, png, sizeof(png))) &&
        (size < sizeof(jpeg) || memcmp(data, jpeg, sizeof(jpeg))) &&
        !gif)
        return IMAGE_OTHER;

    int width, height, channels;
    if (size > INT_MAX || !stbi_info_from_memory((const unsigned char *)data, (int)size,
                                                 &width, &height, &channels) ||
        width <= 0 || height <= 0 || width > IMAGE_SOURCE_SIDE || height > IMAGE_SOURCE_SIDE ||
        (unsigned)width * (unsigned)height > IMAGE_SOURCE_PIXELS)
        return IMAGE_REJECTED;
    if (gif && !page) {
#ifdef XB360_NETSURF_IMAGES
        unsigned allowed = GIF_DECODE_LIMIT / ((size_t)width * height * 4);
        if (allowed > GIF_FRAME_LIMIT)
            allowed = GIF_FRAME_LIMIT;
        if (decode_animated_gif_netsurf((const unsigned char *)data, size, allowed, image)) {
            browser_image_new_generation(image);
            return IMAGE_READY;
        }
#endif
        if (decode_animated_gif((const unsigned char *)data, size, width, height, image)) {
            browser_image_new_generation(image);
            return IMAGE_READY;
        }
    }
    unsigned char *rgba = stbi_load_from_memory((const unsigned char *)data, (int)size,
                                                &width, &height, &channels, 4);
    if (!rgba)
        return IMAGE_REJECTED;

    unsigned out_width = (unsigned)width, out_height = (unsigned)height;
    while (out_width > IMAGE_TEXTURE_SIDE || out_height > IMAGE_TEXTURE_SIDE ||
           out_width * out_height > IMAGE_TEXTURE_PIXELS) {
        out_width = (out_width + 1) / 2;
        out_height = (out_height + 1) / 2;
    }
    uint32_t *pixels = (uint32_t *)rgba;
    bool smaller = out_width != (unsigned)width || out_height != (unsigned)height;
    if (smaller) {
        pixels = malloc((size_t)out_width * out_height * sizeof(*pixels));
        if (!pixels) {
            stbi_image_free(rgba);
            return IMAGE_REJECTED;
        }
    }
    resample_argb(rgba, (unsigned)width, (unsigned)height, pixels, out_width, out_height, page);
    if (smaller)
        stbi_image_free(rgba);
    browser_image_release(image);
    *image = (struct browser_image){
        .pixels = pixels, .width = out_width, .height = out_height,
        .source_width = (unsigned)width, .source_height = (unsigned)height,
    };
    browser_image_new_generation(image);
    return IMAGE_READY;
}


enum image_result browser_image_decode(const char *data, size_t size, struct browser_image *image)
{
    return decode_image(data, size, image, false);
}

enum image_result browser_image_decode_page(const char *data, size_t size, struct browser_image *image)
{
    return decode_image(data, size, image, true);
}
