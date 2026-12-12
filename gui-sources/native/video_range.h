/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_VIDEO_RANGE_H
#define XB360_VIDEO_RANGE_H

#include <stddef.h>

struct video_range;
struct video_range *video_range_open(const char *url, const char *ca_file);
size_t video_range_received(const struct video_range *source);
size_t video_range_size(const struct video_range *source);
int video_range_read(struct video_range *source, size_t offset, void *out, size_t count);
void video_range_close(struct video_range *source);

#endif
