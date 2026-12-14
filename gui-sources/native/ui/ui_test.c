/* SPDX-License-Identifier: GPL-2.0-only */
#include "ui_test.h"
#include "../media_fit.h"
#include "xsdk/gpu.h"
#include "xsdk/log.h"
#include "xsdk/text.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"
#include "texture_shaders.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#define NK_INCLUDE_DEFAULT_ALLOCATOR
#include "nuklear.h"

/* Stage 1 overlay. Own ARGB surface + own texture quad, so it never touches
 * the image/video view used by the page renderer. Nuklear draws in surface
 * space, so the window starts at (0,0); the quad is placed at TEST_X/TEST_Y.
 * Colors use A8R8G8B8, the same packing as browser_image_draw_rect. */
enum { TEST_W = 400, TEST_H = 300, TEST_X = 100, TEST_Y = 100 };

static uint32_t *pixels;
static struct {
    XsdkTexture texture;
    XsdkShader vertex, pixel;
    XsdkSamplerState sampler;
    volatile uint32_t *vertices;
    uint32_t fence;
    bool used;
} view;

static unsigned char *font_data;
static stbtt_fontinfo font;
static float font_scale;
static int font_ascent;
static bool font_tried;
static struct nk_context ctx;
static struct nk_user_font test_font;
static bool started;
static int mouse_x = TEST_X + TEST_W / 2;
static int mouse_y = TEST_Y + TEST_H / 2;
static bool mouse_down;
static bool color_logged;
static bool failure_logged;
static unsigned clicks;

static unsigned next_glyph(const char **text, int *length)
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

static uint32_t argb(struct nk_color color)
{
    return 0xFF000000u | (uint32_t)color.r << 16 | (uint32_t)color.g << 8 | color.b;
}

static float measure(nk_handle handle, float height, const char *text, int length)
{
    (void)handle;
    (void)height;
    if (!font_data)
        return (float)length * 8.0f;
    float width = 0;
    while (length > 0) {
        int advance;
        stbtt_GetCodepointHMetrics(&font, next_glyph(&text, &length), &advance, NULL);
        width += advance * font_scale;
    }
    return width;
}

static void fill_rect(int x, int y, int w, int h, uint32_t color)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > TEST_W ? TEST_W : x + w;
    int y1 = y + h > TEST_H ? TEST_H : y + h;
    for (int row = y0; row < y1; ++row)
        for (int col = x0; col < x1; ++col)
            pixels[row * TEST_W + col] = color;
}

static void draw_text(int x, int y, const char *text, int length, uint32_t color)
{
    if (!font_data)
        return;
    float pen = (float)x;
    while (length > 0) {
        unsigned c = next_glyph(&text, &length);
        int advance, w, h, dx, dy;
        stbtt_GetCodepointHMetrics(&font, c, &advance, NULL);
        unsigned char *bitmap = stbtt_GetCodepointBitmap(&font, font_scale, font_scale, c, &w, &h, &dx, &dy);
        for (int row = 0; bitmap && row < h; ++row)
            for (int col = 0; col < w; ++col) {
                int px = (int)pen + dx + col, py = y + font_ascent + dy + row;
                if ((unsigned)px >= TEST_W || (unsigned)py >= TEST_H)
                    continue;
                unsigned alpha = bitmap[row * w + col];
                uint32_t *dst = &pixels[py * TEST_W + px];
                uint32_t rgb = 0;
                for (unsigned shift = 0; shift < 24; shift += 8)
                    rgb |= ((((color >> shift) & 255) * alpha +
                             ((*dst >> shift) & 255) * (255 - alpha)) / 255) << shift;
                *dst = 0xFF000000u | rgb;
            }
        stbtt_FreeBitmap(bitmap, NULL);
        pen += advance * font_scale;
    }
}

static void draw_line(int x0, int y0, int x1, int y1, uint32_t color)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        if ((unsigned)x0 < TEST_W && (unsigned)y0 < TEST_H)
            pixels[y0 * TEST_W + x0] = color;
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

static void load_font(void)
{
    if (font_tried)
        return;
    font_tried = true;
    FILE *file = fopen("game:/reader.ttf", "rb");
    if (!file) {
        xsdk_log_write("ui_test: font=missing (reader.ttf not found), text disabled");
        return;
    }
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
    if (font_data) {
        font_scale = stbtt_ScaleForPixelHeight(&font, 18);
        int descent, line_gap;
        stbtt_GetFontVMetrics(&font, &font_ascent, &descent, &line_gap);
        font_ascent = (int)(font_ascent * font_scale);
    }
}

