#include "page_script.h"
#include "transport.h"
#include "fetch.h"
#include "form_submission.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <lexbor/html/html.h>
const char *browser_ca_file(void) { return NULL; }

int main(int argc, char **argv)
{
    assert(argc == 3 && transport_start() == 0);
    FILE *f = fopen(argv[2], "rb");
    assert(f);
    char html[8192];
    size_t size = fread(html, 1, sizeof(html), f);
    assert(size < sizeof(html));
    fclose(f);
    lxb_html_document_t *doc = lxb_html_document_create();
    assert(lxb_html_document_parse(doc, (const lxb_char_t *)html, size) == LXB_STATUS_OK);
    struct script_run *run = browser_script_start(doc, NULL, NULL, argv[1]);
    assert(run);
    lxb_dom_document_t *dom = lxb_dom_interface_document(doc);
    lxb_dom_element_t *p = lxb_dom_element_by_id(lxb_dom_document_element(dom), (const lxb_char_t *)"status", 6);
    int ok = 0;
    bool clicked = false;
    for (int i = 0; i < 500; ++i) {
        if (browser_script_timer_due(run))
            browser_script_tick(run);
        size_t n = 0;
        lxb_char_t *text = lxb_dom_node_text_content(lxb_dom_interface_node(p), &n);
        if (text && n && (n != 7 || memcmp(text, "pending", 7))) {
            printf("%.*s\n", (int)n, text);
            ok = n == 4 && !memcmp(text, "PASS", 4);
        }
        if (text)
            lxb_dom_document_destroy_text(dom, text);
        if (ok && !clicked) {
            lxb_dom_element_t *link = lxb_dom_element_by_id(lxb_dom_document_element(dom),
                                                           (const lxb_char_t *)"native", 6);
            bool canceled = false;
            const char *id = link ? form_control_node_id(lxb_dom_interface_node(link)) : NULL;
            assert(id && browser_script_click(run, id, &canceled) && canceled);
            clicked = true;
            ok = 0;
        } else if (ok) {
            break;
        }
        struct timespec delay = {0, 10000000};
        nanosleep(&delay, NULL);
    }
    browser_script_close(run);
    lxb_html_document_destroy(doc);
    script_fetch_shutdown();
    transport_stop();
    return ok ? 0 : 1;
}
