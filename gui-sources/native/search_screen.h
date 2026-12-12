/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SEARCH_SCREEN_H
#define SEARCH_SCREEN_H

#include <stdbool.h>
#include <stddef.h>

void search_screen_activate(void);
void search_screen_close(void);
void search_screen_move(int delta);
int search_screen_cursor(void);
bool search_screen_is_editing(void);
const char *search_screen_buffer(void);
void search_screen_open_keyboard(bool search);
void search_screen_keyboard_move(int dx, int dy);
void search_screen_keyboard_char(void);
void search_screen_keyboard_backspace(void);
void search_screen_keyboard_cancel(void);
bool search_screen_keyboard_submit(char *out, size_t capacity);
void search_screen_draw(unsigned width, unsigned height);

#endif
