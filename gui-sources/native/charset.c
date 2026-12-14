/* SPDX-License-Identifier: GPL-2.0-only */
#include "charset.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Legacy single-byte Cyrillic pages.  Xbox has no iconv, so the mappings are
 * compiled in.  0x00..0x7F is ASCII in all of them. */

static const uint16_t cp1251_high[128] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021,
    0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
    0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x0098, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
    0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7,
    0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
    0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7,
    0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457,
    0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417,
    0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F,
    0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427,
    0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F,
    0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437,
    0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E, 0x043F,
    0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447,
    0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F
};

static const uint16_t koi8r_high[128] = {
    0x2500, 0x2502, 0x250C, 0x2510, 0x2514, 0x2518, 0x251C, 0x2524,
    0x252C, 0x2534, 0x253C, 0x2580, 0x2584, 0x2588, 0x258C, 0x2590,
    0x2591, 0x2592, 0x2593, 0x2320, 0x25A0, 0x2219, 0x221A, 0x2248,
    0x2264, 0x2265, 0x00A0, 0x2321, 0x00B0, 0x00B2, 0x00B7, 0x00F7,
    0x2550, 0x2551, 0x2552, 0x0451, 0x2553, 0x2554, 0x2555, 0x2556,
    0x2557, 0x2558, 0x2559, 0x255A, 0x255B, 0x255C, 0x255D, 0x255E,
    0x255F, 0x2560, 0x2561, 0x0401, 0x2562, 0x2563, 0x2564, 0x2565,
    0x2566, 0x2567, 0x2568, 0x2569, 0x256A, 0x256B, 0x256C, 0x00A9,
    0x044E, 0x0430, 0x0431, 0x0446, 0x0434, 0x0435, 0x0444, 0x0433,
    0x0445, 0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E,
    0x043F, 0x044F, 0x0440, 0x0441, 0x0442, 0x0443, 0x0436, 0x0432,
    0x044C, 0x044B, 0x0437, 0x0448, 0x044D, 0x0449, 0x0447, 0x044A,
    0x042E, 0x0410, 0x0411, 0x0426, 0x0414, 0x0415, 0x0424, 0x0413,
    0x0425, 0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E,
    0x041F, 0x042F, 0x0420, 0x0421, 0x0422, 0x0423, 0x0416, 0x0412,
    0x042C, 0x042B, 0x0417, 0x0428, 0x042D, 0x0429, 0x0427, 0x042A
};

/* windows-1252 punctuation in 0x80..0x9F; everything else equals Latin-1. */
static const uint16_t win1252_high[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
};

enum charset_kind {
    CHARSET_UTF8,
    CHARSET_CP1251,
    CHARSET_KOI8R,
    CHARSET_LATIN
};

static size_t emit_utf8(uint32_t code, char *out)
{
    if (code < 0x80) {
        out[0] = (char)code;
        return 1;
    }
    if (code < 0x800) {
        out[0] = (char)(0xC0 | (code >> 6));
        out[1] = (char)(0x80 | (code & 0x3F));
        return 2;
    }
    out[0] = (char)(0xE0 | (code >> 12));
    out[1] = (char)(0x80 | ((code >> 6) & 0x3F));
    out[2] = (char)(0x80 | (code & 0x3F));
    return 3;
}

static bool ascii_is(const char *text, const char *a, const char *b, const char *c, const char *d)
{
    return (a && !strcasecmp(text, a)) || (b && !strcasecmp(text, b)) ||
           (c && !strcasecmp(text, c)) || (d && !strcasecmp(text, d));
}

static enum charset_kind classify(const char *name)
{
    char normalized[32];
    size_t length = 0;
    while (*name == ' ' || *name == '\t' || *name == '"' || *name == '\'')
        ++name;
    while (*name && *name != ';' && *name != '"' && *name != '\'' &&
           *name != '>' && *name != ' ' && *name != '\t' && length + 1 < sizeof(normalized)) {
        char c = *name++;
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        normalized[length++] = c;
    }
    normalized[length] = 0;
    if (!length || ascii_is(normalized, "utf-8", "utf8", "us-ascii", "ascii"))
        return CHARSET_UTF8;
    if (ascii_is(normalized, "windows-1251", "cp1251", "x-cp1251", "win-1251"))
        return CHARSET_CP1251;
    if (ascii_is(normalized, "koi8-r", "koi8r", "koi8", "koi8-u"))
        return CHARSET_KOI8R;
    if (ascii_is(normalized, "iso-8859-1", "latin1", "latin-1", "windows-1252"))
        return CHARSET_LATIN;
    if (ascii_is(normalized, "cp1252", "x-cp1252", NULL, NULL))
        return CHARSET_LATIN;
    /* Unknown encoding: do not guess, keep the bytes untouched. */
    return CHARSET_UTF8;
}

