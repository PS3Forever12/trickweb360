// SPDX-License-Identifier: GPL-2.0-only
#ifndef TRICKWEB_NETSURF_CPU_FRAME_H
#define TRICKWEB_NETSURF_CPU_FRAME_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "utils/errors.h"
#include "netsurf/bitmap.h"
#include "plot_list.h"
#include <plutovg.h>

extern struct gui_bitmap_table netsurf_cpu_bitmap;
plutovg_surface_t *netsurf_cpu_bitmap_surface(struct bitmap *bitmap);
nserror netsurf_cpu_register_images(void);
void netsurf_cpu_release_atlas(void);
void netsurf_cpu_bitmap_usage(size_t *count, size_t *bytes);
enum raster_phase { RASTER_CLIP, RASTER_LOCK, RASTER_FILL, RASTER_UNLOCK, RASTER_OTHER, RASTER_PHASES };
enum raster_kind { RASTER_SOLID, RASTER_ALPHA, RASTER_BITMAP, RASTER_TEXT, RASTER_MISC, RASTER_KINDS };
struct raster_profile {
    uint64_t ns[RASTER_PHASES], pixels;
    size_t kinds[RASTER_KINDS];
    size_t masks_new, masks_hit, clip_skips;
};
enum raster_phase netsurf_raster_phase(enum raster_phase phase);
void netsurf_raster_pixels(unsigned count);
void netsurf_raster_mask(bool hit);
void netsurf_cpu_glyph_cache_clear(void);
size_t netsurf_cpu_replay(plutovg_surface_t *surface, const struct plot_list *list, int shift, struct raster_profile *profile);
void netsurf_cpu_glyphs(plutovg_surface_t *surface, struct rect clip, const plot_font_style_t *font,
                       int x, int y, const char *bytes, size_t length);
#ifdef NETSURF_SDL_WINDOW
bool netsurf_cpu_sdl(plutovg_surface_t *surface, void *context,
                     bool (*scroll)(void *context, int dy));
#endif
#endif
