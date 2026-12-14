// SPDX-License-Identifier: GPL-2.0-only
#ifndef TRICKWEB_NETSURF_HTTP_BRIDGE_H
#define TRICKWEB_NETSURF_HTTP_BRIDGE_H
#include "utils/errors.h"

nserror netsurf_http_open(const char *ca_file);
struct nsurl;
void netsurf_http_main_document(struct nsurl *url);
void netsurf_http_close(void);
unsigned netsurf_http_pending(void);

#endif
