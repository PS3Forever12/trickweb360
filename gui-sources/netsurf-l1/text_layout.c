// SPDX-License-Identifier: GPL-2.0-only
#include "p7_trace.h"
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#undef STB_TRUETYPE_IMPLEMENTATION
#include "text_metrics_hb.h"
#include "netsurf/plot_style.h"
#include "text_layout.h"
#include "css/utils.h"

enum { FONT_REGULAR, FONT_BOLD, FONT_MONO, FONT_COUNT };
static struct font {
    unsigned char *data;
    stbtt_fontinfo stb;
    hb_font_t *hb;
} fonts[FONT_COUNT];

static bool load_font(struct font *font, const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    bool ok = false;
    if (fseek(file, 0, SEEK_END) == 0) {
        const long length = ftell(file);
        if (length > 32 && length <= 16 * 1024 * 1024 && fseek(file, 0, SEEK_SET) == 0) {
            font->data = malloc((size_t)length);
            if (font->data && fread(font->data, 1, (size_t)length, file) == (size_t)length) {
                const int offset = stbtt_GetFontOffsetForIndex(font->data, 0);
                if (offset >= 0 && stbtt_InitFont(&font->stb, font->data, offset)) {
                    font->hb = browser_metrics_font(font->data, (unsigned)length);
                    ok = hb_face_get_upem(hb_font_get_face(font->hb)) != 0;
                }
            }
        }
    }
    fclose(file);
    if (!ok) {
        if (font->hb)
            hb_font_destroy(font->hb);
        free(font->data);
        memset(font, 0, sizeof(*font));
    }
    return ok;
}

nserror browser_netsurf_text_init(void)
{
    nscss_screen_dpi = INTTOFIX(96);
    static const char *const paths[] = { "reader.ttf", "web-bold.ttf", "web-mono.ttf" };
    for (unsigned i = 0; i < FONT_COUNT; ++i) {
#ifdef L1_XENON
        char path[40];
        snprintf(path, sizeof(path), "game:/%s", paths[i]);
        if (load_font(&fonts[i], path))
            continue;
#endif
        if (!load_font(&fonts[i], paths[i]) && i != FONT_BOLD) {
            browser_netsurf_text_destroy();
            return NSERROR_NOT_FOUND;
        }
    }
    return NSERROR_OK;
}

void browser_netsurf_text_destroy(void)
{
    for (unsigned i = 0; i < FONT_COUNT; ++i) {
        if (fonts[i].hb)
            hb_font_destroy(fonts[i].hb);
        free(fonts[i].data);
        memset(&fonts[i], 0, sizeof(fonts[i]));
    }
}

struct run {
    hb_buffer_t *buffer;
    const hb_glyph_info_t *info;
    const hb_glyph_position_t *glyphs;
    unsigned count;
    float scale;
    bool rtl;
    const struct font *font;
};

static nserror shape(const struct plot_font_style *style, const char *text,
                     size_t length, struct run *run)
{
    if (length > INT_MAX)
        return NSERROR_BAD_PARAMETER;
    const unsigned idx = style->family == PLOT_FONT_FAMILY_MONOSPACE ? FONT_MONO :
        style->weight >= 600 && fonts[FONT_BOLD].hb ? FONT_BOLD : FONT_REGULAR;
    const struct font *font = &fonts[idx];
    if (!font->hb)
        return NSERROR_INIT_FAILED;
    run->font = font;
    run->buffer = hb_buffer_create();
    browser_metrics_shape(font->hb, run->buffer, text, (int)length);
    if (!hb_buffer_allocation_successful(run->buffer)) {
        hb_buffer_destroy(run->buffer);
        return NSERROR_NOMEM;
    }
    run->info = hb_buffer_get_glyph_infos(run->buffer, &run->count);
    run->glyphs = hb_buffer_get_glyph_positions(run->buffer, NULL);
    run->rtl = HB_DIRECTION_IS_BACKWARD(hb_buffer_get_direction(run->buffer));
    run->scale = browser_metrics_em_scale(&font->stb, plot_style_fixed_to_float(style->size) * FIXTOFLT(nscss_screen_dpi) / 72.0f);
    return NSERROR_OK;
}

static int pixels(const struct run *run, int64_t units)
{
    const double scaled = (double)units * run->scale;
    if (scaled >= INT_MAX)
        return INT_MAX;
    if (scaled <= INT_MIN + 1.0)
        return INT_MIN + 1;
    return (int)lround(scaled);
}

