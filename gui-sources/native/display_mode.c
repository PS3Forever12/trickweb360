/* SPDX-License-Identifier: GPL-2.0-only */
#include "display_mode.h"

#include <stdio.h>
#include <string.h>

#ifdef __XSDK__
#include <xsdk/display.h>
#include <xsdk/kernel.h>
#endif

static unsigned g_choice = DISPLAY_ASPECT_AUTO;

/* Поля под оверскан телевизора. Живут в глобальной переменной, а не в структуре:
 * probe() и apply_surface() делают memset структуры и затёрли бы значение. */
static unsigned g_edge_inset;

void browser_display_set_edge_inset(unsigned pixels)
{
    g_edge_inset = pixels > 48u ? 48u : pixels;
}

unsigned browser_display_edge_inset(void)
{
    return g_edge_inset;
}

void browser_display_set_choice(unsigned choice)
{
    g_choice = choice < DISPLAY_ASPECT_COUNT ? choice : DISPLAY_ASPECT_AUTO;
}

unsigned browser_display_get_choice(void) { return g_choice; }

const char *browser_display_choice_name(unsigned choice)
{
    switch (choice) {
        case DISPLAY_ASPECT_16_9: return "16:9";
        case DISPLAY_ASPECT_4_3: return "4:3";
        case DISPLAY_ASPECT_16_10: return "16:10";
        case DISPLAY_ASPECT_5_4: return "5:4";
        default: return "auto";
    }
}

/* Высotа поверхности по аспекту: всегда 1280 px по ширине (проверено железом),
 * высота — 720/960/800/1024. */
static unsigned height_for_aspect(unsigned choice_aspect, bool widescreen, unsigned *offset_y,
                                  const char **name)
{
    unsigned aspect = choice_aspect;
    if (aspect == DISPLAY_ASPECT_AUTO)
        aspect = widescreen ? DISPLAY_ASPECT_16_9 : DISPLAY_ASPECT_4_3;
    *offset_y = 0;
    switch (aspect) {
        case DISPLAY_ASPECT_4_3:
            *name = "4:3 (1280x960)";
            return 960;
        case DISPLAY_ASPECT_16_10:
            /* фронт-буфер 960, рисуем 800 по центру — иначе 16:10 вытянется */
            *name = "16:10 (1280x800)";
            *offset_y = 80;
            return 960;
        case DISPLAY_ASPECT_5_4:
            *name = "5:4 (1280x1024)";
            return 1024;
        default:
            *name = "16:9 (1280x720)";
            return 720;
    }
}

