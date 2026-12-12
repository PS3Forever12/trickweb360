/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SITE_SCREEN_H
#define SITE_SCREEN_H

#include <stdbool.h>
#include <stddef.h>

void site_screen_activate(void);
void site_screen_move(int delta);
int site_screen_select(void);
int site_screen_cursor(void);
bool site_screen_url(int index, char *out, size_t capacity);
void site_screen_draw(unsigned width, unsigned height);

#endif
