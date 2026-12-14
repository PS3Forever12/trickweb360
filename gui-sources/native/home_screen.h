/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef HOME_SCREEN_H
#define HOME_SCREEN_H

#include <stdbool.h>

typedef enum {
    HOME_MEDIA = 0,
    HOME_SEARCH = 1,
    HOME_SITE = 2,
    HOME_ITEM_COUNT = 3
} home_item_t;

void home_init(void);
void home_activate(void);
void home_deactivate(void);
void home_move(int delta);
home_item_t home_select(void);
bool home_is_active(void);
void home_draw(unsigned width, unsigned height);

#endif