void browser_display_probe(struct browser_display *display)
{
    if (!display)
        return;
    memset(display, 0, sizeof(*display));
    display->report_width = 1280;
    display->report_height = 720;
    display->widescreen = true;
    display->hi_def = true;
    display->refresh_rate = 60.0f;
    display->name = "16:9 (1280x720)";

#ifdef __XSDK__
    VIDEO_MODE mode;
    memset(&mode, 0, sizeof(mode));
    VdQueryVideoMode(&mode);
    if (mode.display_width && mode.display_height) {
        display->report_width = mode.display_width;
        display->report_height = mode.display_height;
        display->interlaced = mode.is_interlaced != 0;
        display->widescreen = mode.is_widescreen != 0;
        display->hi_def = mode.is_hi_def != 0;
        display->refresh_rate = mode.refresh_rate;
        display->video_standard = mode.video_standard;
    }
    /* Фронт-буфер ядра: в KERNEL-режиме он меньше (640x480 на проверявшейся консоли). */
    DISPLAY_INFO info;
    memset(&info, 0, sizeof(info));
    VdGetCurrentDisplayInformation(&info);
    if (info.front_buffer_width && info.front_buffer_width < display->report_width) {
        display->report_width = info.front_buffer_width;
        display->report_height = info.front_buffer_height ? info.front_buffer_height
                                                          : display->report_height;
    }
#endif

    unsigned offset_y = 0;
    const char *name = display->name;
    const unsigned height = height_for_aspect(g_choice, display->widescreen, &offset_y, &name);
    display->surface_width = 1280;
    display->surface_height = height;
    display->page_offset_y = g_choice == DISPLAY_ASPECT_16_10 ? offset_y : 0;
    display->name = name;

    if (g_choice == DISPLAY_ASPECT_AUTO) {
        /* подсказка по числам приставки — для строки в справке */
        if (display->report_width >= 1900)
            snprintf(display->report, sizeof(display->report), "%ux%u%s %.0fHz",
                     display->report_width, display->report_height,
                     display->interlaced ? " interlaced" : " progressive", display->refresh_rate);
        else if (display->report_width <= 800)
            snprintf(display->report, sizeof(display->report), "%ux%u kernel surface %.0fHz",
                     display->report_width, display->report_height, display->refresh_rate);
        else
            snprintf(display->report, sizeof(display->report), "%ux%u %s %.0fHz",
                     display->report_width, display->report_height,
                     display->widescreen ? "16:9" : "4:3", display->refresh_rate);
    } else {
        snprintf(display->report, sizeof(display->report), "%ux%u %s (выбрано вручную: %s)",
                 display->report_width, display->report_height,
                 display->interlaced ? "interlaced" : "progressive",
                 browser_display_choice_name(g_choice));
    }

    display->page_width = display->surface_width;
    display->page_height = display->surface_height > 2 * display->page_offset_y
        ? display->surface_height - 2 * display->page_offset_y : display->surface_height;
    browser_display_apply_surface(display, display->surface_width, display->surface_height);
}

void browser_display_apply_surface(struct browser_display *display, unsigned width, unsigned height)
{
    if (!display || !width || !height)
        return;
    display->surface_width = width;
    display->surface_height = height;

    /* Масштаб интерфейса: базовые числа сняты с 720 строк, поэтому пересчитываем
     * пропорционально — на 960/1024 строках HUD не должен ни уезжать, ни залезать
     * на страницу. */
    const unsigned scale_permille = (unsigned)((long long)height * 1000 / 720);
    display->margin = (unsigned)((30LL * scale_permille) / 1000);
    display->top = (unsigned)((188LL * scale_permille) / 1000);
    display->footer = (unsigned)((58LL * scale_permille) / 1000);
    display->brand_y = (unsigned)((26LL * scale_permille) / 1000);
    display->hud_y = (unsigned)((36LL * scale_permille) / 1000);
    display->tabs_y = (unsigned)((75LL * scale_permille) / 1000);
    display->toolbar_y = (unsigned)((120LL * scale_permille) / 1000);
    display->hud_line = (unsigned)((16LL * scale_permille) / 1000);
    display->status_y = (unsigned)((35LL * scale_permille) / 1000);
    display->rule_offset = (unsigned)((1LL * scale_permille) / 1000);
    display->text_scale = height >= 900 ? 2 : 1;

    /* страница — во весь экран; при 16:10 остаются чёрные полосы сверху/снизу,
     * но только если поверхность для этого достаточно высокая (4:3-буфер 960):
     * на 720 строках поля съели бы 22 % высоты, поэтому там — без полей. */
    if (browser_display_get_choice() == DISPLAY_ASPECT_16_10 && height < 960)
        display->page_offset_y = 0;
    display->page_width = width;
    display->edge_inset = g_edge_inset;
    display->page_height = height > 2 * display->page_offset_y ? height - 2 * display->page_offset_y : height;
}

void browser_display_describe(const struct browser_display *display, char *out, size_t capacity)
{
    if (!display || !out || !capacity)
        return;
    snprintf(out, capacity,
             "Приставка: %s; вывод: %ux%u; страница %ux%u%s; HUD scale=%u",
             display->report, display->surface_width, display->surface_height,
             display->page_width, display->page_height,
             display->page_offset_y ? " (поля 16:10)" : "",
             display->text_scale);
}
