/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_DISPLAY_MODE_H
#define XB360_DISPLAY_MODE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Что приставка сообщает о своём выводе, и как браузер под это подстраивается.
 *
 * Xenos отдаёт на экран поверхность не больше 1280 px по ширине (eDRAM 2048 тайлов
 * 80x16, а xsdk проверил цели до 1280x1024 включительно: gpu_draw.c:70-75).  Больше
 * — делает масштабиром AVivo.  Поэтому «разрешение» для браузера = АСПЕКТ вывода,
 * а не числа из EDID: 1080p/1080i/480p дают одну и ту же поверхность 1280x720,
 * 4:3 — 1280x960, 16:10 — 1280x800 внутри 960 с полями.
 */
struct browser_display {
    /* ответ приставки */
    unsigned report_width, report_height;   /* VIDEO_MODE::display_width/height */
    bool interlaced;                        /* 1080i/480i */
    bool widescreen;                        /* 16:9 против 4:3 */
    bool hi_def;                            /* 480i — нет, 720p+ — да */
    float refresh_rate;
    unsigned video_standard;                /* VIDEO_MODE::video_standard */
    char report[96];                        /* человекочинимо: "1920x1080 progressive 16:9 60Hz" */

    /* что реально рисуем (берём у xsdk_present после открытия) */
    unsigned surface_width, surface_height;

    /* собственная поверхность без полей: то, чем заполняется экран */
    unsigned page_width, page_height;
    unsigned page_offset_y;                 /* чёрные полосы сверху при 16:10/5:4 */

    /* Поля под оверскан телевизора: края кадра обрезаются, и текст у рамки
     * уезжает за экран. 0 — как раньше; 16–24 px обычно достаточно. */
    unsigned edge_inset;

    /* метрики интерфейса, производные от поверхности — чтобы HUD не уезжал */
    unsigned margin, top, footer, hud_line, brand_y, hud_y, tabs_y, toolbar_y,
             status_y, rule_offset, text_scale;
    const char *name;                       /* "720p", "1080i", "4:3", "16:10", "VGA 1024x768" */
};

/* Опрашивает приставку (VdQueryVideoMode/VdGetCurrentDisplayInformation) и считает
 * всю производную геометрию.  surface_* заполняются после xsdk_present_open(). */
void browser_display_probe(struct browser_display *display);
/* Пересчёт page_* и метрик HUD под фактический размер поверхности. */
void browser_display_apply_surface(struct browser_display *display, unsigned width, unsigned height);
/* Строка для справки/лога: что показала приставка и что выбрал браузер. */
void browser_display_describe(const struct browser_display *display, char *out, size_t capacity);

/* Принудительный выбор аспекта (Y в справке): 0 = авто, 1 = 16:9, 2 = 4:3, 3 = 16:10, 4 = 5:4. */
enum display_aspect_choice {
    DISPLAY_ASPECT_AUTO = 0, DISPLAY_ASPECT_16_9, DISPLAY_ASPECT_4_3,
    DISPLAY_ASPECT_16_10, DISPLAY_ASPECT_5_4, DISPLAY_ASPECT_COUNT
};
/* Поля под оверскан телевизора, 0..48 px. Значение переживает probe/apply_surface. */
void browser_display_set_edge_inset(unsigned pixels);
unsigned browser_display_edge_inset(void);

void browser_display_set_choice(unsigned choice);
unsigned browser_display_get_choice(void);
const char *browser_display_choice_name(unsigned choice);

#endif
