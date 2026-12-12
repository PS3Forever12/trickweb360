/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TRICK_FETCH_H
#define TRICK_FETCH_H
#include <stdbool.h>
#include "quickjs.h"

struct script_fetch;
struct script_fetch *script_fetch_open(JSContext *ctx, const char *document, const char *ca_file);
bool script_fetch_ready(const struct script_fetch *state);
void script_fetch_poll(struct script_fetch *state);
void script_fetch_close(struct script_fetch *state);
void script_fetch_shutdown(void);
#endif
