/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef XB360_HTML_PREPROCESS_H
#define XB360_HTML_PREPROCESS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    HTML_PREPASS_PREFETCH = 96,
    HTML_PREPASS_LINKS = 8,
    HTML_PREPASS_URL = 384
};

struct html_prepass {
    char *html;
    size_t size;
    unsigned nodes;
    unsigned images;
    /* Test69: сколько мусора вырезано из разметки до парсинга. */
    size_t pruned_bytes;
    unsigned pruned_scripts;
    unsigned pruned_attrs;
    unsigned pruned_comments;
    unsigned lazy_fixed;
    unsigned srcset_fixed;
    char prefetch[HTML_PREPASS_PREFETCH][HTML_PREPASS_URL];
    unsigned prefetch_count;
    /* Stylesheet hrefs so the caller can also warm the images referenced by
     * their url(...) rules. */
    char links[HTML_PREPASS_LINKS][HTML_PREPASS_URL];
    unsigned link_count;
    /* 1 when html/size hold the rewritten document, 0 when the serialized
     * result did not fit the budget and the caller must keep its own bytes. */
    int rewritten;
};

/* Rewrites srcset/lazy-load attributes into plain src so litehtml can use them.
 * Returns 0 on success and fills prepass; returns non-zero when the input should
 * be used unchanged. */
int html_preprocess(const char *html, size_t length, size_t limit, struct html_prepass *prepass);
void html_preprocess_free(struct html_prepass *prepass);

#ifdef __cplusplus
}
#endif

#endif
