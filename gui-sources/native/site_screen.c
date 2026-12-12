/* SPDX-License-Identifier: GPL-2.0-only */
#include "site_screen.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "xsdk/log.h"
#include "xsdk/text.h"

enum { SITE_ITEM_COUNT = 8 };

struct site_entry {
    const char *title;
    const char *url;
};

static const struct site_entry sites[SITE_ITEM_COUNT] = {
    {"Wikipedia (Xbox 360)", "https://en.wikipedia.org/wiki/Xbox_360"},
    {"Wikipedia (Browser)", "https://en.wikipedia.org/wiki/Web_browser"},
    {"Habr (articles)", "https://habr.com/ru/articles/"},
    {"GitHub (readme)", "https://github.com/lexbor/lexbor"},
    {"MDN (CSS Flexbox)", "https://developer.mozilla.org/en-US/docs/Web/CSS/CSS_Flexible_Box_Layout"},
    {"Old Reddit", "https://old.reddit.com/r/xbox360/"},
    {"Lite.cnn.com", "https://lite.cnn.com/"},
    {"Text.npr.org", "https://text.npr.org/"},
};

static int cursor;

void site_screen_activate(void)
{
    cursor = 0;
    xsdk_log_write("site: mode=native");
}

void site_screen_move(int delta)
{
    cursor = (cursor + delta + SITE_ITEM_COUNT) % SITE_ITEM_COUNT;
}

int site_screen_select(void)
{
    return cursor;
}

int site_screen_cursor(void)
{
    return cursor;
}

bool site_screen_url(int index, char *out, size_t capacity)
{
    if (index < 0 || index >= SITE_ITEM_COUNT)
        return false;
    snprintf(out, capacity, "%s", sites[index].url);
    return true;
}

void site_screen_draw(unsigned width, unsigned height)
{
    (void)width;
    const int x = 70;
    const int y = 110;
    const int step = 66;
    for (int i = 0; i < SITE_ITEM_COUNT; ++i) {
        char title[64];
        snprintf(title, sizeof(title), "%d. %s", i + 1, sites[i].title);
        uint32_t title_color = i == cursor ? 0xFF0078D4u : 0xFFFFFFFFu;
        xsdk_text_draw(x, y + i * step, 1, title_color, title);
        const char *address = sites[i].url;
        const char *scheme = strstr(address, "://");
        if (scheme)
            address = scheme + 3;
        xsdk_text_draw(x + 20, y + i * step + 20, 1,
                       i == cursor ? 0xFF66E3C4 : 0xFF9CAFC6, address);
    }
    xsdk_text_draw(x, (int32_t)height - 35, 1, 0xFF9CAFC6,
                   "D-pad/Left stick: select   A: open   Back/B: home");
}
