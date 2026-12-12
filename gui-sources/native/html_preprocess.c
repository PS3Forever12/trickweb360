/* SPDX-License-Identifier: GPL-2.0-only */
#include "html_preprocess.h"
#include "markup_prune.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <lexbor/dom/interfaces/element.h>
#include <lexbor/dom/interfaces/node.h>
#include <lexbor/html/html.h>
#include <lexbor/html/serialize.h>

struct out_buffer {
    char *data;
    size_t size;
    size_t capacity;
    size_t limit;
    bool failed;
};

static lxb_status_t append_output(const lxb_char_t *data, size_t length, void *context)
{
    struct out_buffer *buffer = context;
    if (buffer->failed)
        return LXB_STATUS_ERROR;
    if (length > buffer->limit - buffer->size) {
        buffer->failed = true;
        return LXB_STATUS_ERROR;
    }
    if (buffer->size + length + 1 > buffer->capacity) {
        size_t capacity = buffer->capacity ? buffer->capacity : 4096;
        while (capacity < buffer->size + length + 1 && capacity < buffer->limit + 1)
            capacity *= 2;
        if (capacity > buffer->limit + 1)
            capacity = buffer->limit + 1;
        char *data_new = realloc(buffer->data, capacity);
        if (!data_new) {
            buffer->failed = true;
            return LXB_STATUS_ERROR_MEMORY_ALLOCATION;
        }
        buffer->data = data_new;
        buffer->capacity = capacity;
    }
    memcpy(buffer->data + buffer->size, data, length);
    buffer->size += length;
    buffer->data[buffer->size] = 0;
    return LXB_STATUS_OK;
}

static bool read_attribute(lxb_dom_element_t *element, const char *name, char *out, size_t capacity)
{
    size_t length = 0;
    const lxb_char_t *value = lxb_dom_element_get_attribute(
        element, (const lxb_char_t *)name, strlen(name), &length);
    if (!value || !length || length >= capacity || memchr(value, 0, length))
        return false;
    memcpy(out, value, length);
    out[length] = 0;
    return true;
}

static void remove_attribute(lxb_dom_element_t *element, const char *name)
{
    lxb_dom_element_remove_attribute(element, (const lxb_char_t *)name, strlen(name));
}

static bool contains_nocase(const char *text, const char *needle)
{
    size_t length = strlen(needle);
    if (!length)
        return true;
    for (; *text; ++text)
        if (!strncasecmp(text, needle, length))
            return true;
    return false;
}

static bool placeholder_source(const char *url)
{
    if (!url || !*url)
        return true;
    if (!strncasecmp(url, "about:", 6) || !strncasecmp(url, "javascript:", 11))
        return true;
    if (!strncasecmp(url, "data:", 5)) {
        /* The 1x1 transparent GIF / PNG data URIs used by lazy loaders. */
        return strstr(url, "R0lGODlhAQAB") != NULL ||
               strstr(url, "iVBORw0KGgoAAAANSUhEUgAAAAEAAAAB") != NULL;
    }
    static const char *markers[] = {
        "blank.gif", "spacer.gif", "transparent.gif", "pixel.gif", "1x1.",
        "placeholder", "lazy.gif", "loading.gif", "grey.gif", "gray.gif"
    };
    for (size_t i = 0; i < sizeof(markers) / sizeof(*markers); ++i)
        if (contains_nocase(url, markers[i]))
            return true;
    return false;
}

/* Pick a candidate from srcset for a 1x viewport: smallest candidate at least
 * as dense as 1x, otherwise the lightest candidate. */
static bool pick_srcset(const char *srcset, char *out, size_t capacity)
{
    const char *cursor = srcset;
    const char *best = NULL;
    size_t best_length = 0;
    double best_score = 1e18;
    const char *fallback = NULL;
    size_t fallback_length = 0;
    double fallback_score = 1e18;

    while (*cursor) {
        while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' ||
               *cursor == '\n' || *cursor == '\f' || *cursor == ',')
            ++cursor;
        if (!*cursor)
            break;
        const char *url = cursor;
        while (*cursor && !isspace((unsigned char)*cursor) && *cursor != ',')
            ++cursor;
        size_t length = (size_t)(cursor - url);
        double score = 1000.0;
        while (*cursor == ' ' || *cursor == '\t')
            ++cursor;
        if (*cursor && *cursor != ',') {
            char *end = NULL;
            double value = strtod(cursor, &end);
            if (end && end != cursor) {
                score = (*end == 'w' || *end == 'W') ? value : value * 1000.0;
                cursor = end;
                while (*cursor && *cursor != ',')
                    ++cursor;
            }
        }
        if (length && length < capacity && length < 2048 && length < 32768) {
            if (score < fallback_score) {
                fallback = url;
                fallback_length = length;
                fallback_score = score;
            }
            if (score >= 1000.0 && score < best_score) {
                best = url;
                best_length = length;
                best_score = score;
            }
        }
        if (*cursor == ',')
            ++cursor;
    }
    if (!best) {
        best = fallback;
        best_length = fallback_length;
    }
    if (!best || !best_length || best_length >= capacity)
        return false;
    memcpy(out, best, best_length);
    out[best_length] = 0;
    return true;
}

