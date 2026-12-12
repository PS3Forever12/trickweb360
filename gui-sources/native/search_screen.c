/* SPDX-License-Identifier: GPL-2.0-only */
#include "search_screen.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "xsdk/log.h"
#include "xsdk/text.h"
#include "xsdk/xam.h"

enum { BUFFER_BYTES = 256, KEYBOARD_CHARS = 256 };
static const char *const labels[2] = {"Address (URL)", "Address (SEARCH)"};
static int cursor;
static bool search_mode, busy, has_result;
static char buffer[BUFFER_BYTES];
static pthread_t kb_thread;
static bool kb_thread_started;
static pthread_mutex_t kb_mutex = PTHREAD_MUTEX_INITIALIZER;

struct kb_job {
    bool search;
    char initial_utf8[BUFFER_BYTES];
    char out_utf8[BUFFER_BYTES];
    bool submitted, done;
};
static struct kb_job job;

static bool utf8_to_utf16(const char *src, uint16_t *dst, size_t dst_chars) {
    if (!src || !dst || !dst_chars) return false;
    size_t w = 0;
    const unsigned char *p = (const unsigned char *)src;
    while (*p) {
        uint32_t cp = 0;
        if (*p < 0x80) cp = *p++;
        else if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) { cp = ((uint32_t)(p[0] & 0x1F) << 6) | (uint32_t)(p[1] & 0x3F); p += 2; }
        else if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) { cp = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (uint32_t)(p[2] & 0x3F); p += 3; }
        else if ((*p & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) { cp = ((uint32_t)(p[0] & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) | ((uint32_t)(p[2] & 0x3F) << 6) | (uint32_t)(p[3] & 0x3F); p += 4; }
        else return false;
        if (cp <= 0xFFFF) {
            if (cp >= 0xD800 && cp <= 0xDFFF) return false;
            if (w + 2 > dst_chars) return false;
            dst[w++] = (uint16_t)cp;
        } else {
            if (w + 3 > dst_chars) return false;
            uint32_t v = cp - 0x10000;
            dst[w++] = (uint16_t)(0xD800 + (v >> 10));
            dst[w++] = (uint16_t)(0xDC00 + (v & 0x3FF));
        }
    }
    dst[w] = 0;
    return true;
}

static bool utf16_to_utf8(const uint16_t *entered, char *out, size_t capacity) {
    if (!entered || !out || !capacity) return false;
    size_t written = 0;
    for (size_t i = 0; entered[i]; ++i) {
        uint32_t code = entered[i];
        if (code < 32u || code == 127u) return false;
        if (code >= 0xD800 && code <= 0xDBFF) {
            uint16_t low = entered[++i];
            if (low < 0xDC00 || low > 0xDFFF) return false;
            code = 0x10000u + (((code - 0xD800u) << 10) | (low - 0xDC00u));
        } else if (code >= 0xDC00 && code <= 0xDFFF) return false;
        unsigned bytes = code < 0x80u ? 1u : code < 0x800u ? 2u : code < 0x10000u ? 3u : 4u;
        if (bytes >= capacity - written) return false;
        static const unsigned lead[] = {0, 0, 0xC0u, 0xE0u, 0xF0u};
        unsigned shift = 6u * (bytes - 1u);
        out[written++] = (char)(lead[bytes] | (code >> shift));
        while (shift) { shift -= 6u; out[written++] = (char)(0x80u | ((code >> shift) & 63u)); }
    }
    out[written] = 0;
    return true;
}

static void *native_keyboard_worker(void *arg) {
    (void)arg;
    pthread_mutex_lock(&kb_mutex);
    bool is_search = job.search;
    char initial_copy[BUFFER_BYTES];
    snprintf(initial_copy, sizeof(initial_copy), "%s", job.initial_utf8);
    pthread_mutex_unlock(&kb_mutex);

    uint16_t def_u16[KEYBOARD_CHARS] = {0}, out_u16[KEYBOARD_CHARS] = {0};
    const uint16_t title_url[] = {'W','e','b',' ','a','d','d','r','e','s','s',0};
    const uint16_t desc_url[]  = {'H','T','T','P',' ','o','r',' ','H','T','T','P','S',' ','a','d','d','r','e','s','s',0};
    const uint16_t title_srch[]= {'S','e','a','r','c','h',0};
    const uint16_t desc_srch[] = {'E','n','t','e','r',' ','s','e','a','r','c','h',' ','q','u','e','r','y',0};
    utf8_to_utf16(initial_copy, def_u16, KEYBOARD_CHARS);

    XAM_OVERLAPPED ov = {0};
    uint32_t st = xsdk_xam_keyboard(0, is_search ? title_srch : title_url, is_search ? desc_srch : desc_url,
                                    is_search ? NULL : def_u16, out_u16, KEYBOARD_CHARS, &ov);
    xsdk_log_write("search: xam_keyboard start status=0x%08X", (unsigned)st);
    if (st == ERROR_IO_PENDING) {
        for (;;) {
            st = xsdk_xam_wait(&ov, 25, NULL);
            if (st != ERROR_IO_INCOMPLETE) break;
        }
    }
    xsdk_log_write("search: xam_keyboard end status=0x%08X", (unsigned)st);

    char utf8_buf[BUFFER_BYTES] = {0};
    bool ok = (st == ERROR_SUCCESS) && out_u16[0] != 0 && utf16_to_utf8(out_u16, utf8_buf, sizeof(utf8_buf));
    pthread_mutex_lock(&kb_mutex);
    if (ok) { snprintf(job.out_utf8, sizeof(job.out_utf8), "%s", utf8_buf); job.submitted = true; }
    else { job.out_utf8[0] = 0; job.submitted = false; }
    job.done = true;
    pthread_mutex_unlock(&kb_mutex);
    return NULL;
}

