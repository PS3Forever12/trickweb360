/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MEDIA_SCREEN_H
#define MEDIA_SCREEN_H

#include <stdbool.h>
#include <stddef.h>

void media_screen_activate(void);
void media_screen_resume(void);
void media_screen_move(int delta);
int media_screen_select(void);
int media_screen_cursor(void);
bool media_screen_url(int index, char *out, size_t capacity);
const char *media_screen_name(int index);
bool media_screen_is_image(int index);
void media_screen_log(int index);
void media_screen_draw(unsigned width, unsigned height);

#endif
