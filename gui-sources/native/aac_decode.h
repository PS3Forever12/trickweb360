/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_AAC_DECODE_H
#define XB360_AAC_DECODE_H
#include <stddef.h>

struct aac_decoder;
struct aac_decoder *aac_open(const unsigned char *config, size_t size);
int aac_decode(struct aac_decoder *decoder, const unsigned char *packet, size_t bytes,
               unsigned char *out, size_t capacity);
void aac_close(struct aac_decoder *decoder);
#endif
