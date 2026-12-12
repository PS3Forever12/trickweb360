/* SPDX-License-Identifier: GPL-2.0-only */
#include "image_view.h"

#include <string.h>
#include <time.h>

#include "xsdk/gpu.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"

/* Texture shaders used by the XSDK texture sample. */
#include "texture_shaders.h"

struct image_view_state {
    XsdkTexture texture[2];
    uint32_t last_fence, slot_fence[2];
    unsigned active;
    XsdkShader vertex, pixel;
    XsdkSamplerState sampler;
    volatile uint32_t *vertices;
    unsigned generation, revision, frame;
    uint64_t started_ms;
    struct media_rect rect;
    bool used;
};

static struct image_view_state main_view, layer_view;
static struct image_view_state *current_view = &main_view;
#define view (*current_view)

static void clear_view(void)
{
    if (view.vertices)
        xsdk_gpu_free(view.vertices);
    for (unsigned i = 0; i < 2; ++i)
        if (view.texture[i].texels)
            xsdk_texture_free(&view.texture[i]);
    if (view.pixel.microcode)
        xsdk_shader_free(&view.pixel);
    if (view.vertex.microcode)
        xsdk_shader_free(&view.vertex);
    memset(&view, 0, sizeof(view));
}

void browser_image_view_close(void)
{
    current_view = &layer_view;
    if (!view.used || NT_SUCCESS(xsdk_gpu_wait(view.last_fence, 1000)))
        clear_view();
    current_view = &main_view;
    if (!view.used || NT_SUCCESS(xsdk_gpu_wait(view.last_fence, 1000)))
        clear_view();
}

static uint64_t image_time_ms(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time))
        return 0;
    return (uint64_t)time.tv_sec * 1000 + (uint64_t)time.tv_nsec / 1000000;
}

static void upload_frame(const struct browser_image *image, unsigned frame)
{
    size_t offset = (size_t)frame * image->width * image->height;
    XsdkTexture *texture = &view.texture[view.active];
    xsdk_texture_upload(texture, 0, image->pixels + offset, image->width * 4);
    __asm__ volatile("sync" ::: "memory");
    xsdk_gpu_invalidate(texture->address, texture->size_bytes);
    view.frame = frame;
    view.revision = image->revision;
}

static bool upload_image(const struct browser_image *image, unsigned width, unsigned height,
                         struct media_rect rect)
{
    if (view.used && !xsdk_gpu_fence_done(view.last_fence))
        return false;
    clear_view();
    static const XsdkVertexElement layout[] = {
        { .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 0 },
        { .usage = XSDK_USAGE_TEXCOORD, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 16 }
    };
    if (!NT_SUCCESS(xsdk_shader_load(&view.vertex, texture_vertex_shader, sizeof texture_vertex_shader)) ||
        !NT_SUCCESS(xsdk_shader_load(&view.pixel, texture_pixel_shader, sizeof texture_pixel_shader)) ||
        !NT_SUCCESS(xsdk_shader_set_vertex_layout(&view.vertex, layout, 2, (const uint32_t[]){24})) ||
        !NT_SUCCESS(xsdk_texture_create(&view.texture[0], XSDK_FORMAT_A8R8G8B8,
                                        image->width, image->height, 1, true)) ||
        ((image->duration_ms || image->revision) &&
         !NT_SUCCESS(xsdk_texture_create(&view.texture[1], XSDK_FORMAT_A8R8G8B8,
                                         image->width, image->height, 1, true)))) {
        clear_view();
        return false;
    }

    float x = (float)rect.x - 0.5f, y = (float)rect.y - 0.5f;
    float left = 2.0f * x / width - 1.0f, right = 2.0f * (x + rect.width) / width - 1.0f;
    float upper = 1.0f - 2.0f * y / height, lower = 1.0f - 2.0f * (y + rect.height) / height;
    const float quad[6][6] = {
        {left, upper, 0, 1, 0, 0}, {right, upper, 0, 1, 1, 0}, {left, lower, 0, 1, 0, 1},
        {left, lower, 0, 1, 0, 1}, {right, upper, 0, 1, 1, 0}, {right, lower, 0, 1, 1, 1}
    };
    view.vertices = xsdk_gpu_alloc(sizeof(quad));
    if (!view.vertices) {
        clear_view();
        return false;
    }
    uint32_t words[sizeof(quad) / sizeof(uint32_t)];
    memcpy(words, quad, sizeof(quad));
    for (size_t i = 0; i < sizeof(words) / sizeof(*words); ++i)
        view.vertices[i] = words[i];

