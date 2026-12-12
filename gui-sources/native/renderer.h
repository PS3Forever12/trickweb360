/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef IE360_RENDERER_H
#define IE360_RENDERER_H

#include <stddef.h>
#include <stdbool.h>

void render_html(const char *html, size_t length, char *out, size_t capacity);

enum { BROWSER_LINK_LIMIT = 32, BROWSER_URL_BYTES = 512, BROWSER_SPAN_LIMIT = 128 };
enum { FORM_HIDDEN_LIMIT = 4 };
struct form_field {
    char name[64];
    char value[128];
};
struct browser_form {
    char action[BROWSER_URL_BYTES];
    char name[64];
    size_t hidden_count;
    struct form_field hidden[FORM_HIDDEN_LIMIT];
};

struct browser_link_span { size_t start, end, link; };

struct browser_links {
    size_t count;
    char base_href[BROWSER_URL_BYTES];
    char href[BROWSER_LINK_LIMIT][BROWSER_URL_BYTES];
    struct browser_form form;
    size_t span_count;
    struct browser_link_span spans[BROWSER_SPAN_LIMIT];
};

void render_html_with_links(const char *html, size_t length, char *out, size_t capacity,
                            struct browser_links *links);

size_t render_search_results(const char *html, size_t length,
                             char *out, size_t capacity, struct browser_links *links);

typedef char *(*browser_resource_loader)(void *context, const char *href, size_t *size);
void render_html_with_styles(const char *html, size_t length, char *out, size_t capacity,
                             struct browser_links *links, browser_resource_loader styles, browser_resource_loader script_source,
                             void *context, bool scripts);

char *render_html_scripted_markup(const char *html, size_t length, size_t *written,
                                  browser_resource_loader load, void *context);

struct live_markup;
struct live_markup *live_markup_open(const char *html, size_t length, browser_resource_loader load, void *context, const char *address);
char *live_markup_snapshot(struct live_markup *page, size_t *written);
bool live_markup_timer_due(const struct live_markup *page);
bool live_markup_tick(struct live_markup *page);
bool live_markup_click_control(struct live_markup *page, const char *node_id, bool *edit);
bool live_markup_set_form_value(struct live_markup *page, const char *node_id, const char *value);
struct form_submission;
bool live_markup_submit(struct live_markup *page, const char *node_id, const char *document_url,
                        const char *base_href, struct form_submission *out, bool *changed, bool *missing_required);
bool live_markup_take_validation_hint(struct live_markup *page);
bool live_markup_form_changed(struct live_markup *page, const char *node_id);
bool live_markup_click(struct live_markup *page, const char *node_id, bool *canceled);
bool live_markup_link_url(struct live_markup *page, const char *node_id, const char *document,
                          const char *base_href, char *out, size_t capacity);
void live_markup_close(struct live_markup *page);

void render_html_test(const char *html, size_t length, char *out, size_t capacity);

#endif

