/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TRICK_P7_TRACE_H
#define TRICK_P7_TRACE_H

#include <stdbool.h>
#include <stddef.h>

#define P7_MASK_CACHE_MAX (8u * 1024u * 1024u)

extern bool p7_clip_skip;
extern bool p7_mask_cache;
extern bool p7_trace_draws;
extern size_t p7_mask_cache_limit;
void p7_trace(const char *format, ...);

#endif