static const char *kind_name(enum charset_kind kind)
{
    switch (kind) {
    case CHARSET_CP1251: return "windows-1251";
    case CHARSET_KOI8R:  return "koi8-r";
    case CHARSET_LATIN:  return "windows-1252";
    default:             return "utf-8";
    }
}

/* Find "charset=" inside a Content-Type header or inside the first bytes of
 * the document (<meta charset> and <meta http-equiv=Content-Type> both work). */
static bool find_charset(const char *data, size_t size, char *out, size_t capacity)
{
    size_t limit = size < 4096 ? size : 4096;
    for (size_t i = 0; i + 8 <= limit; ++i) {
        if (strncasecmp(data + i, "charset", 7) != 0)
            continue;
        size_t j = i + 7;
        while (j < limit && (data[j] == ' ' || data[j] == '\t'))
            ++j;
        if (j >= limit || data[j] != '=')
            continue;
        ++j;
        while (j < limit && (data[j] == ' ' || data[j] == '\t'))
            ++j;
        if (j < limit && (data[j] == '"' || data[j] == '\''))
            ++j;
        size_t start = j;
        while (j < limit && data[j] != ';' && data[j] != '>' && data[j] != '\r' &&
               data[j] != '\n' && data[j] != '\t' && data[j] != ' ' &&
               data[j] != '"' && data[j] != '\'')
            ++j;
        if (j > start && j - start < capacity) {
            memcpy(out, data + start, j - start);
            out[j - start] = 0;
            return true;
        }
    }
    return false;
}

/* Rewrite the declared charset to utf-8 in place.  The value is padded with
 * spaces when the new name is shorter, keeping all offsets valid. */
static void rewrite_meta_charset(char *data, size_t size)
{
    for (size_t i = 0; i + 6 < size; ++i) {
        if (data[i] != '<')
            continue;
        size_t tag = i + 1;
        if (tag + 4 > size || strncasecmp(data + tag, "meta", 4) != 0)
            continue;
        size_t end = tag;
        while (end < size && data[end] != '>')
            ++end;
        for (size_t j = tag; j + 7 < end; ++j) {
            if (strncasecmp(data + j, "charset", 7) != 0)
                continue;
            size_t k = j + 7;
            while (k < end && (data[k] == ' ' || data[k] == '\t'))
                ++k;
            if (k >= end || data[k] != '=')
                continue;
            ++k;
            while (k < end && (data[k] == ' ' || data[k] == '\t'))
                ++k;
            if (k < end && (data[k] == '"' || data[k] == '\''))
                ++k;
            size_t value = k;
            while (k < end && data[k] != ';' && data[k] != '>' &&
                   data[k] != ' ' && data[k] != '\t' && data[k] != '\r' &&
                   data[k] != '\n' && data[k] != '"' && data[k] != '\'')
                ++k;
            size_t length = k - value;
            if (length < 5)
                continue;
            memcpy(data + value, "utf-8", 5);
            for (size_t p = value + 5; p < value + length; ++p)
                data[p] = ' ';
            j = k;
        }
        i = end;
    }
}

char *charset_convert_to_utf8(const char *data, size_t size, const char *content_type,
                              size_t *out_size, char *detected, size_t detected_size)
{
    if (detected && detected_size)
        detected[0] = 0;
    if (!data || !size || !out_size)
        return NULL;

    char name[32] = "";
    bool found = content_type && find_charset(content_type, strlen(content_type), name, sizeof(name));
    if (!found) {
        /* No charset in the HTTP header: fall back to <meta charset> /
         * <meta http-equiv="Content-Type"> in the first 4 KB. */
        found = find_charset(data, size, name, sizeof(name));
    }
    if (!found)
        return NULL;

    enum charset_kind kind = classify(name);
    if (detected && detected_size) {
        const char *label = kind_name(kind);
        size_t length = strlen(label);
        if (length >= detected_size)
            length = detected_size - 1;
        memcpy(detected, label, length);
        detected[length] = 0;
    }
    if (kind == CHARSET_UTF8)
        return NULL;

    char *converted = malloc(size * 2 + 1);
    if (!converted)
        return NULL;
    size_t written = 0;
    for (size_t i = 0; i < size; ++i) {
        unsigned char byte = (unsigned char)data[i];
        uint32_t code = byte;
        if (byte >= 0x80) {
            switch (kind) {
            case CHARSET_CP1251:
                code = cp1251_high[byte - 0x80];
                break;
            case CHARSET_KOI8R:
                code = koi8r_high[byte - 0x80];
                break;
            case CHARSET_LATIN:
                code = byte >= 0x80 && byte < 0xA0 ? win1252_high[byte - 0x80] : byte;
                break;
            default:
                code = byte;
                break;
            }
        }
        written += emit_utf8(code, converted + written);
    }
    converted[written] = 0;
    rewrite_meta_charset(converted, written);
    *out_size = written;
    return converted;
}
