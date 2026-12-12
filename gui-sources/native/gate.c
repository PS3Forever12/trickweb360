/* SPDX-License-Identifier: GPL-2.0-only */
#include "gate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "mbedtls/sha256.h"

/* Sites such as pspx.ru answer the first request for a directory URL with a
 * 401 "Security Check" document: a Cloudflare-style box that runs a
 * proof-of-work in JavaScript and only then posts the answer back.  A text
 * browser cannot run that script, so the helpers here recognise the box and
 * transport_gate_solve() replays the same three requests the script makes. */

enum { GATE_NONCE_LIMIT = 20000000, GATE_SEARCH_TIMEOUT_MS = 30000 };

static const char *const gate_markers[] = {
    "_gate_init", "_gate_challenge", "security check", "browser verification",
    "humansign", "please enable javascript", "anomaly.js", "challenge-form",
    "verify you are human", "unusual traffic", "are you a robot"
};

static bool body_has(const char *body, size_t size, const char *needle)
{
    size_t length = strlen(needle);
    if (!body || size <= length)
        return false;
    for (size_t i = 0; i + length <= size; ++i)
        if (!strncasecmp(body + i, needle, length))
            return true;
    return false;
}

bool gate_page_needs_js(const char *body, size_t size, long status)
{
    if (!body || !size)
        return false;
    for (size_t i = 0; i < sizeof(gate_markers) / sizeof(*gate_markers); ++i)
        if (body_has(body, size, gate_markers[i]))
            return true;
    /* A 401/403 page that only asks to turn JavaScript on. */
    if ((status == 401 || status == 403) &&
        (body_has(body, size, "javascript") || body_has(body, size, "verif")))
        return true;
    return false;
}

bool gate_page_is_pow(const char *body, size_t size)
{
    return body_has(body, size, "_gate_init") || body_has(body, size, "_gate_challenge");
}

int gate_origin(const char *url, char *out, size_t capacity)
{
    if (!url || !out || capacity < 8)
        return 1;
    const char *scheme = strstr(url, "://");
    if (!scheme)
        return 1;
    size_t head = (size_t)(scheme + 3 - url);
    if (head + 1 >= capacity)
        return 1;
    size_t end = head;
    while (end < strlen(url) && url[end] != '/' && url[end] != '?' && url[end] != '#')
        ++end;
    if (end <= head)
        return 1;
    if (end + 1 >= capacity)
        end = capacity - 1;
    memcpy(out, url, end);
    out[end] = 0;
    return 0;
}

bool gate_json_text(const char *json, size_t size, const char *field, char *out, size_t capacity)
{
    if (!json || !size || !field || !out || capacity < 2)
        return false;
    char key[GATE_FIELD_MAX];
    snprintf(key, sizeof(key), "\"%s\"", field);
    size_t key_length = strlen(key);
    out[0] = 0;
    if (key_length + 2 >= size)
        return false;
    const char *start = NULL;
    for (size_t i = 0; i + key_length <= size; ++i)
        if (!memcmp(json + i, key, key_length)) {
            start = json + i + key_length;
            break;
        }
    if (!start)
        return false;
    const char *end = json + size;
    while (start < end && (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n'))
        ++start;
    if (start >= end || *start != ':')
        return false;
    ++start;
    while (start < end && (*start == ' ' || *start == '\t'))
        ++start;
    if (start >= end)
        return false;
    char quote = 0;
    if (*start == '"' || *start == '\'')
        quote = *start++;
    size_t written = 0;
    while (start < end && written + 1 < capacity) {
        char c = *start++;
        if (quote ? (c == quote) : (c == ',' || c == '}' || c == ']' || c == ' ' ||
                                   c == '\r' || c == '\n' || c == '\t'))
            break;
        if (c == '\\' && start < end)
            c = *start++;
        out[written++] = c;
    }
    out[written] = 0;
    return written > 0;
}

static bool sha256_starts_with_zeros(const char *text, const char *zeros)
{
    unsigned char digest[32];
    char hex[65];
    static const char nibble[] = "0123456789abcdef";
    if (mbedtls_sha256((const unsigned char *)text, strlen(text), digest, 0) != 0)
        return false;
    for (int i = 0; i < 32; ++i) {
        hex[i * 2] = nibble[digest[i] >> 4];
        hex[i * 2 + 1] = nibble[digest[i] & 15];
    }
    hex[64] = 0;
    size_t length = strlen(zeros);
    return length <= 64 && !memcmp(hex, zeros, length);
}

unsigned long long gate_now_ms(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return 0;
    return (unsigned long long)time.tv_sec * 1000 + (unsigned long long)time.tv_nsec / 1000000;
}

void gate_pause_ms(unsigned long long milliseconds)
{
    while (milliseconds) {
        struct timespec wait_time;
        wait_time.tv_sec = (time_t)(milliseconds / 1000);
        wait_time.tv_nsec = (long)(milliseconds % 1000) * 1000000L;
        struct timespec rest = {0, 0};
        if (nanosleep(&wait_time, &rest) != 0)
            return;
        milliseconds = (unsigned long long)rest.tv_sec * 1000 +
                       (unsigned long long)rest.tv_nsec / 1000000;
    }
}

bool gate_find_nonce(const char *token, char *out, size_t capacity)
{
    static const char zeros[] = "0000";
    char input[GATE_FIELD_MAX + 32];
    if (!token || !out || capacity < 4)
        return false;
    size_t base = strlen(token);
    if (base + sizeof(zeros) >= sizeof(input))
        return false;
    memcpy(input, token, base);
    input[base] = ':';
    unsigned long long started = gate_now_ms();
    for (unsigned long long nonce = 0; nonce < GATE_NONCE_LIMIT; ++nonce) {
        snprintf(input + base + 1, sizeof(input) - base - 1, "%llu", nonce);
        if (sha256_starts_with_zeros(input, zeros)) {
            snprintf(out, capacity, "%llu", nonce);
            return true;
        }
        if ((nonce & 0xFFFF) == 0 && gate_now_ms() - started > GATE_SEARCH_TIMEOUT_MS)
            return false;
    }
    return false;
}