static bool source_type_supported(const char *type)
{
    if (!type[0])
        return true;
    if (!strcmp(type, "image/png") || !strcmp(type, "image/jpeg") ||
        !strcmp(type, "image/jpg") || !strcmp(type, "image/gif") ||
        !strcmp(type, "image/svg+xml"))
        return true;
#ifdef XB360_WEBP
    if (!strcmp(type, "image/webp"))
        return true;
#endif
    return false;
}

static bool picture_candidate(lxb_dom_node_t *image, char *out, size_t capacity)
{
    lxb_dom_node_t *parent = image->parent;
    if (!parent || parent->local_name != LXB_TAG_PICTURE)
        return false;
    for (lxb_dom_node_t *node = parent->first_child; node && node != image; node = node->next) {
        char type[64], srcset[4096], candidate[HTML_PREPASS_URL];
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT || node->local_name != LXB_TAG_SOURCE)
            continue;
        lxb_dom_element_t *element = lxb_dom_interface_element(node);
        if (!read_attribute(element, "type", type, sizeof(type)) || !source_type_supported(type))
            continue;
        if (!read_attribute(element, "srcset", srcset, sizeof(srcset)) ||
            !pick_srcset(srcset, candidate, sizeof(candidate)))
            continue;
        strcpy(out, candidate);
        return true;
    }
    return false;
}

static void add_prefetch(struct html_prepass *prepass, const char *url)
{
    if (!url || !url[0] || !strncasecmp(url, "data:", 5))
        return;
    for (unsigned i = 0; i < prepass->prefetch_count; ++i)
        if (!strcmp(prepass->prefetch[i], url))
            return;
    if (prepass->prefetch_count >= HTML_PREPASS_PREFETCH || strlen(url) >= HTML_PREPASS_URL)
        return;
    strcpy(prepass->prefetch[prepass->prefetch_count++], url);
}

static void rewrite_image(lxb_dom_node_t *node, struct html_prepass *prepass)
{
    lxb_dom_element_t *element = lxb_dom_interface_element(node);
    char lazy[HTML_PREPASS_URL], lazy_set[4096], srcset[4096], src[HTML_PREPASS_URL];
    char chosen[HTML_PREPASS_URL] = {0};
    bool has_lazy = read_attribute(element, "data-src", lazy, sizeof(lazy)) ||
                    read_attribute(element, "data-original", lazy, sizeof(lazy)) ||
                    read_attribute(element, "data-lazy-src", lazy, sizeof(lazy)) ||
                    read_attribute(element, "data-lazy", lazy, sizeof(lazy));
    bool has_lazy_set = read_attribute(element, "data-srcset", lazy_set, sizeof(lazy_set));
    bool has_srcset = read_attribute(element, "srcset", srcset, sizeof(srcset));
    bool has_src = read_attribute(element, "src", src, sizeof(src));

    if (has_lazy && !placeholder_source(lazy)) {
        strcpy(chosen, lazy);
        ++prepass->lazy_fixed;
    } else if (has_lazy_set && pick_srcset(lazy_set, chosen, sizeof(chosen))) {
        ++prepass->srcset_fixed;
    } else if (has_srcset && pick_srcset(srcset, chosen, sizeof(chosen))) {
        ++prepass->srcset_fixed;
    } else if (has_src && !placeholder_source(src)) {
        strcpy(chosen, src);
    } else if (picture_candidate(node, chosen, sizeof(chosen))) {
        ++prepass->srcset_fixed;
    }

    remove_attribute(element, "srcset");
    remove_attribute(element, "data-srcset");
    remove_attribute(element, "data-src");
    remove_attribute(element, "data-original");
    remove_attribute(element, "data-lazy-src");
    remove_attribute(element, "data-lazy");

    if (chosen[0] && strcmp(chosen, src)) {
        lxb_dom_element_set_attribute(element, (const lxb_char_t *)"src", 3,
                                      (const lxb_char_t *)chosen, strlen(chosen));
        ++prepass->images;
        add_prefetch(prepass, chosen);
    } else if (chosen[0]) {
        ++prepass->images;
        add_prefetch(prepass, chosen);
    }
}

/* Inline <style> blocks carry most of the background images on forum engines,
 * and litehtml asks for them synchronously during layout.  Collect up to 32 of
 * them here so the prefetch pass can warm the cache. */
