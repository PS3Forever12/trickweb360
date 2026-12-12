/* SPDX-License-Identifier: GPL-2.0-only */
#include "media_screen.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "xsdk/log.h"
#include "xsdk/text.h"

enum { MEDIA_ITEM_COUNT = 8 };

struct media_entry {
    const char *label;
    const char *name;
    const char *url;
};

static const struct media_entry entries[MEDIA_ITEM_COUNT] = {
    {"av-test.mp4 (video)", "av-test.mp4", "about:video"},
    {"motion.mp4 (video)", "motion.mp4", "about:motion"},
    {"earth.jpg (image)", "earth.jpg", "about:earth"},
    {"graphics-test.png (image)", "graphics-test.png", "about:graphics"},
    {"motion.gif (animated image)", "motion.gif", "about:gif"},
    {"vector-test.svg (vector image)", "vector-test.svg", "about:vector"},
    {"test.mp3 (audio)", "test.mp3", "about:testmp3"},
    {"test.wav (audio)", "test.wav", "about:testwav"},
};

static int cursor;

static void log_cursor(void)
{
    xsdk_log_write("media_browser: cursor=%d file=%s", cursor, entries[cursor].name);
}

void media_screen_activate(void)
{
    cursor = 0;
    xsdk_log_write("media: mode=native");
    xsdk_log_write("media_browser: activate (%d files)", MEDIA_ITEM_COUNT);
    log_cursor();
}

/* Returning from a viewer keeps the cursor on the file that was opened. */
void media_screen_resume(void)
{
    xsdk_log_write("media_browser: activate (%d files)", MEDIA_ITEM_COUNT);
    log_cursor();
}

void media_screen_move(int delta)
{
    cursor = (cursor + delta + MEDIA_ITEM_COUNT) % MEDIA_ITEM_COUNT;
    log_cursor();
}

int media_screen_select(void)
{
    return cursor;
}

int media_screen_cursor(void)
{
    return cursor;
}

bool media_screen_url(int index, char *out, size_t capacity)
{
    if (index < 0 || index >= MEDIA_ITEM_COUNT)
        return false;
    snprintf(out, capacity, "%s", entries[index].url);
    return true;
}

const char *media_screen_name(int index)
{
    if (index < 0 || index >= MEDIA_ITEM_COUNT)
        return "";
    return entries[index].name;
}

bool media_screen_is_image(int index)
{
    if (index < 0 || index >= MEDIA_ITEM_COUNT)
        return false;
    const char *url = entries[index].url;
    return !strcmp(url, "about:earth") || !strcmp(url, "about:graphics") ||
           !strcmp(url, "about:gif") || !strcmp(url, "about:vector");
}

void media_screen_log(int index)
{
    if (index < 0 || index >= MEDIA_ITEM_COUNT)
        return;
    xsdk_log_write("media_browser: open %s", entries[index].name);
    switch (index) {
    case 0: xsdk_log_write("media: open av-test.mp4"); break;
    case 1: xsdk_log_write("media: open motion.mp4"); break;
    case 6: xsdk_log_write("media: audio test.mp3"); break;
    case 7: xsdk_log_write("media: audio test.wav"); break;
    default: break;
    }
}

void media_screen_draw(unsigned width, unsigned height)
{
    (void)width;
    const int x = 200;
    const int y = 120;
    const int step = 50;
    xsdk_text_draw(x, 80, 2, 0xFFE9EEF5, "Media browser");
    for (int i = 0; i < MEDIA_ITEM_COUNT; ++i) {
        uint32_t color = i == cursor ? 0xFF0078D4u : 0xFFFFFFFFu;
        xsdk_text_draw(x, y + i * step, 2, color, entries[i].label);
    }
    xsdk_text_draw(x, (int32_t)height - 35, 1, 0xFF9CAFC6,
                   "D-pad/Left stick: select   A: open   Back/B: home");
}