static nserror text_width(const struct plot_font_style *style, const char *text,
                          size_t length, int *width)
{
    *width = 0;
    if (!length)
        return NSERROR_OK;
    struct run run;
    const nserror error = shape(style, text, length, &run);
    if (error != NSERROR_OK)
        return error;
    int64_t units = 0;
    for (unsigned i = 0; i < run.count; ++i)
        units += run.glyphs[i].x_advance;
    *width = pixels(&run, units);
    hb_buffer_destroy(run.buffer);
    return NSERROR_OK;
}

nserror browser_netsurf_text_bounds(const struct plot_font_style *style, const char *text,
    size_t length, struct rect *bounds)
{
    *bounds = (struct rect){0};
    if (!length)
        return NSERROR_OK;
    struct run run;
    const nserror error = shape(style, text, length, &run);
    if (error != NSERROR_OK)
        return error;

    int64_t pen = 0, left = 0, right = 0, top = 0, bottom = 0;
    for (unsigned i = 0; i < run.count; ++i) {
        const hb_glyph_position_t *glyph = &run.glyphs[i];
        hb_glyph_extents_t extents;
        if (hb_font_get_glyph_extents(run.font->hb, run.info[i].codepoint, &extents)) {
            const int64_t x = pen + glyph->x_offset + extents.x_bearing;
            const int64_t y = -(int64_t)glyph->y_offset - extents.y_bearing;
            if (x < left)
                left = x;
            if (x + extents.width > right)
                right = x + extents.width;
            if (y < top)
                top = y;
            if (y - extents.height > bottom)
                bottom = y - extents.height;
        }
        pen += glyph->x_advance;
    }
    if (pen > right)
        right = pen;
    *bounds = (struct rect){ pixels(&run, left) - 1, pixels(&run, top) - 1,
                             pixels(&run, right), pixels(&run, bottom) };
    if (bounds->x1 < INT_MAX)
        ++bounds->x1;
    if (bounds->y1 < INT_MAX)
        ++bounds->y1;
    hb_buffer_destroy(run.buffer);
    return NSERROR_OK;
}

/* HarfBuzz cluster indices are UTF-8 byte offsets. Walk logical order
 * so the next distinct cluster gives the end of the current one. */
static size_t advance_cluster(const struct run *run, unsigned *i, int64_t *units,
                              size_t length)
{
    unsigned index = run->rtl ? run->count - 1 - *i : *i;
    const unsigned cluster = run->info[index].cluster;
    do {
        *units += run->glyphs[index].x_advance;
        ++*i;
        if (*i == run->count)
            return length;
        index = run->rtl ? run->count - 1 - *i : *i;
    } while (run->info[index].cluster == cluster);
    return run->info[index].cluster;
}

static nserror position(const struct plot_font_style *style, const char *text,
                        size_t length, int x, size_t *offset, int *actual)
{
    *offset = 0;
    *actual = 0;
    if (!length)
        return NSERROR_OK;
    struct run run;
    const nserror error = shape(style, text, length, &run);
    if (error != NSERROR_OK)
        return error;
    int64_t units = 0, total = 0;
    if (run.rtl) {
        for (unsigned i = 0; i < run.count; ++i)
            total += run.glyphs[i].x_advance;
        *actual = pixels(&run, total);
    }
    for (unsigned i = 0; i < run.count;) {
        const size_t next = advance_cluster(&run, &i, &units, length);
        const int boundary = pixels(&run, run.rtl ? total - units : units);
        if (llabs((long long)x - boundary) < llabs((long long)x - *actual)) {
            *offset = next;
            *actual = boundary;
        }
    }
    hb_buffer_destroy(run.buffer);
    return NSERROR_OK;
}

static nserror split(const struct plot_font_style *style, const char *text,
                     size_t length, int x, size_t *offset, int *actual)
{
    *offset = 0;
    *actual = 0;
    if (!length)
        return NSERROR_OK;
    struct run run;
    const nserror error = shape(style, text, length, &run);
    if (error != NSERROR_OK)
        return error;

    int64_t units = 0;
    size_t first = length, last_fit = 0;
    for (unsigned i = 0; i < run.count;) {
        const size_t next = advance_cluster(&run, &i, &units, length);
        /* A boundary must be both a cluster edge and a wrap opportunity.
         * In particular, U+00A0 and U+2011 do not allow a break. */
        const bool separator = text[next - 1] == ' ' || text[next - 1] == '-' ||
            (next >= 3 && memcmp(text + next - 3, "\xe2\x80\x90", 3) == 0);
        if (first == length && separator)
            first = next;
        if ((separator || next == length) && pixels(&run, units) <= x)
            last_fit = next;
    }
    hb_buffer_destroy(run.buffer);
    /* NetSurf uses the first overwide segment to move below a float, move
     * to the next line, or force the intact word onto an empty line. */
    *offset = last_fit ? last_fit : first;
    return text_width(style, text, *offset, actual);
}

