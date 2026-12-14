/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef IE360_VIDEO_H
#define IE360_VIDEO_H

#include <stddef.h>
#include <stdint.h>

struct video;
struct video_info {
    unsigned width, height;
    double fps;
};

/* The caller retains the encoded buffer until video_close(). */
struct video *video_open_mpeg_ps(uint8_t *bytes, size_t length, struct video_info *info);
/* Return 1 for a decoded frame, 0 at end of stream, -1 for a bad buffer. */
int video_next_rgba(struct video *video, uint8_t *rgba, size_t capacity);
void video_close(struct video *video);

#endif
