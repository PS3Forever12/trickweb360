/* SPDX-License-Identifier: GPL-2.0-only */
#include "device_screen.h"

#include <stdint.h>
#include <stdio.h>

#include "xsdk/text.h"
#include "storage_device.h"

static int cursor;

void device_screen_activate(void)
{
    cursor = storage_device_active_index();
    if (cursor < 0 || cursor >= storage_device_count())
        cursor = storage_device_default_index();
}

void device_screen_move(int delta)
{
    const int count = storage_device_count();
    if (count <= 0)
        return;
    cursor = (cursor + delta + count) % count;
}

int device_screen_select(void)
{
    return cursor;
}

int device_screen_cursor(void)
{
    return cursor;
}

/* Строка по центру: ширина поверхности разная (640x480, 1280x720), а
 * xsdk_text_measure даёт настоящий размер строки, поэтому ничего не режем. */
static void centered(unsigned width, int32_t y, uint32_t scale, uint32_t argb,
                     const char *text, uint32_t *height)
{
    uint32_t text_width = 0, text_height = 0;
    xsdk_text_measure(text, scale, &text_width, &text_height);
    int32_t x = (int32_t)width > (int32_t)text_width + 16
                    ? ((int32_t)width - (int32_t)text_width) / 2
                    : 8;
    xsdk_text_draw(x, y, scale, argb, text);
    if (height)
        *height = text_height;
}

void device_screen_draw(unsigned width, unsigned height)
{
    uint32_t line_height = 0;
    const uint32_t white = 0xFFFFFFFFu;
    const uint32_t dim = 0xFF9CAFC6u;
    const uint32_t selected = 0xFF66E3C4u;
    const int32_t base = (int32_t)height / 6;

    centered(width, base, 2, white, "Where to save data?", &line_height);
    int32_t y = base + (int32_t)line_height + 14;
    centered(width, y, 1, dim,
             "Choose a device for cookies, storage and settings.", &line_height);
    y += (int32_t)line_height + 8;
    centered(width, y, 1, dim, "It is remembered for the next launches.", &line_height);
    y += (int32_t)line_height + 34;

    const int count = storage_device_count();
    for (int i = 0; i < count; ++i) {
        char line[96];
        snprintf(line, sizeof(line), "%d. %s  %s", i + 1,
                 storage_device_label(i), storage_device_root(i));
        centered(width, y, 1, i == cursor ? selected : white, line, &line_height);
        y += (int32_t)line_height + 12;
    }

    uint32_t hint_height = 0, hint_width = 0;
    xsdk_text_measure("D-pad: select   A: use   B: default (Game folder)", 1,
                      &hint_width, &hint_height);
    centered(width, (int32_t)height - (int32_t)hint_height - 18, 1, dim,
             "D-pad: select   A: use   B: default (Game folder)", NULL);
}
