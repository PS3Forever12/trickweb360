// SPDX-License-Identifier: GPL-2.0-only
#ifndef TRICKWEB_GFX360_INTERNAL_H
#define TRICKWEB_GFX360_INTERNAL_H
#include "gfx.h"
#include "xsdk/gpu.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"
#include "shaders/upscale_shaders.h"

struct gfx_texture {
    XsdkTexture gpu;
    volatile uint32_t *staging;
    unsigned generation, revision;
};

struct gfx_pass {
    XsdkShader vertex, pixel;
    const XsdkBuiltShader *vertex_built, *pixel_built;
    XsdkSamplerState sampler;
    volatile uint32_t *vertices;
};

void gfx_texture_release(struct gfx_texture *texture);
bool gfx_texture_update(struct gfx_texture *texture, const struct browser_image *image);
bool gfx_pass_init(struct gfx_pass *pass, const XsdkBuiltShader *pixel_shader);
void gfx_pass_release(struct gfx_pass *pass);
void gfx_pass_draw(struct gfx_pass *pass, const XsdkTexture *texture,
                   struct media_rect destination, unsigned width, unsigned height);
#endif
