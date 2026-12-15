/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_DEVICE_SCREEN_H
#define XB360_DEVICE_SCREEN_H
#include <stdbool.h>

/* A8: первый запуск — выбор накопителя для данных браузера. */
void device_screen_activate(void);
void device_screen_move(int delta);
int device_screen_select(void);
int device_screen_cursor(void);
void device_screen_draw(unsigned width, unsigned height);
#endif
