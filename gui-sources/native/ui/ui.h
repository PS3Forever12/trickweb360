/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_UI_H
#define XB360_UI_H
#include <stdbool.h>
#include <stdint.h>

enum { UI_WIDTH = 440, UI_HEIGHT = 180 };
struct ui_state {
    bool open, address_visible;
    unsigned selection;
    const char *status;
};
bool ui_input(struct ui_state *ui, uint16_t pressed, bool pointer, int x, int y);
void ui_about_draw(const struct ui_state *ui, unsigned width, unsigned height);
void ui_close(void);
const char *ui_export_log(void);
#endif
