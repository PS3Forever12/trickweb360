/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TRICKWEB360_NETSURF_INET_H
#define TRICKWEB360_NETSURF_INET_H

#include <stdint.h>
#include <netinet/in.h>

#ifndef AF_INET6
/* Parser discriminator only. This does not enable IPv6 sockets on Xenon. */
#define AF_INET6 10
struct in6_addr {
    uint8_t s6_addr[16];
};
extern const struct in6_addr in6addr_any;
#endif

int trickweb360_inet_aton(const char *text, struct in_addr *address);
int trickweb360_inet_pton(int family, const char *text, void *address);

#endif
