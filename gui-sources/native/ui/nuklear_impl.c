/* SPDX-License-Identifier: GPL-2.0-only */
/* Test49: Nuklear implementation extracted from the excluded ui_main.c.
 * ui_test.c still uses Nuklear for its debug overlay, so the implementation
 * must stay in the build even though ui_main/ui_screens/ui_input/ui_render
 * are commented out in CMakeLists.txt. */
#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_IMPLEMENTATION
#include "nuklear.h"
