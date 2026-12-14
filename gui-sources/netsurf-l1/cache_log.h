// SPDX-License-Identifier: GPL-2.0-only
#ifndef NETSURF_L1_CACHE_LOG_H
#define NETSURF_L1_CACHE_LOG_H

#include <stdint.h>
#include <string.h>

/* A stable query identifier without leaking query values into the log. */
static inline void netsurf_query_log(const char *url, int *has_query, char label[9])
{
    const char *query = url + strcspn(url, "?#");
    *has_query = *query == '?';
    if (!*has_query) {
        label[0] = '-';
        label[1] = '\0';
        return;
    }
    uint32_t hash = UINT32_C(2166136261);
    for (++query; *query && *query != '#'; ++query) {
        hash ^= (unsigned char)*query;
        hash *= UINT32_C(16777619);
    }
    for (unsigned i = 0; i < 8; ++i)
        label[i] = "0123456789abcdef"[(hash >> (28 - i * 4)) & 15];
    label[8] = '\0';
}

#endif