static void view_clear(void)
{
    if (view.vertices)
        xsdk_gpu_free(view.vertices);
    if (view.texture.texels)
        xsdk_texture_free(&view.texture);
    if (view.pixel.microcode)
        xsdk_shader_free(&view.pixel);
    if (view.vertex.microcode)
        xsdk_shader_free(&view.vertex);
    memset(&view, 0, sizeof(view));
}

static bool view_prepare(void)
{
    if (view.used)
        return xsdk_gpu_fence_done(view.fence);
    view_clear();
    static const XsdkVertexElement layout[] = {
        { .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 0 },
        { .usage = XSDK_USAGE_TEXCOORD, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 16 }
    };
    if (!NT_SUCCESS(xsdk_shader_load(&view.vertex, texture_vertex_shader, sizeof texture_vertex_shader)) ||
        !NT_SUCCESS(xsdk_shader_load(&view.pixel, texture_pixel_shader, sizeof texture_pixel_shader)) ||
        !NT_SUCCESS(xsdk_shader_set_vertex_layout(&view.vertex, layout, 2, (const uint32_t[]){24})) ||
        !NT_SUCCESS(xsdk_texture_create(&view.texture, XSDK_FORMAT_A8R8G8B8,
                                        TEST_W, TEST_H, 1, true))) {
        view_clear();
        return false;
    }
    view.vertices = xsdk_gpu_alloc(6 * 24);
    if (!view.vertices) {
        view_clear();
        return false;
    }
    xsdk_texture_sampler_state(&view.sampler, &(const XsdkSampler){
        .mag_filter = XSDK_FILTER_LINEAR, .min_filter = XSDK_FILTER_LINEAR,
        .address_u = XSDK_ADDRESS_CLAMP, .address_v = XSDK_ADDRESS_CLAMP
    });
    view.used = true;
    return true;
}

static void view_draw(unsigned width, unsigned height, struct media_rect rect)
{
    float x = (float)rect.x - 0.5f, y = (float)rect.y - 0.5f;
    float left = 2.0f * x / width - 1.0f, right = 2.0f * (x + rect.width) / width - 1.0f;
    float upper = 1.0f - 2.0f * y / height, lower = 1.0f - 2.0f * (y + rect.height) / height;
    const float quad[6][6] = {
        {left, upper, 0, 1, 0, 0}, {right, upper, 0, 1, 1, 0}, {left, lower, 0, 1, 0, 1},
        {left, lower, 0, 1, 0, 1}, {right, upper, 0, 1, 1, 0}, {right, lower, 0, 1, 1, 1}
    };
    uint32_t words[sizeof(quad) / sizeof(uint32_t)];
    memcpy(words, quad, sizeof(quad));
    for (size_t i = 0; i < sizeof(words) / sizeof(*words); ++i)
        view.vertices[i] = words[i];
    __asm__ volatile("sync" ::: "memory");
    xsdk_texture_upload(&view.texture, 0, pixels, TEST_W * 4);
    __asm__ volatile("sync" ::: "memory");
    xsdk_gpu_invalidate(view.texture.address, view.texture.size_bytes);
    xsdk_gpu_invalidate(xsdk_gpu_address(view.vertices), sizeof(quad));
    xsdk_gpu_set_shaders(&view.vertex, &view.pixel);
    xsdk_gpu_set_vertices(0, xsdk_gpu_address(view.vertices), 6 * 24);
    xsdk_gpu_set_texture(0, &view.texture, &view.sampler);
    xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, 6);
    view.fence = xsdk_gpu_fence();
}

static bool ensure_ready(void)
{
    if (!pixels) {
        pixels = calloc((size_t)TEST_W * TEST_H, sizeof(*pixels));
        if (!pixels)
            return false;
    }
    load_font();
    if (!started) {
        test_font.height = 18.0f;
        test_font.width = measure;
        if (!nk_init_default(&ctx, &test_font))
            return false;
        ctx.style.window.padding = nk_vec2(10, 10);
        ctx.style.window.border = 2;
        ctx.style.window.rounding = 8;
        started = true;
        xsdk_log_write("ui_test: font=%s", font_data ? "reader.ttf" : "none");
    }
    return true;
}

