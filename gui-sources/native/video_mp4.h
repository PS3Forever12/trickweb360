/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_VIDEO_MP4_H
#define XB360_VIDEO_MP4_H
#include "image_decode.h"
#include <stdio.h>
#include <stdbool.h>

struct browser_video;
struct video_range;

#if defined(__XSDK__) && !defined(XB360_VIDEO_CPU_YUV)
#define XB360_VIDEO_GPU_YUV 1
struct browser_yuv_frame {
    const uint8_t *plane_y, *plane_u, *plane_v;
    unsigned stride_y, stride_u, stride_v, width, height;
    bool full_range, bt709;
};
struct browser_yuv_frame browser_video_yuv_frame(const struct browser_image *image);
#endif

/* On success the decoder owns data. The caller continues to own image. */
struct browser_video *browser_video_open(char *data, size_t size, struct browser_image *image);
/* On success the decoder closes the file and removes its cache path on release. */
struct browser_video *browser_video_open_file(FILE *file, const char *path, size_t size,
                                               struct browser_image *image);
struct browser_video *browser_video_open_stream(struct video_range *range, struct browser_image *image);
void browser_video_close(struct browser_video *video);
bool browser_video_range_progress(const struct browser_video *video, size_t *received, size_t *total);
bool browser_video_has_audio(const struct browser_video *video);
void browser_video_tick(struct browser_video *video, struct browser_image *image, uint64_t now);
void browser_video_pause(struct browser_video *video);
void browser_video_suspend(struct browser_video *video);

#endif
