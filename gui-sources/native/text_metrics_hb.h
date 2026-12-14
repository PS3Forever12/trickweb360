// SPDX-License-Identifier: GPL-2.0-only
#ifndef TRICKWEB_TEXT_METRICS_HB_H
#define TRICKWEB_TEXT_METRICS_HB_H
#include <hb.h>
#include <hb-ot.h>
#include "stb_truetype.h"

static inline hb_font_t *browser_metrics_font(const void *bytes, unsigned length)
{
    hb_blob_t *blob = hb_blob_create((const char *)bytes, length,
                                     HB_MEMORY_MODE_READONLY, NULL, NULL);
    hb_face_t *face = hb_face_create(blob, 0);
    hb_blob_destroy(blob);
    hb_font_t *font = hb_font_create(face);
    hb_face_destroy(face);
    hb_ot_font_set_funcs(font);
    return font;
}

static inline void browser_metrics_shape(hb_font_t *font, hb_buffer_t *buffer,
                                         const char *text, int length)
{
    hb_buffer_add_utf8(buffer, text, length, 0, length);
    hb_buffer_guess_segment_properties(buffer);
    hb_shape(font, buffer, NULL, 0);
}

static inline float browser_metrics_em_scale(const stbtt_fontinfo *font, float size)
{
    return stbtt_ScaleForMappingEmToPixels(font, size);
}
#endif
