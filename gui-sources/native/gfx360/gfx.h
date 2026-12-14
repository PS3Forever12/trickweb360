// SPDX-License-Identifier: GPL-2.0-only
#ifndef TRICKWEB_GFX360_H
#define TRICKWEB_GFX360_H
#include "../image_view.h"

enum {
    GFX_SHARPEN_CAS = 1u << 0,     /* CAS: контрастное обострение (было и раньше) */
    GFX_UPSCALE_NIS = 1u << 1,     /* NIS-подобное обострение при увеличении */
    GFX_UPSCALE_EASU = 1u << 2,    /* EASU-подобное направленное увеличение */
};

/* Call with a 0x0 surface to release this device's resources before GPU close. */
bool gfx_init(unsigned width, unsigned height, uint32_t flags);
/* Submit the CPU page quad. A new image revision marks its whole surface dirty. */
bool gfx_page_dirty(const struct browser_image *image, struct media_rect destination);
void gfx_present(uint32_t address);
#endif
