/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_IMAGE_VIEW_H
#define XB360_IMAGE_VIEW_H
#include "image_decode.h"
#include "media_fit.h"
#include <stdbool.h>

bool browser_image_draw(const struct browser_image *image, unsigned width, unsigned height,
                        struct media_aspect display, unsigned margin, unsigned top, unsigned footer, bool upscale);
bool browser_image_draw_rect(const struct browser_image *image, unsigned width, unsigned height,
                             struct media_rect rect);
bool browser_image_composite(const struct browser_image *base, const struct browser_image *overlay,
                             unsigned width, unsigned height, struct media_rect rect);
void browser_image_view_close(void);
#ifdef NETSURF_GPU_PROFILE
struct image_view_profile {
    uint64_t quad_ns, upload_ns, state_ns, submit_ns, flush_ns;
    size_t draws, upload_tex, upload_bytes;
};
void browser_image_profile_set_upload_repeat(unsigned repeat);
void browser_image_profile_begin(void);
struct image_view_profile browser_image_profile_end(void);
#endif
#endif