struct gui_layout_table browser_netsurf_text_layout = {
    .width = text_width, .position = position, .split = split,
};

/* The raster increments its floating pen once per glyph, then rounds the
 * physical position. Check that against rounding the summed font units. */
static bool raster_width_matches(const struct plot_font_style *style, const char *text,
                                 size_t length, int width)
{
    if (!length)
        return width == 0;
    struct run run;
    if (shape(style, text, length, &run) != NSERROR_OK)
        return false;
    float pen = 0.0f;
    for (unsigned i = 0; i < run.count; ++i)
        pen += run.glyphs[i].x_advance * run.scale;
    hb_buffer_destroy(run.buffer);
    return llabs(lroundf(pen) - (long long)width) <= 1;
}

int browser_netsurf_text_test(int *width, size_t *break_at)
{
    static const char *const cases[] = { "AV office Latin", "Привет мир", "mono width", "e\xcc\x81 x", "" };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        const char *text = cases[i];
        const size_t length = strlen(text);
        const struct plot_font_style style = {
            .size = (i == 3 ? 18 : 12) * PLOT_STYLE_SCALE,
            .family = i == 2 ? PLOT_FONT_FAMILY_MONOSPACE : PLOT_FONT_FAMILY_SANS_SERIF,
            .weight = 400,
        };
        int actual;
        size_t offset;
        if (text_width(&style, text, length, width) != NSERROR_OK ||
            !raster_width_matches(&style, text, length, *width) ||
            position(&style, text, length, *width, &offset, &actual) != NSERROR_OK ||
            offset != length || actual != *width ||
            split(&style, text, length, *width / 2, break_at, &actual) != NSERROR_OK)
            return 1;
        if (i == 3 && *break_at < 3)
            return 1;
        if (i == 4 && (*width != 0 || *break_at != 0))
            return 1;
        if (i == 0 && *break_at != 3)
            return 1;
    }
    const struct plot_font_style style = { .size = 18 * PLOT_STYLE_SCALE, .weight = 400 };
    const char sample[] = "Latin Кириллица";
    int actual;
    return text_width(&style, sample, sizeof(sample) - 1, width) != NSERROR_OK ||
        !raster_width_matches(&style, sample, sizeof(sample) - 1, *width) ||
        split(&style, sample, sizeof(sample) - 1, *width / 2, break_at, &actual) != NSERROR_OK;
}

#ifdef NETSURF_CPU_FRAME
#include "cpu_frame.h"

enum { GLYPH_BUCKETS = 4096 };

struct glyph_mask {
    const struct font *face;
    float scale, shift_x, shift_y;
    unsigned glyph;
    unsigned char *pixels;
    int w, h, ox, oy;
    struct glyph_mask *next;
};

static struct glyph_mask *glyph_cache[GLYPH_BUCKETS];
static size_t glyph_cache_bytes;

void netsurf_cpu_glyph_cache_clear(void)
{
    if (glyph_cache_bytes)
        p7_trace("trace: cache-free bytes=%zu", glyph_cache_bytes);
    for (unsigned i = 0; i < GLYPH_BUCKETS; ++i) {
        while (glyph_cache[i]) {
            struct glyph_mask *mask = glyph_cache[i];
            glyph_cache[i] = mask->next;
            stbtt_FreeBitmap(mask->pixels, mask->face->stb.userdata);
            free(mask);
        }
    }
    glyph_cache_bytes = 0;
}

static struct glyph_mask glyph_mask_get(const struct run *run, unsigned glyph, bool *cached)
{
    /* The existing raster snaps origins to integer pixels before drawing.
     * Its stb mask phase is (0,0), including for fractional HarfBuzz offsets. */
    const float shift_x = 0.0f, shift_y = 0.0f;
    uint32_t scale_bits;
    memcpy(&scale_bits, &run->scale, sizeof(scale_bits));
    const unsigned bucket = ((glyph * UINT32_C(2654435761)) ^ (scale_bits >> 11) ^
                              (unsigned)(run->font - fonts)) % GLYPH_BUCKETS;
    for (const struct glyph_mask *mask = p7_mask_cache ? glyph_cache[bucket] : NULL; mask; mask = mask->next) {
        if (mask->face == run->font && mask->scale == run->scale && mask->glyph == glyph &&
            mask->shift_x == shift_x && mask->shift_y == shift_y) {
            *cached = true;
            if (mask->pixels)
                netsurf_raster_mask(true);
            return *mask;
        }
    }

