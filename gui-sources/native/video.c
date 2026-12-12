/* SPDX-License-Identifier: GPL-2.0-only */
#include "video.h"

#include <stdlib.h>

#define PLM_NO_STDIO
#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg.h"

struct video {
    plm_t *decoder;
    unsigned width, height;
};

struct video *video_open_mpeg_ps(uint8_t *bytes, size_t length, struct video_info *info)
{
    if (!bytes || length < 4 || !info)
        return NULL;
    plm_t *decoder = plm_create_with_memory(bytes, length, 0);
    if (!decoder)
        return NULL;
    unsigned width = (unsigned)plm_get_width(decoder);
    unsigned height = (unsigned)plm_get_height(decoder);
    double fps = plm_get_framerate(decoder);
    if (!width || !height || width > 1280 || height > 720 || !(fps > 0 && fps <= 60)) {
        plm_destroy(decoder);
        return NULL;
    }

    struct video *video = malloc(sizeof(*video));
    if (!video) {
        plm_destroy(decoder);
        return NULL;
    }
    plm_set_audio_enabled(decoder, 0);
    *video = (struct video){decoder, width, height};
    *info = (struct video_info){width, height, fps};
    return video;
}

int video_next_rgba(struct video *video, uint8_t *rgba, size_t capacity)
{
    if (!video || !rgba || capacity < (size_t)video->width * video->height * 4)
        return -1;
    plm_frame_t *frame = plm_decode_video(video->decoder);
    if (!frame)
        return 0;
    if (frame->width != video->width || frame->height != video->height)
        return -1;

    int stride = (int)video->width * 4;
    plm_frame_to_rgba(frame, rgba, stride);
    for (size_t i = 3; i < (size_t)stride * video->height; i += 4)
        rgba[i] = 255;
    return 1;
}

void video_close(struct video *video)
{
    if (video) {
        plm_destroy(video->decoder);
        free(video);
    }
}

