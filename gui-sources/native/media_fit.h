/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_MEDIA_FIT_H
#define XB360_MEDIA_FIT_H

#include <stdbool.h>

struct media_aspect { unsigned width, height; };
struct media_rect { unsigned x, y, width, height; };

struct media_aspect media_output_aspect(unsigned width, unsigned height, bool widescreen,
                                        bool letterbox);
struct media_rect media_fit(unsigned image_width, unsigned image_height,
                            unsigned frame_width, unsigned frame_height,
                            struct media_aspect display, unsigned margin,
                            unsigned top, unsigned footer, bool upscale);

#endif
