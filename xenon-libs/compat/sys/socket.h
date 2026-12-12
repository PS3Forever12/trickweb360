/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TRICKWEB360_NETSURF_COMPAT_SYS_SOCKET_H
#define TRICKWEB360_NETSURF_COMPAT_SYS_SOCKET_H

#include <stdint.h>

typedef unsigned int socklen_t;
typedef uint32_t in_addr_t;

struct sockaddr {
    unsigned short sa_family;
    char sa_data[14];
};

struct in_addr {
    in_addr_t s_addr;
};

#endif
