/* SPDX-License-Identifier: GPL-2.0-only */
#include "netsurf_inet.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    struct in_addr ipv4;
    struct in6_addr ipv6;
    assert(trickweb360_inet_aton("0.0.0.0", &ipv4) == 1);
    assert(trickweb360_inet_aton("127.0.0.1", &ipv4) == 1);
    assert(memcmp(&ipv4.s_addr, (uint8_t[]){127, 0, 0, 1}, 4) == 0);
    assert(trickweb360_inet_aton("255.255.255.255", &ipv4) == 1);
    assert(trickweb360_inet_aton("1.2.3", &ipv4) == 0);
    assert(trickweb360_inet_aton("256.1.1.1", &ipv4) == 0);
    assert(trickweb360_inet_aton("a.b.c.d", &ipv4) == 0);
    assert(trickweb360_inet_aton("", &ipv4) == 0);
    assert(trickweb360_inet_aton("1.2.3.4", &ipv4) == 1);
    assert(trickweb360_inet_pton(AF_INET, "203.0.113.7", &ipv4) == 1);
    assert(memcmp(&ipv4.s_addr, (uint8_t[]){203, 0, 113, 7}, 4) == 0);
    assert(trickweb360_inet_pton(AF_INET6, "::1", &ipv6) == 1);
    assert(memcmp(&ipv6, (uint8_t[16]){[15] = 1}, 16) == 0);
    assert(trickweb360_inet_pton(AF_INET6, "2001:db8::1", &ipv6) == 1);
    assert(memcmp(&ipv6, (uint8_t[16]){0x20, 1, 0x0d, 0xb8, [15] = 1}, 16) == 0);
    assert(trickweb360_inet_pton(AF_INET6, "::ffff:192.0.2.1", &ipv6) == 1);
    assert(memcmp(&ipv6, (uint8_t[16]){[10] = 255, 255, 192, 0, 2, 1}, 16) == 0);
    assert(trickweb360_inet_pton(AF_INET6, "1:2:3:4:5:6:7::8", &ipv6) == 0);
    assert(trickweb360_inet_pton(AF_INET6, "1::2::3", &ipv6) == 0);
    assert(trickweb360_inet_pton(AF_INET6, "garbage", &ipv6) == 0);
    puts("P1b inet: IPv4 and IPv6 parser cases OK");
}