static void join_finished_worker_if_any(void) {
    pthread_mutex_lock(&kb_mutex);
    bool is_done = job.done, is_sub = job.submitted;
    char res_copy[BUFFER_BYTES];
    snprintf(res_copy, sizeof(res_copy), "%s", job.out_utf8);
    if (is_done) { job.done = false; job.submitted = false; busy = false; }
    pthread_mutex_unlock(&kb_mutex);
    if (is_done) {
        if (kb_thread_started) { pthread_join(kb_thread, NULL); kb_thread_started = false; }
        if (is_sub && res_copy[0] != 0) {
            snprintf(buffer, sizeof(buffer), "%s", res_copy);
            has_result = true;
            xsdk_log_write("search: native keyboard accepted text=%s", buffer);
        } else {
            has_result = false;
            xsdk_log_write("search: native keyboard cancelled or empty");
        }
    }
}

void search_screen_activate(void) { join_finished_worker_if_any(); cursor = 0; search_mode = false; has_result = false; buffer[0] = 0; }
void search_screen_close(void) { join_finished_worker_if_any(); cursor = 0; has_result = false; buffer[0] = 0; }
void search_screen_move(int delta) { join_finished_worker_if_any(); if (!busy) cursor = (cursor + delta + 2) % 2; }
int search_screen_cursor(void) { return cursor; }
bool search_screen_is_editing(void) { join_finished_worker_if_any(); return busy; }
const char *search_screen_buffer(void) { join_finished_worker_if_any(); return buffer; }

void search_screen_open_keyboard(bool search) {
    join_finished_worker_if_any();
    if (busy) return;
    search_mode = search; has_result = false; busy = true;
    pthread_mutex_lock(&kb_mutex);
    job.search = search;
    snprintf(job.initial_utf8, sizeof(job.initial_utf8), "%s", search ? "" : buffer);
    job.out_utf8[0] = 0; job.submitted = false; job.done = false;
    pthread_mutex_unlock(&kb_mutex);
    xsdk_log_write("search: opening native xbox 360 keyboard (%s)", search ? "SEARCH" : "URL");
    if (pthread_create(&kb_thread, NULL, native_keyboard_worker, NULL) != 0) {
        busy = false;
        xsdk_log_write("search: failed to start native keyboard thread");
        return;
    }
    kb_thread_started = true;
}

void search_screen_keyboard_move(int dx, int dy) { (void)dx; (void)dy; join_finished_worker_if_any(); }
void search_screen_keyboard_char(void) { join_finished_worker_if_any(); }
void search_screen_keyboard_backspace(void) { join_finished_worker_if_any(); }
void search_screen_keyboard_cancel(void) { join_finished_worker_if_any(); }

static void url_encode(const char *text, char *out, size_t capacity) {
    static const char hex[] = "0123456789ABCDEF";
    size_t written = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        unsigned c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            if (written + 1 < capacity) out[written++] = (char)c;
        } else if (c == ' ') {
            if (written + 1 < capacity) out[written++] = '+';
        } else if (written + 3 < capacity) {
            out[written++] = '%'; out[written++] = hex[c >> 4]; out[written++] = hex[c & 15];
        }
    }
    out[written] = 0;
}

bool search_screen_keyboard_submit(char *out, size_t capacity) {
    join_finished_worker_if_any();
    if (busy || !has_result || !buffer[0] || !out || !capacity) return false;
    if (search_mode) {
        char encoded[1536];
        url_encode(buffer, encoded, sizeof(encoded));
        snprintf(out, capacity, "https://html.duckduckgo.com/html/?q=%s", encoded);
    } else {
        snprintf(out, capacity, "%s", buffer);
    }
    has_result = false;
    xsdk_log_write("search: submit url=%s", out);
    return out[0] != 0;
}

void search_screen_draw(unsigned width, unsigned height) {
    (void)width;
    join_finished_worker_if_any();
    const int x = 200, y = 200, step = 80;
    xsdk_text_draw(x, 80, 2, 0xFFE9EEF5, "Search");
    for (int i = 0; i < 2; ++i) {
        xsdk_text_draw(x, y + i * step, 2, (i == cursor) ? 0xFF0078D4u : 0xFFFFFFFFu, labels[i]);
    }
    if (busy) xsdk_text_draw(x, y + 2 * step + 16, 2, 0xFF66E3C4, "Xbox 360 system keyboard open...");
    else if (buffer[0]) {
        char line[320];
        snprintf(line, sizeof(line), "Last input: %s", buffer);
        xsdk_text_draw(x, y + 2 * step + 16, 1, 0xFFE9EEF5, line);
    }
    xsdk_text_draw(x, (int32_t)height - 35, 1, 0xFF9CAFC6, "D-pad/Left stick: select   A: Xbox keyboard   Back/B: home");
}