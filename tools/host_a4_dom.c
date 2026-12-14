/* SPDX-License-Identifier: GPL-2.0-only */
/* A4 host test: DOM API on tools/fixtures/p8/a4-dom.html via live_markup. */
#include "renderer.h"
#include "page_script.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int main(void)
{
    FILE *f = fopen("tools/fixtures/p8/a4-dom.html", "rb");
    if (!f) { puts("missing fixture"); return 2; }
    char html[16384];
    size_t size = fread(html, 1, sizeof(html) - 1, f);
    fclose(f);
    html[size] = 0;
    struct live_markup *page = live_markup_open(html, size, NULL, NULL, "http://127.0.0.1:8123/a4-dom.html");
    if (!page) { puts("live_markup_open failed"); return 3; }
    for (unsigned i = 0; i < 80; ++i) {
        const struct timespec delay = { .tv_nsec = 1000000 };
        nanosleep(&delay, NULL);
        if (live_markup_timer_due(page))
            live_markup_tick(page);
    }
    size_t written = 0;
    char *snapshot = live_markup_snapshot(page, &written);
    if (!snapshot) { puts("snapshot failed"); return 4; }
    fputs(snapshot, stdout);
    printf("\n");
    int ok = 0;
    const char *out = strstr(snapshot, "<pre id=\"out\"");
    const char *out_end = out ? strstr(out, "</pre>") : NULL;
    if (out && out_end) {
        const size_t out_len = (size_t)(out_end - out);
        char *text = malloc(out_len + 1);
        if (text) {
            memcpy(text, out, out_len);
            text[out_len] = 0;
            ok = strstr(text, "PASS 20/20") != NULL && strstr(text, "FAIL ") == NULL;
            free(text);
        }
    }
    printf("%s\n", ok ? "A4 DOM HOST OK" : "A4 DOM HOST FAILED");
    free(snapshot);
    live_markup_close(page);
    return ok ? 0 : 5;
}

const char *browser_ca_file(void) { return "/etc/ssl/certs/ca-certificates.crt"; }
