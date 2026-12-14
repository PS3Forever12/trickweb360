/* SPDX-License-Identifier: GPL-2.0-only */
#include "netsurf_inet.h"

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

static bool parse_ipv4(const char *text, uint8_t bytes[4], bool strict)
{
    for (unsigned index = 0; index < 4; ++index) {
        const char *start = text;
        unsigned value = 0;
        while (*text >= '0' && *text <= '9') {
            value = value * 10 + (unsigned)(*text++ - '0');
            if (value > 255 || text - start > 3)
                return false;
        }
        if (text == start || (strict && text - start > 1 && *start == '0'))
            return false;
        bytes[index] = (uint8_t)value;
        if (index == 3)
            return *text == '\0';
        if (*text++ != '.')
            return false;
    }
    return false;
}

static int hex_digit(char value)
{
    if (value >= '0' && value <= '9')
        return value - '0';
    if (value >= 'A' && value <= 'F')
        return value - 'A' + 10;
    if (value >= 'a' && value <= 'f')
        return value - 'a' + 10;
    return -1;
}

static bool parse_ipv6(const char *text, uint8_t bytes[16])
{
    size_t used = 0;
    size_t compressed = 16;

    if (*text == ':') {
        if (text[1] != ':')
            return false;
        compressed = 0;
        text += 2;
    }

    while (*text) {
        const char *start = text;
        unsigned value = 0;
        int digit;
        while ((digit = hex_digit(*text)) >= 0) {
            if (text - start == 4)
                return false;
            value = value * 16 + (unsigned)digit;
            ++text;
        }
        if (*text == '.') {
            if (used > 12 || !parse_ipv4(start, bytes + used, true))
                return false;
            used += 4;
            break;
        }
        if (text == start || used > 14)
            return false;
        bytes[used++] = (uint8_t)(value >> 8);
        bytes[used++] = (uint8_t)value;

        if (!*text)
            break;
        if (*text++ != ':')
            return false;
        if (*text == ':') {
            if (compressed != 16)
                return false;
            compressed = used;
            ++text;
        } else if (!*text) {
            return false;
        }
    }

    if (compressed == 16)
        return used == 16;
    if (used == 16)
        return false;

    const size_t gap = 16 - used;
    memmove(bytes + compressed + gap, bytes + compressed, used - compressed);
    memset(bytes + compressed, 0, gap);
    return true;
}

int trickweb360_inet_aton(const char *text, struct in_addr *address)
{
    uint8_t bytes[4];
    if (!parse_ipv4(text, bytes, false))
        return 0;
    memcpy(&address->s_addr, bytes, sizeof(bytes));
    return 1;
}

int trickweb360_inet_pton(int family, const char *text, void *address)
{
    uint8_t bytes[16];
    switch (family) {
    case AF_INET:
        if (!parse_ipv4(text, bytes, true))
            return 0;
        memcpy(address, bytes, 4);
        return 1;
    case AF_INET6:
        if (!parse_ipv6(text, bytes))
            return 0;
        memcpy(address, bytes, 16);
        return 1;
    default:
        errno = EAFNOSUPPORT;
        return -1;
    }
}
