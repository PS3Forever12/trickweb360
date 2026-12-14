// SPDX-License-Identifier: GPL-2.0-only
#include "internal.h"
#include <string.h>

void gfx_pass_release(struct gfx_pass *pass)
{
    if (pass->vertex.microcode)
        xsdk_shader_free(&pass->vertex);
    if (pass->pixel.microcode)
        xsdk_shader_free(&pass->pixel);
    xsdk_gpu_free(pass->vertices);
    *pass = (struct gfx_pass){0};
}

bool gfx_pass_init(struct gfx_pass *pass, const XsdkBuiltShader *pixel_shader)
{
    static const XsdkVertexElement layout[] = {
        { .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 0 },
        { .usage = XSDK_USAGE_TEXCOORD, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 16 },
    };
    if (!NT_SUCCESS(xsdk_shader_load(&pass->vertex, cas_vs_hlsl.container, cas_vs_hlsl.container_bytes)) ||
        !NT_SUCCESS(xsdk_shader_load(&pass->pixel, pixel_shader->container, pixel_shader->container_bytes)) ||
        !NT_SUCCESS(xsdk_shader_link(&pass->vertex, &pass->pixel)) ||
        !NT_SUCCESS(xsdk_shader_set_vertex_layout(&pass->vertex, layout, 2, (const uint32_t[]){24}))) {
        gfx_pass_release(pass);
        return false;
    }
    pass->vertex_built = &cas_vs_hlsl;
    pass->pixel_built = pixel_shader;
    pass->vertices = xsdk_gpu_alloc(6 * 24);
    if (!pass->vertices) {
        gfx_pass_release(pass);
        return false;
    }
    xsdk_texture_sampler_state(&pass->sampler, &(const XsdkSampler){
        .mag_filter = XSDK_FILTER_LINEAR, .min_filter = XSDK_FILTER_LINEAR,
        .address_u = XSDK_ADDRESS_CLAMP, .address_v = XSDK_ADDRESS_CLAMP,
    });
    return true;
}

void gfx_pass_draw(struct gfx_pass *pass, const XsdkTexture *texture,
                   struct media_rect rect, unsigned width, unsigned height)
{
    const float x = (float)rect.x - 0.5f, y = (float)rect.y - 0.5f;
    const float left = 2.0f * x / width - 1.0f, right = 2.0f * (x + rect.width) / width - 1.0f;
    const float top = 1.0f - 2.0f * y / height, bottom = 1.0f - 2.0f * (y + rect.height) / height;
    const float quad[6][6] = {
        {left, top, 0, 1, 0, 0}, {right, top, 0, 1, 1, 0}, {left, bottom, 0, 1, 0, 1},
        {left, bottom, 0, 1, 0, 1}, {right, top, 0, 1, 1, 0}, {right, bottom, 0, 1, 1, 1},
    };
    uint32_t words[sizeof(quad) / sizeof(uint32_t)];
    memcpy(words, quad, sizeof(quad));
    for (unsigned i = 0; i < sizeof(words) / sizeof(*words); ++i)
        pass->vertices[i] = words[i];
    __asm__ volatile("sync" ::: "memory");

    const uint32_t address = xsdk_gpu_address(pass->vertices);
    xsdk_gpu_invalidate(address, sizeof(quad));
    xsdk_gpu_set_shaders(&pass->vertex, &pass->pixel);
    xsdk_built_shader_set_literals(pass->vertex_built);
    xsdk_built_shader_set_literals(pass->pixel_built);
    const float texel[4] = { 1.0f / texture->width, 1.0f / texture->height, 0, 0 };
    xsdk_gpu_set_pixel_constants(CAS_PS_HLSL_UNIFORM_0_0, texel, 1);
    xsdk_gpu_set_vertices(0, address, sizeof(quad));
    xsdk_gpu_set_texture(CAS_PS_HLSL_SAMPLER_0_0, texture, &pass->sampler);
    xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, 6);
}