static void collect_css_urls(const char *css, size_t size, struct html_prepass *prepass)
{
    enum { CSS_PREFETCH_LIMIT = 8 };
    unsigned added = 0;
    if (!css || !size)
        return;
    for (size_t i = 0; i + 4 < size && added < CSS_PREFETCH_LIMIT; ++i) {
        if ((css[i] != 'u' && css[i] != 'U') || strncasecmp(css + i, "url(", 4) != 0)
            continue;
        size_t j = i + 4;
        while (j < size && (css[j] == ' ' || css[j] == '\t' || css[j] == '\n' || css[j] == '\r'))
            ++j;
        char quote = 0;
        if (j < size && (css[j] == '"' || css[j] == '\''))
            quote = css[j++];
        size_t start = j;
        while (j < size && css[j] != ')' && css[j] != ' ' && css[j] != '\t' &&
               css[j] != '\n' && css[j] != '\r' && (!quote || css[j] != quote))
            ++j;
        i = j;
        size_t length = j - start;
        if (!length || length >= HTML_PREPASS_URL - 1 ||
            (length >= 5 && !strncasecmp(css + start, "data:", 5)))
            continue;
        char candidate[HTML_PREPASS_URL];
        memcpy(candidate, css + start, length);
        candidate[length] = 0;
        size_t before = prepass->prefetch_count;
        add_prefetch(prepass, candidate);
        added += prepass->prefetch_count > before ? 1u : 0u;
    }
}

static void remember_stylesheet(lxb_dom_node_t *node, struct html_prepass *prepass)
{
    lxb_dom_element_t *element = lxb_dom_interface_element(node);
    char rel[64], href[HTML_PREPASS_URL];
    if (!read_attribute(element, "rel", rel, sizeof(rel)) || !contains_nocase(rel, "stylesheet"))
        return;
    if (!read_attribute(element, "href", href, sizeof(href)) || placeholder_source(href))
        return;
    for (unsigned i = 0; i < prepass->link_count; ++i)
        if (!strcmp(prepass->links[i], href))
            return;
    if (prepass->link_count >= HTML_PREPASS_LINKS)
        return;
    strcpy(prepass->links[prepass->link_count++], href);
}

static lxb_dom_node_t *next_node(lxb_dom_node_t *node, lxb_dom_node_t *root)
{
    if (node->first_child)
        return node->first_child;
    while (node != root && !node->next)
        node = node->parent;
    return node == root ? NULL : node->next;
}

int html_preprocess(const char *html, size_t length, size_t limit, struct html_prepass *prepass)
{
    memset(prepass, 0, sizeof(*prepass));
    if (!html || !length || length > limit)
        return 1;
    /* Крупные страницы сначала чистятся: 1,1 МБ Wikipedia с_script_ами и
     * aria-атрибутами парсится на Xenon 12 с.  Маленькие документы не трогаем,
     * чтобы не лишать JS их же <script>. */
    const char *source = html;
    size_t source_length = length;
    char *pruned = NULL;
    size_t pruned_length = 0;
    bool drop_scripts = length >= 256 * 1024;
    if (length >= 64 * 1024) {
        struct markup_prune_stats stats = {0};
        pruned = markup_prune(html, length, &pruned_length, &stats, drop_scripts);
        prepass->pruned_scripts = stats.scripts;
        prepass->pruned_comments = stats.comments;
        prepass->pruned_attrs = stats.attributes;
        if (pruned && pruned_length + 4096 < length) {
            source = pruned;
            source_length = pruned_length;
            prepass->pruned_bytes = length - pruned_length;
        } else {
            free(pruned);
            pruned = NULL;
        }
    }
    lxb_html_document_t *document = lxb_html_document_create();
    if (!document) {
        free(pruned);
        return 1;
    }
    if (lxb_html_document_parse(document, (const lxb_char_t *)source,
                                source_length) != LXB_STATUS_OK) {
        lxb_html_document_destroy(document);
        free(pruned);
        return 1;
    }
    free(pruned);
    lxb_dom_node_t *root = lxb_dom_interface_node(document);
    for (lxb_dom_node_t *node = root->first_child; node; node = next_node(node, root)) {
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT)
            continue;
        ++prepass->nodes;
        if (node->local_name == LXB_TAG_IMG)
            rewrite_image(node, prepass);
        else if (node->local_name == LXB_TAG_LINK)
            remember_stylesheet(node, prepass);
        else if (node->local_name == LXB_TAG_STYLE) {
            size_t text_length = 0;
            lxb_char_t *text = lxb_dom_node_text_content(node, &text_length);
            if (text)
                collect_css_urls((const char *)text, text_length, prepass);
        }
    }

    /* Re-serializing always adds bytes (normalized quotes, closing tags), so
     * the output gets a larger budget than the input.  When even that does not
     * fit, keep the counters and the prefetch list and let the caller reuse its
     * original document instead of failing the whole prepass. */
    size_t out_limit = limit + limit / 2 + 64 * 1024;
    if (out_limit > 6 * 1024 * 1024)
        out_limit = 6 * 1024 * 1024;
    struct out_buffer buffer = {.limit = out_limit};
    lxb_status_t status = lxb_html_serialize_deep_cb(root, append_output, &buffer);
    lxb_html_document_destroy(document);
    if (status != LXB_STATUS_OK || buffer.failed || !buffer.data) {
        free(buffer.data);
        prepass->html = NULL;
        prepass->size = 0;
        prepass->rewritten = 0;
        return 0;
    }
    prepass->html = buffer.data;
    prepass->size = buffer.size;
    prepass->rewritten = 1;
    return 0;
}

void html_preprocess_free(struct html_prepass *prepass)
{
    if (!prepass)
        return;
    free(prepass->html);
    memset(prepass, 0, sizeof(*prepass));
}
