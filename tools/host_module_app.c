#include "form_submission.h"
#include "renderer.h"
#include "transport.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <lexbor/html/html.h>

const char *browser_ca_file(void) { return NULL; }

static void click_link(struct live_markup *page, const char *html, size_t size)
{
    lxb_html_document_t *doc = lxb_html_document_create();
    assert(doc && lxb_html_document_parse(doc, (const lxb_char_t *)html, size) == LXB_STATUS_OK);
    lxb_dom_element_t *root = lxb_dom_document_element(lxb_dom_interface_document(doc));
    lxb_dom_element_t *link = lxb_dom_element_by_id(root, (const lxb_char_t *)"native", 6);
    assert(link);
    bool canceled;
    assert(live_markup_click(page, form_control_node_id(lxb_dom_interface_node(link)), &canceled) && canceled);
    lxb_html_document_destroy(doc);
}

int main(int argc, char **argv)
{
    assert(argc == 2 && !transport_start());
    struct page source;
    char error[256];
    assert(!fetch_page(argv[1], NULL, &source, error, sizeof(error)) && source.status == 200);
    assert(source.size > 48 * 1024);
    struct live_markup *page = live_markup_open(source.body, source.size, NULL, NULL, source.effective_url);
    free_page(&source);
    assert(page);

    bool clicked = false, passed = false;
    for (unsigned i = 0; i < 500 && !passed; ++i) {
        if (live_markup_timer_due(page))
            live_markup_tick(page);
        size_t size;
        char *html = live_markup_snapshot(page, &size);
        assert(html);
        if (!clicked && strstr(html, ">READY</p>")) {
            click_link(page, html, size);
            clicked = true;
        }
        passed = clicked && strstr(html, ">PASS</p>") && strstr(html, ">Updated by Fetch</strong>");
        free(html);
        const struct timespec delay = {0, 10000000};
        nanosleep(&delay, NULL);
    }
    live_markup_close(page);
    transport_stop();
    assert(passed);
    puts("PASS: module entry, import maps, module CORS/MIME, redirect, 330 KB Fetch, live DOM and click");
}