static void draw_commands(void)
{
    fill_rect(0, 0, TEST_W, TEST_H, argb(ctx.style.window.background));
    const struct nk_command *command;
    nk_foreach(command, &ctx) {
        switch (command->type) {
        case NK_COMMAND_RECT_FILLED: {
            const struct nk_command_rect_filled *r = (const void *)command;
            fill_rect(r->x, r->y, r->w, r->h, argb(r->color));
        } break;
        case NK_COMMAND_RECT: {
            const struct nk_command_rect *r = (const void *)command;
            uint32_t color = argb(r->color);
            int border = r->line_thickness ? r->line_thickness : 1;
            fill_rect(r->x, r->y, r->w, border, color);
            fill_rect(r->x, r->y + r->h - border, r->w, border, color);
            fill_rect(r->x, r->y, border, r->h, color);
            fill_rect(r->x + r->w - border, r->y, border, r->h, color);
        } break;
        case NK_COMMAND_LINE: {
            const struct nk_command_line *l = (const void *)command;
            draw_line(l->begin.x, l->begin.y, l->end.x, l->end.y, argb(l->color));
        } break;
        case NK_COMMAND_TEXT: {
            const struct nk_command_text *t = (const void *)command;
            draw_text(t->x, t->y, t->string, t->length, argb(t->foreground));
        } break;
        default:
            break;
        }
    }
}

void ui_test_input(int cursor_x, int cursor_y, bool a_down)
{
    mouse_x = cursor_x;
    mouse_y = cursor_y;
    mouse_down = a_down;
}

void ui_test_draw_to_gpu(unsigned width, unsigned height)
{
    if (!ensure_ready() || !view_prepare()) {
        if (!failure_logged) {
            xsdk_log_write("ui_test: overlay surface unavailable");
            failure_logged = true;
        }
        return;
    }
    nk_input_begin(&ctx);
    nk_input_motion(&ctx, mouse_x - TEST_X, mouse_y - TEST_Y);
    nk_input_button(&ctx, NK_BUTTON_LEFT, mouse_x - TEST_X, mouse_y - TEST_Y, mouse_down);
    if (nk_begin(&ctx, "Test", nk_rect(0, 0, TEST_W, TEST_H), NK_WINDOW_BORDER)) {
        nk_layout_row_dynamic(&ctx, 30, 1);
        nk_label(&ctx, "RGB test:", NK_TEXT_LEFT);
        nk_layout_row_dynamic(&ctx, 40, 3);
        if (nk_button_color(&ctx, nk_rgb(255, 0, 0)))
            xsdk_log_write("ui_test: red button clicked");
        if (nk_button_color(&ctx, nk_rgb(0, 255, 0)))
            xsdk_log_write("ui_test: green button clicked");
        if (nk_button_color(&ctx, nk_rgb(0, 0, 255)))
            xsdk_log_write("ui_test: blue button clicked");
        nk_layout_row_dynamic(&ctx, 30, 1);
        nk_label(&ctx, "Test 123 ABC", NK_TEXT_LEFT);
        if (nk_button_label(&ctx, "Click me")) {
            ++clicks;
            xsdk_log_write("ui_test: button clicked");
        }
        char counter[48];
        snprintf(counter, sizeof(counter), "Clicks: %u", clicks);
        nk_label(&ctx, counter, NK_TEXT_LEFT);
    }
    nk_end(&ctx);
    nk_input_end(&ctx);

    if (!color_logged) {
        uint32_t red = argb(nk_rgb(255, 0, 0));
        uint32_t green = argb(nk_rgb(0, 255, 0));
        uint32_t blue = argb(nk_rgb(0, 0, 255));
        xsdk_log_write("ui_test: color_pack=ARGB r=255 g=0 b=0 packed=0x%08lX",
                       (unsigned long)red);
        xsdk_log_write("ui_test: color_pack green=0x%08lX blue=0x%08lX",
                       (unsigned long)green, (unsigned long)blue);
        color_logged = true;
    }

    draw_commands();
    struct media_rect rect = {TEST_X, TEST_Y, TEST_W, TEST_H};
    view_draw(width, height, rect);
    if (!font_data)
        xsdk_text_draw(TEST_X + 12, TEST_Y + 12, 1, 0xFFFF8080, "reader.ttf missing: text disabled");
}

void ui_test_close(void)
{
    if (started) {
        nk_free(&ctx);
        started = false;
    }
    if (view.used)
        xsdk_gpu_wait(view.fence, 1000);
    view_clear();
    free(pixels);
    pixels = NULL;
    free(font_data);
    font_data = NULL;
}