    *cached = false;
    struct glyph_mask mask = {
        .face = run->font, .scale = run->scale, .shift_x = shift_x,
        .shift_y = shift_y, .glyph = glyph,
    };
    mask.pixels = stbtt_GetGlyphBitmapSubpixel(&run->font->stb, run->scale, run->scale,
        shift_x, shift_y, (int)glyph, &mask.w, &mask.h, &mask.ox, &mask.oy);
    if (mask.pixels)
        netsurf_raster_mask(false);
    else if (mask.w && mask.h) {
        p7_trace("oom: glyph-mask w=%d h=%d", mask.w, mask.h);
        return mask;
    }
    if (!p7_mask_cache || p7_mask_cache_limit <= sizeof(glyph_cache))
        return mask;

    const size_t bytes = sizeof(mask) + (size_t)mask.w * mask.h;
    const size_t budget = p7_mask_cache_limit - sizeof(glyph_cache);
    if (bytes > budget)
        return mask;
    /* The previous mask has already been composited before the next lookup. */
    if (glyph_cache_bytes > budget - bytes) {
        p7_trace("trace: cache-clear bytes=%zu", glyph_cache_bytes);
        netsurf_cpu_glyph_cache_clear();
    }
    p7_trace("trace: cache-alloc size=%zu", bytes);
    struct glyph_mask *entry = malloc(sizeof(*entry));
    if (entry) {
        *entry = mask;
        entry->next = glyph_cache[bucket];
        glyph_cache[bucket] = entry;
        glyph_cache_bytes += bytes;
        *cached = true;
    } else {
        p7_trace("oom: glyph-cache-entry size=%zu", sizeof(*entry));
    }
    return mask;
}

static uint32_t glyph_blend(uint32_t dst, colour source, unsigned mask)
{
    const unsigned alpha = (mask * (255 - (source >> 24)) + 127) / 255;
    const unsigned inverse = 255 - alpha;
    const unsigned r = ((source & 255) * alpha + ((dst >> 16) & 255) * inverse + 127) / 255;
    const unsigned g = (((source >> 8) & 255) * alpha + ((dst >> 8) & 255) * inverse + 127) / 255;
    const unsigned b = (((source >> 16) & 255) * alpha + (dst & 255) * inverse + 127) / 255;
    const unsigned a = alpha + ((dst >> 24) * inverse + 127) / 255;
    return a << 24 | r << 16 | g << 8 | b;
}

void netsurf_cpu_glyphs(plutovg_surface_t *surface, struct rect clip, const plot_font_style_t *font,
                       int x, int y, const char *bytes, size_t length)
{
    if (!length || clip.x0 >= clip.x1 || clip.y0 >= clip.y1)
        return;
    struct run run;
    if (shape(font, bytes, length, &run) != NSERROR_OK)
        return;
    const float px = plot_style_fixed_to_float(font->size) * FIXTOFLT(nscss_screen_dpi) / 72.0f;
    if (px > 0 && px <= 512) {
        netsurf_raster_phase(RASTER_LOCK);
        const int stride = plutovg_surface_get_stride(surface);
        uint8_t *base = plutovg_surface_get_data(surface);
        netsurf_raster_phase(RASTER_OTHER);
        float pen = x;
        for (unsigned i = 0; i < run.count; ++i) {
            const hb_glyph_position_t *glyph = &run.glyphs[i];
            const int dx = (int)lroundf(pen + glyph->x_offset * run.scale);
            const int dy = y - (int)lroundf(glyph->y_offset * run.scale);
            pen += glyph->x_advance * run.scale;
            bool cached;
            const struct glyph_mask glyph_mask = glyph_mask_get(&run, run.info[i].codepoint, &cached);
            const unsigned char *mask = glyph_mask.pixels;
            if (!mask)
                continue;
            const int w = glyph_mask.w, h = glyph_mask.h;
            const int left = dx + glyph_mask.ox, top = dy + glyph_mask.oy;
            netsurf_raster_phase(RASTER_FILL);
            unsigned written = 0;
            for (int by = 0; by < h; ++by) {
                const int yy = top + by;
                if (yy < clip.y0 || yy >= clip.y1)
                    continue;
                uint32_t *dst = (void *)(base + (size_t)yy * stride);
                const int begin = left < clip.x0 ? clip.x0 - left : 0;
                const int end = left + w > clip.x1 ? clip.x1 - left : w;
                if (end > begin)
                    written += end - begin;
                for (int bx = begin; bx < end; ++bx)
                    dst[left + bx] = glyph_blend(dst[left + bx], font->foreground, mask[by*w+bx]);
            }
            netsurf_raster_pixels(written);
            netsurf_raster_phase(RASTER_OTHER);
            if (!cached)
                stbtt_FreeBitmap((unsigned char *)mask, run.font->stb.userdata);
        }
    }
    hb_buffer_destroy(run.buffer);
}
#endif
