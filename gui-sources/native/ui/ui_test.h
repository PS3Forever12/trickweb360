/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_UI_TEST_H
#define XB360_UI_TEST_H
#include <stdbool.h>

/* Stage 1: minimal Nuklear overlay. Toggled by the Back/View button. */
void ui_test_input(int cursor_x, int cursor_y, bool a_down);
void ui_test_draw_to_gpu(unsigned width, unsigned height);
void ui_test_close(void);

#endif
