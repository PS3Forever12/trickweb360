/* SPDX-License-Identifier: GPL-2.0-only */
#include "home_screen.h"

#include <stdint.h>

#include "xsdk/text.h"

static const char *const labels[HOME_ITEM_COUNT] = {"Media", "Search", "Site"};

static int cursor;
static bool active;

void home_init(void)
{
    cursor = HOME_MEDIA;
    active = true;
}

void home_activate(void)
{
    active = true;
}

void home_deactivate(void)
{
    active = false;
}

bool home_is_active(void)
{
    return active;
}

void home_move(int delta)
{
    if (!active)
        return;
    cursor = (cursor + delta + HOME_ITEM_COUNT) % HOME_ITEM_COUNT;
}

home_item_t home_select(void)
{
    home_item_t item = (home_item_t)cursor;
    active = false;
    return item;
}

void home_draw(unsigned width, unsigned height)
{
    (void)width;
    (void)height;
    const int x = 200;
    const int y = 200;
    const int step = 80;
    for (int i = 0; i < HOME_ITEM_COUNT; ++i) {
        uint32_t color = i == cursor ? 0xFF0078D4u : 0xFFFFFFFFu;
        xsdk_text_draw(x, y + i * step, 2, color, labels[i]);
    }
}
