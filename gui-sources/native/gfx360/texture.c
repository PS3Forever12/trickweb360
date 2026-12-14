// SPDX-License-Identifier: GPL-2.0-only
#include "internal.h"
#include <string.h>

void gfx_texture_release(struct gfx_texture *texture)
{
    if (texture->gpu.texels)
        xsdk_texture_free(&texture->gpu);
    xsdk_gpu_free(texture->staging);
    *texture = (struct gfx_texture){0};
}

bool gfx_texture_update(struct gfx_texture *texture, const struct browser_image *image)
{
    if (!image->pixels || !image->width || !image->height ||
        image->width > 1920 || image->height > 1080)
        return false;
    bool resized = !texture->gpu.texels || texture->gpu.width != image->width ||
        texture->gpu.height != image->height;
    if (resized) {
        gfx_texture_release(texture);
        if (!NT_SUCCESS(xsdk_texture_create(&texture->gpu, XSDK_FORMAT_A8R8G8B8,
                                            image->width, image->height, 1, true)))
            return false;
        texture->staging = xsdk_gpu_alloc(image->width * image->height * 4);
        if (!texture->staging) {
            gfx_texture_release(texture);
            return false;
        }
    }

    if (resized || texture->generation != image->generation || texture->revision != image->revision) {
        const unsigned row_bytes = image->width * 4;
        memcpy((void *)texture->staging, image->pixels, row_bytes * image->height);
        __asm__ volatile("sync" ::: "memory");
        /* XSDK writes the linear rows into Xenos tiled layout and orders the
         * CPU writes. Invalidate this allocation in the GPU before sampling. */
        xsdk_texture_upload_rows(&texture->gpu, 0, 0, image->height,
                                 (const void *)texture->staging, row_bytes);
        xsdk_gpu_invalidate(texture->gpu.address, texture->gpu.size_bytes);
        texture->generation = image->generation;
        texture->revision = image->revision;
    }
    return true;
}
