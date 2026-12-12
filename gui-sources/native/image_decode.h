/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_IMAGE_DECODE_H
#define XB360_IMAGE_DECODE_H

#include <stddef.h>
#include <stdint.h>

struct browser_image {
    uint32_t *pixels;
    unsigned width, height;
    unsigned source_width, source_height;
    unsigned generation, revision;
    unsigned frame_count;
    int *frame_delays;
    unsigned duration_ms;
};

#ifdef __cplusplus
extern "C" {
#endif
enum image_result { IMAGE_OTHER, IMAGE_REJECTED, IMAGE_READY };
enum image_result browser_image_decode_page(const char *data, size_t size, struct browser_image *image);
enum image_result browser_image_decode(const char *data, size_t size, struct browser_image *image);
unsigned browser_image_frame_at(const struct browser_image *image, uint64_t elapsed_ms);
void browser_image_new_generation(struct browser_image *image);
/* Растр SVG под конечный размер экрана (1.0 = по умолчанию). */
void browser_image_set_svg_scale(float scale);
void browser_image_release(struct browser_image *image);

#ifdef __cplusplus
}
#endif
#endif
