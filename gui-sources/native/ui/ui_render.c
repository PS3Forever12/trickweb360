/* SPDX-License-Identifier: GPL-2.0-only */
#include "ui.h"
#include "../image_view.h"
#include "xsdk/text.h"
#include <stdio.h>
#include <stdlib.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

static struct browser_image surface;
static unsigned char *font_data;
static stbtt_fontinfo font;
static float scale;

bool ui_surface_open(void)
{
    if (surface.pixels)
        return font_data != NULL;
    surface.pixels = calloc(UI_WIDTH * UI_HEIGHT, sizeof(*surface.pixels));
    if (!surface.pixels)
        return false;
    surface.width = UI_WIDTH;
    surface.height = UI_HEIGHT;
    browser_image_new_generation(&surface);
    FILE *file = fopen("game:/reader.ttf", "rb");
    if (!file)
        return false;
    if (fseek(file, 0, SEEK_END) == 0) {
        long size = ftell(file);
        if (size >= 32 && size <= 1024 * 1024 && fseek(file, 0, SEEK_SET) == 0) {
            font_data = malloc((size_t)size);
            if (font_data && (fread(font_data, 1, (size_t)size, file) != (size_t)size ||
                              !stbtt_InitFont(&font, font_data, 0))) {
                free(font_data);
                font_data = NULL;
            }
        }
    }
    fclose(file);
    if (font_data)
        scale = stbtt_ScaleForPixelHeight(&font, 23);
    return font_data != NULL;
}

static unsigned glyph(const char **text, int *length)
{
    unsigned c = (unsigned char)**text;
    ++*text;
    --*length;
    if ((c & 0xE0) == 0xC0 && *length > 0) {
        c = ((c & 31) << 6) | ((unsigned char)**text & 63);
        ++*text;
        --*length;
    }
    return c;
}

float ui_text_width(const char *text, int length)
{
    float width = 0;
    while (length > 0) {
        int advance;
        stbtt_GetCodepointHMetrics(&font, glyph(&text, &length), &advance, NULL);
        width += advance * scale;
    }
    return width;
}

void ui_fill(int x, int y, int w, int h, uint32_t color)
{
    for (int row = y < 0 ? 0 : y; row < y + h && row < UI_HEIGHT; ++row)
        for (int col = x < 0 ? 0 : x; col < x + w && col < UI_WIDTH; ++col)
            surface.pixels[row * UI_WIDTH + col] = color;
}

void ui_text(int x, int y, const char *text, int length, uint32_t color)
{
    float pen = x;
    while (length > 0) {
        unsigned c = glyph(&text, &length);
        int advance, w, h, dx, dy;
        stbtt_GetCodepointHMetrics(&font, c, &advance, NULL);
        unsigned char *bitmap = stbtt_GetCodepointBitmap(&font, scale, scale, c, &w, &h, &dx, &dy);
        for (int row = 0; bitmap && row < h; ++row)
            for (int col = 0; col < w; ++col) {
                int px = (int)pen + dx + col, py = y + 22 + dy + row;
                if ((unsigned)px >= UI_WIDTH || (unsigned)py >= UI_HEIGHT)
                    continue;
                unsigned alpha = bitmap[row * w + col];
                uint32_t *dst = &surface.pixels[py * UI_WIDTH + px];
                uint32_t rgb = 0;
                for (unsigned shift = 0; shift < 24; shift += 8)
                    rgb |= ((((color >> shift) & 255) * alpha +
                              ((*dst >> shift) & 255) * (255 - alpha)) / 255) << shift;
                *dst = 0xFF000000u | rgb;
            }
        stbtt_FreeBitmap(bitmap, NULL);
        pen += advance * scale;
    }
}

void ui_surface_present(unsigned width, unsigned height, bool changed)
{
    if (changed)
        ++surface.revision;
    struct media_rect rect = {(width - UI_WIDTH) / 2, (height - UI_HEIGHT) / 2, UI_WIDTH, UI_HEIGHT};
    browser_image_draw_rect(&surface, width, height, rect);
}

void ui_close(void)
{
    browser_image_release(&surface);
    free(font_data);
    font_data = NULL;
}
