/* SPDX-License-Identifier: GPL-2.0-only */
#include "media_fit.h"

#include <stdint.h>

struct media_aspect media_output_aspect(unsigned width, unsigned height, bool widescreen,
                                        bool letterbox)
{
    if (!width || !height || width > 8192 || height > 8192)
        return (struct media_aspect){0, 0};

    /* The 480p Xbox video mode can signal 4:3 or anamorphic 16:9. */
    if (height == 480 && (width == 640 || width == 720)) {
        width = widescreen ? 16 : 4;
        height = widescreen ? 9 : 3;
    }
    /* XSDK fits a 720-row frame inside a 960-row letterboxed surface. */
    return letterbox ? (struct media_aspect){width * 4, height * 3} :
                       (struct media_aspect){width, height};
}

struct media_rect media_fit(unsigned image_width, unsigned image_height,
                            unsigned frame_width, unsigned frame_height,
                            struct media_aspect display, unsigned margin,
                            unsigned top, unsigned footer, bool upscale)
{
    if (!image_width || !image_height || frame_width <= 2 * margin ||
        frame_height <= top + footer)
        return (struct media_rect){0};

    unsigned area_width = frame_width - 2 * margin;
    unsigned area_height = frame_height - top - footer;
    unsigned width = !upscale && image_width < area_width ? image_width : area_width;
    unsigned height = !upscale && image_height < area_height ? image_height : area_height;
    uint64_t aspect_width = image_width, aspect_height = image_height;

    if (display.width && display.height) {
        aspect_width *= (uint64_t)frame_width * display.height;
        aspect_height *= (uint64_t)frame_height * display.width;
    }
    if (width * aspect_height > height * aspect_width)
        width = (unsigned)(height * aspect_width / aspect_height);
    else
        height = (unsigned)(width * aspect_height / aspect_width);
    if (!width)
        width = 1;
    if (!height)
        height = 1;

    return (struct media_rect){(frame_width - width) / 2,
        top + (area_height - height) / 2, width, height};
}
