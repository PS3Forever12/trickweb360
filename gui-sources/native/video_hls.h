/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_VIDEO_HLS_H
#define XB360_VIDEO_HLS_H

#include "transport.h"

bool browser_hls_playlist(const struct page *page);
/* Writes a conventional MP4 to a seekable file. Returns false on unsupported input. */
bool browser_hls_to_mp4(const struct page *playlist, const char *ca_file,
                        FILE *output, atomic_size_t *progress, char *error, size_t error_size);

#endif
