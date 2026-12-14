/* SPDX-License-Identifier: GPL-2.0-only */
#include "renderer.h"
#include "page_script.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void check_live(const char *html, const char *expected)
{
    struct live_markup *page = live_markup_open(html, strlen(html), NULL, NULL, "http://127.0.0.1/");
    assert(page);
    size_t size;
    char *snapshot = live_markup_snapshot(page, &size);
    assert(snapshot && size && strstr(snapshot, expected));
    free(snapshot);
    live_markup_close(page);
}

static void self_test(void)
{
    FILE *f = fopen("tools/fixtures/p8/self-test.html", "rb");
    assert(f);
    char html[16384];
    size_t size = fread(html, 1, sizeof(html), f);
    assert(feof(f));
    fclose(f);
    struct live_markup *page = live_markup_open(html, size, NULL, NULL,
                                                "http://127.0.0.1:8123/self-test.html?q=1#h");
    assert(page);
    char *snapshot = live_markup_snapshot(page, &size);
    assert(snapshot && !strstr(snapshot, "PASS 16/16"));
    free(snapshot);
    assert(live_markup_timer_due(page));
    live_markup_tick(page);
    for (unsigned i = 0; i < 50; ++i) {
        const struct timespec delay = { .tv_nsec = 1000000 };
        nanosleep(&delay, NULL);
        if (live_markup_timer_due(page))
            live_markup_tick(page);
    }
    snapshot = live_markup_snapshot(page, &size);
    assert(snapshot);
    puts(snapshot);
    assert(strstr(snapshot, "PASS 16/16") && !strstr(snapshot, "\nFAIL "));
    free(snapshot);
    assert(!live_markup_timer_due(page));
    live_markup_close(page);
}
int main(void)
{
    const char *plain = "<!doctype html><p id='a'>Plain unchanged</p>";
    check_live("<!doctype html><p id='a'>Before</p><script>document.getElementById('a').innerHTML='<b>Audit mutation</b>';</script>",
               "<b>Audit mutation</b>");
    assert(!live_markup_open(plain, strlen(plain), NULL, NULL, "http://127.0.0.1/"));
    check_live("<!doctype html><p id='a'>Before</p><script>throw new Error('test');</script><script>document.getElementById('a').innerHTML='<b>After exception</b>';</script>",
               "<b>After exception</b>");
    check_live("<!doctype html><p id='a'>Loop fallback</p><script>while(true){}</script>", "Loop fallback");
    self_test();
    puts("P8 host compat OK");
}

const char *browser_ca_file(void) { return "/etc/ssl/certs/ca-certificates.crt"; }