    upload_frame(image, 0);
    xsdk_gpu_invalidate(xsdk_gpu_address(view.vertices), sizeof(quad));
    xsdk_texture_sampler_state(&view.sampler, &(const XsdkSampler){
        .mag_filter = XSDK_FILTER_LINEAR, .min_filter = XSDK_FILTER_LINEAR,
        .address_u = XSDK_ADDRESS_CLAMP, .address_v = XSDK_ADDRESS_CLAMP
    });
    view.generation = image->generation;
    view.started_ms = image->duration_ms ? image_time_ms() : 0;
    view.rect = rect;
    return true;
}

bool browser_image_draw(const struct browser_image *image, unsigned width, unsigned height,
                        struct media_aspect display, unsigned margin, unsigned top, unsigned footer, bool upscale)
{
    if (!image->pixels)
        return false;
    struct media_rect rect = media_fit(image->width, image->height, width, height,
                                       display, margin, top, footer, upscale);
    return browser_image_draw_rect(image, width, height, rect);
}

static bool prepare_image(const struct browser_image *image, unsigned width, unsigned height,
                          struct media_rect rect, bool exact)
{
    if (!image->pixels || !rect.width || !rect.height)
        return false;
    if ((!view.texture[0].texels || view.generation != image->generation ||
         view.rect.x != rect.x || view.rect.y != rect.y ||
         view.rect.width != rect.width || view.rect.height != rect.height) &&
        !upload_image(image, width, height, rect))
        return false;
    unsigned frame = 0;
    if (image->duration_ms) {
        uint64_t now = image_time_ms();
        frame = browser_image_frame_at(image, now >= view.started_ms ? now - view.started_ms : 0);
    }
    if (view.texture[1].texels && (frame != view.frame || image->revision != view.revision)) {
        unsigned next = view.active ^ 1;
        if (!view.slot_fence[next] || xsdk_gpu_fence_done(view.slot_fence[next])) {
            view.active = next;
            upload_frame(image, frame);
        }
    }
    return !exact || (view.revision == image->revision && view.frame == frame);
}

static void draw_prepared_image(void)
{
    xsdk_gpu_set_shaders(&view.vertex, &view.pixel);
    xsdk_gpu_set_vertices(0, xsdk_gpu_address(view.vertices), 6 * 24);
    xsdk_gpu_set_texture(0, &view.texture[view.active], &view.sampler);
    xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, 6);
    view.last_fence = xsdk_gpu_fence();
    view.slot_fence[view.active] = view.last_fence;
    view.used = true;
}

bool browser_image_draw_rect(const struct browser_image *image, unsigned width, unsigned height,
                             struct media_rect rect)
{
    if (!prepare_image(image, width, height, rect, false))
        return false;
    draw_prepared_image();
    return true;
}

bool browser_image_composite(const struct browser_image *base, const struct browser_image *overlay,
                             unsigned width, unsigned height, struct media_rect rect)
{
    // Prepare both textures before drawing either layer.
    if (!prepare_image(base, width, height, rect, true))
        return false;
    current_view = &layer_view;
    const bool ready = prepare_image(overlay, width, height, rect, true);
    current_view = &main_view;
    if (!ready)
        return false;

    draw_prepared_image();
    XsdkBlendState blend, opaque;
    const XsdkBlend settings = {
        .color_source = XSDK_BLEND_ONE, .color_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA,
        .color_op = XSDK_BLEND_OP_ADD, .alpha_source = XSDK_BLEND_ONE,
        .alpha_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA, .alpha_op = XSDK_BLEND_OP_ADD, .write_mask = XSDK_WRITE_ALL
    };
    XsdkBlend reset = settings;
    reset.color_dest = reset.alpha_dest = XSDK_BLEND_ZERO;
    xsdk_gpu_blend_state(&blend, &settings);
    xsdk_gpu_blend_state(&opaque, &reset);
    xsdk_gpu_set_blend(&blend);
    current_view = &layer_view;
    draw_prepared_image();
    current_view = &main_view;
    xsdk_gpu_set_blend(&opaque);
    return true;
}
