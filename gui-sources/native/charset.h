/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_CHARSET_H
#define XB360_CHARSET_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Convert a HTML/CSS/JS text body to UTF-8 when its declared charset is
 * windows-1251/cp1251.  Returns NULL when no conversion is needed (the caller
 * keeps the original buffer).  On success returns a malloc'ed, NUL-terminated
 * buffer and writes the new length and detected charset name. */
char *charset_convert_to_utf8(const char *data, size_t size, const char *content_type,
                              size_t *out_size, char *detected, size_t detected_size);

#ifdef __cplusplus
}
#endif

#endif
