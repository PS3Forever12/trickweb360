#include "form_submission.h"
#include "renderer.h"
#include "page_script.h"

#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <lexbor/dom/interfaces/character_data.h>
#include <lexbor/dom/interfaces/element.h>
#include <lexbor/html/html.h>
#include <lexbor/html/serialize.h>
#include <lexbor/style/style.h>

static bool hidden(lxb_tag_id_t tag)
{
    return tag == LXB_TAG_SCRIPT || tag == LXB_TAG_STYLE || tag == LXB_TAG_TEMPLATE ||
           tag == LXB_TAG_HEAD || tag == LXB_TAG_IFRAME || tag == LXB_TAG_SVG;
}

static bool block(lxb_tag_id_t tag)
{
    switch (tag) {
    case LXB_TAG_P: case LXB_TAG_DIV: case LXB_TAG_BR: case LXB_TAG_LI:
    case LXB_TAG_H1: case LXB_TAG_H2: case LXB_TAG_H3: case LXB_TAG_H4:
    case LXB_TAG_H5: case LXB_TAG_H6: case LXB_TAG_SECTION: case LXB_TAG_ARTICLE:
    case LXB_TAG_TR: case LXB_TAG_PRE: case LXB_TAG_BLOCKQUOTE:
        return true;
    default:
        return false;
    }
}

static size_t store_link(struct browser_links *links, const lxb_char_t *href, size_t length)
{
    if (!links || !href || !length || length >= BROWSER_URL_BYTES || memchr(href, 0, length))
        return BROWSER_LINK_LIMIT;

    for (size_t i = 0; i < links->count; ++i)
        if (strlen(links->href[i]) == length && !memcmp(links->href[i], href, length))
            return i;
    if (links->count == BROWSER_LINK_LIMIT)
        return BROWSER_LINK_LIMIT;

    size_t index = links->count++;
    memcpy(links->href[index], href, length);
    links->href[index][length] = 0;
    return index;
}

static size_t collect_link(lxb_dom_node_t *node, struct browser_links *links)
{
    if (!links || node->type != LXB_DOM_NODE_TYPE_ELEMENT)
        return BROWSER_LINK_LIMIT;

    bool media = node->local_name == LXB_TAG_IMG || node->local_name == LXB_TAG_AUDIO ||
                 node->local_name == LXB_TAG_VIDEO ||
                 node->local_name == LXB_TAG_IFRAME || node->local_name == LXB_TAG_FRAME ||
                 (node->local_name == LXB_TAG_SOURCE && node->parent &&
                  (node->parent->local_name == LXB_TAG_AUDIO || node->parent->local_name == LXB_TAG_VIDEO));
    if (!media && node->local_name != LXB_TAG_A)
        return BROWSER_LINK_LIMIT;

    size_t length = 0;
    const lxb_char_t *href = lxb_dom_element_get_attribute(
        lxb_dom_interface_element(node), (const lxb_char_t *)(media ? "src" : "href"),
        media ? 3 : 4, &length);
    return store_link(links, href, length);
}

static bool read_attribute(lxb_dom_node_t *node, const char *key, char *out, size_t capacity)
{
    size_t length = 0;
    const lxb_char_t *value = lxb_dom_element_get_attribute(
        lxb_dom_interface_element(node), (const lxb_char_t *)key, strlen(key), &length);
    if (length >= capacity || (length && memchr(value, 0, length)))
        return false;
    if (length)
        memcpy(out, value, length);
    out[length] = 0;
    return true;
}

static bool has_attribute(lxb_dom_node_t *node, const char *key)
{
    return lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
                                        (const lxb_char_t *)key, strlen(key));
}

/* Select a practical low-bandwidth candidate. Media-query sources fall back to img. */
static size_t collect_srcset(lxb_dom_node_t *node, struct browser_links *links)
{
    char candidates[2048];
    if (!read_attribute(node, "srcset", candidates, sizeof(candidates)))
        return BROWSER_LINK_LIMIT;

    const char *entry = candidates;
    while (*entry) {
        entry += strspn(entry, " ,\t\r\n\f");
        size_t length = strcspn(entry, " \t\r\n\f");
        if (!length)
            break;

        const char *next = entry + length;
        bool ends_entry = entry[length - 1] == ',';
        while (length && entry[length - 1] == ',')
            --length;
        if (length && strncasecmp(entry, "data:", 5) && strncasecmp(entry, "blob:", 5)) {
            size_t index = store_link(links, (const lxb_char_t *)entry, length);
            if (index < BROWSER_LINK_LIMIT)
                return index;
        }
        entry = ends_entry ? next : next + strcspn(next, ",");
    }
    return BROWSER_LINK_LIMIT;
}

static size_t video_link(lxb_dom_node_t *video, struct browser_links *links)
{
    size_t index = collect_link(video, links);
    if (index < BROWSER_LINK_LIMIT)
        return index;
    for (lxb_dom_node_t *source = video->first_child; source; source = source->next) {
        char type[64];
        if (source->local_name != LXB_TAG_SOURCE ||
            !read_attribute(source, "type", type, sizeof(type)) ||
            (type[0] && strcasecmp(type, "application/vnd.apple.mpegurl") &&
             strcasecmp(type, "application/x-mpegurl") &&
             (strncasecmp(type, "video/mp4", 9) || (type[9] && type[9] != ';'))))
            continue;
        index = collect_link(source, links);
        if (index < BROWSER_LINK_LIMIT)
            return index;
    }
    return BROWSER_LINK_LIMIT;
}

static size_t picture_link(lxb_dom_node_t *image, struct browser_links *links)
{
    if (image->parent && image->parent->local_name == LXB_TAG_PICTURE) {
        for (lxb_dom_node_t *node = image->parent->first_child; node && node != image; node = node->next) {
            char type[32], media[96];
            if (node->local_name != LXB_TAG_SOURCE ||
                !read_attribute(node, "type", type, sizeof(type)) ||
                !read_attribute(node, "media", media, sizeof(media)) || media[0])
                continue;
            bool supported = !strcmp(type, "image/png") || !strcmp(type, "image/jpeg") ||
                             !strcmp(type, "image/gif");
#ifdef XB360_WEBP
            supported = supported || !strcmp(type, "image/webp");
#endif
            if (supported) {
                size_t index = collect_srcset(node, links);
                if (index < BROWSER_LINK_LIMIT)
                    return index;
            }
        }
    }

    size_t index = collect_srcset(image, links);
    return index < BROWSER_LINK_LIMIT ? index : collect_link(image, links);
}

static lxb_dom_node_t *advance(lxb_dom_node_t *node, lxb_dom_node_t *root, bool skip)
{
    if (!skip && node->first_child)
        return node->first_child;
    while (node != root && !node->next)
        node = node->parent;
    return node == root ? NULL : node->next;
}

static size_t parse_search_results(bool ddg, const char *html, size_t length,
                             char *out, size_t capacity, struct browser_links *links)
{
    links->count = links->span_count = 0;
    lxb_html_document_t *document = lxb_html_document_create();
    if (!document)
        return 0;
    size_t written = 0;
    if (lxb_html_document_parse(document, (const lxb_char_t *)html, length) == LXB_STATUS_OK &&
        document->body) {
        int header = snprintf(out, capacity, "%s search results\n\nY: Search again. Start: list links.\n\n", ddg ? "DuckDuckGo" : "Google");
        if (header < 0 || (size_t)header >= capacity)
            goto done;
        written = (size_t)header;
        lxb_dom_node_t *root = lxb_dom_interface_node(document->body);
        for (lxb_dom_node_t *node = root; node && links->count < 12; node = advance(node, root, false)) {
            lxb_dom_node_t *anchor = node;
            if (ddg) {
                if (node->local_name != LXB_TAG_A)
                    continue;
                char classes[128];
                if (!read_attribute(node, "class", classes, sizeof(classes)))
                    continue;
                char *save = NULL;
                char *token = strtok_r(classes, " \t\n\r", &save);
                while (token && strcmp(token, "result__a"))
                    token = strtok_r(NULL, " \t\n\r", &save);
                if (!token)
                    continue;
            } else {
                if (node->local_name != LXB_TAG_H3)
                    continue;
                while (anchor && anchor->local_name != LXB_TAG_A)
                    anchor = anchor->parent;
            }
            char href[BROWSER_URL_BYTES];
            if (!anchor || !read_attribute(anchor, "href", href, sizeof(href)) ||
                (strncmp(href, "https://", 8) && strncmp(href, "http://", 7) &&
                 (ddg ? (strncmp(href, "//duckduckgo.com/l/", 17) && strncmp(href, "/l/", 3)) :
                        strncmp(href, "/url?", 5))))
                continue;
            size_t title_size;
            const lxb_char_t *title = lxb_dom_node_text_content(node, &title_size);
            if (!title || !title_size)
                continue;
            if (title_size > 180)
                title_size = 180;
            if (capacity - written < title_size + 3)
                break;
            size_t index = store_link(links, (const lxb_char_t *)href, strlen(href));
            if (index >= BROWSER_LINK_LIMIT)
                continue;
            size_t start = written;
            for (size_t i = 0; i < title_size; ++i)
                out[written++] = title[i] < ' ' ? ' ' : (char)title[i];
            links->spans[links->span_count++] = (struct browser_link_span){start, written, index};
            out[written++] = '\n';
            out[written++] = '\n';
            out[written] = 0;
        }
    }
done:
    lxb_html_document_destroy(document);
    if (!links->count && capacity)
        out[0] = 0;
    return links->count;
}

size_t render_search_results(const char *html, size_t length, char *out, size_t capacity,
                             struct browser_links *links)
{
    return parse_search_results(false, html, length, out, capacity, links);
}

size_t render_ddg_results(const char *html, size_t length, char *out, size_t capacity,
                          struct browser_links *links)
{
    return parse_search_results(true, html, length, out, capacity, links);
}

static void collect_form(lxb_dom_node_t *root, struct browser_form *out)
{
    struct browser_form form = {0};
    char method[8], encoding[64];
    if (!read_attribute(root, "method", method, sizeof(method)) ||
        (*method && strcasecmp(method, "get")) ||
        !read_attribute(root, "enctype", encoding, sizeof(encoding)) ||
        (*encoding && strcasecmp(encoding, "application/x-www-form-urlencoded")) ||
        !read_attribute(root, "action", form.action, sizeof(form.action)))
        return;
    for (lxb_dom_node_t *node = root->first_child; node;) {
        bool element = node->type == LXB_DOM_NODE_TYPE_ELEMENT;
        bool skip = element && (hidden(node->local_name) ||
            (node->local_name == LXB_TAG_FIELDSET && has_attribute(node, "disabled")));
        if (element && (node->local_name == LXB_TAG_INPUT || node->local_name == LXB_TAG_SELECT ||
                        node->local_name == LXB_TAG_TEXTAREA || node->local_name == LXB_TAG_BUTTON) &&
            !has_attribute(node, "disabled")) {
            char name[sizeof(form.name)], type[16];
            if (!read_attribute(node, "name", name, sizeof(name)) ||
                !read_attribute(node, "type", type, sizeof(type)) ||
                has_attribute(node, "formaction") || has_attribute(node, "formmethod"))
                return;
            if (*name) {
                if (node->local_name != LXB_TAG_INPUT)
                    return;
                if (!strcasecmp(type, "hidden")) {
                    if (form.hidden_count == FORM_HIDDEN_LIMIT)
                        return;
                    struct form_field *field = &form.hidden[form.hidden_count++];
                    strcpy(field->name, name);
                    if (!read_attribute(node, "value", field->value, sizeof(field->value)))
                        return;
                } else if ((!*type || !strcasecmp(type, "text") || !strcasecmp(type, "search")) &&
                           !has_attribute(node, "readonly") && !*form.name) {
                    strcpy(form.name, name);
                } else {
                    return;
                }
            }
        }
        node = advance(node, root, skip);
    }
    if (*form.name)
        *out = form;
}

static bool content_navigation(lxb_dom_node_t *node)
{
    char role[20], id[32];
    return node->local_name == LXB_TAG_NAV || has_attribute(node, "hidden") ||
           (read_attribute(node, "role", role, sizeof(role)) && !strcmp(role, "navigation")) ||
           (read_attribute(node, "id", id, sizeof(id)) && !strcmp(id, "p-lang-btn"));
}

static bool css_hidden(lxb_dom_node_t *node, bool css)
{
    if (node->type != LXB_DOM_NODE_TYPE_ELEMENT)
        return false;
    if (has_attribute(node, "hidden"))
        return true;
    if (!css)
        return false;

    const lxb_css_rule_declaration_t *display = lxb_html_element_style_by_id(
        lxb_html_interface_element(node), LXB_CSS_PROPERTY_DISPLAY);
    return display && display->u.display && display->u.display->a == LXB_CSS_DISPLAY_NONE;
}

static bool reader_block(lxb_dom_node_t *node, bool css)
{
    if (css && node->type == LXB_DOM_NODE_TYPE_ELEMENT) {
        const lxb_css_rule_declaration_t *rule = lxb_html_element_style_by_id(
            lxb_html_interface_element(node), LXB_CSS_PROPERTY_DISPLAY);
        if (rule && rule->u.display) {
            switch (rule->u.display->a) {
            case LXB_CSS_DISPLAY_BLOCK:
            case LXB_CSS_DISPLAY_FLEX:
            case LXB_CSS_DISPLAY_GRID:
            case LXB_CSS_DISPLAY_LIST_ITEM:
            case LXB_CSS_DISPLAY_TABLE:
                return true;
            case LXB_CSS_DISPLAY_INLINE:
            case LXB_CSS_DISPLAY_INLINE_BLOCK:
            case LXB_CSS_DISPLAY_INLINE_FLEX:
            case LXB_CSS_DISPLAY_INLINE_GRID:
            case LXB_CSS_DISPLAY_CONTENTS:
                return false;
            default:
                break;
            }
        }
    }
    return block(node->local_name);
}

static bool preserve_space(lxb_dom_node_t *node, bool css)
{
    if (node->local_name == LXB_TAG_PRE)
        return true;
    if (!css || node->type != LXB_DOM_NODE_TYPE_ELEMENT)
        return false;
    const lxb_css_rule_declaration_t *rule = lxb_html_element_style_by_id(
        lxb_html_interface_element(node), LXB_CSS_PROPERTY_WHITE_SPACE);
    if (!rule || !rule->u.white_space)
        return false;
    return rule->u.white_space->type == LXB_CSS_WHITE_SPACE_PRE ||
           rule->u.white_space->type == LXB_CSS_WHITE_SPACE_PRE_WRAP;
}

enum { STYLESHEET_LIMIT = 2 };

static void attach_stylesheets(lxb_html_document_t *document, browser_resource_loader load,
                               void *context, char *contents[STYLESHEET_LIMIT])
{
    lxb_dom_node_t *head = lxb_dom_interface_node(document->head);
    lxb_dom_document_t *dom = lxb_dom_interface_document(document);
    lxb_dom_node_t *root = lxb_dom_interface_node(lxb_dom_document_element(dom));
    if (!root)
        return;
    size_t attempted = 0;
    for (lxb_dom_node_t *node = root->first_child; node;
         node = advance(node, root, node->local_name == LXB_TAG_TEMPLATE)) {
        if (node->local_name == LXB_TAG_STYLE) {
            lxb_css_stylesheet_t *sheet = lxb_html_interface_style(node)->stylesheet;
            if (sheet)
                lxb_html_document_stylesheet_apply(document, sheet);
            continue;
        }
        char rel[32], media[32], href[BROWSER_URL_BYTES];
        if (node->parent != head || attempted >= STYLESHEET_LIMIT ||
            node->local_name != LXB_TAG_LINK || has_attribute(node, "disabled") ||
            !read_attribute(node, "rel", rel, sizeof(rel)) || strcasecmp(rel, "stylesheet") ||
            !read_attribute(node, "media", media, sizeof(media)) ||
            (media[0] && strcasecmp(media, "all") && strcasecmp(media, "screen")) ||
            !read_attribute(node, "href", href, sizeof(href)) || !href[0])
            continue;

        size_t size = 0;
        char *data = load(context, href, &size);
        contents[attempted++] = data;
        if (!data || !size)
            continue;
        lxb_css_stylesheet_t *sheet = lxb_css_stylesheet_parse(dom->css->parser,
                                                               (const lxb_char_t *)data, size);
        if (sheet)
            lxb_html_document_stylesheet_attach(document, sheet);
    }
}

static void render_document(const char *html, size_t length, char *out, size_t capacity,
                            struct browser_links *links, bool scripts,
                            browser_resource_loader load, browser_resource_loader script_source,
                            void *context)
{
    if (links) {
        links->count = 0;
        links->span_count = 0;
        links->base_href[0] = 0;
        links->form = (struct browser_form){0};
    }
    if (!capacity)
        return;
    out[0] = 0;
    if (!length)
        return;

    lxb_html_document_t *document = lxb_html_document_create();
    if (!document)
        return;
    bool css = length <= PAGE_SCRIPT_HTML_LIMIT &&
               lxb_html_document_css_init(document, true) == LXB_STATUS_OK;
    if (css && load)
        lxb_html_document_done_set(document, NULL);
    if (lxb_html_document_parse(document, (const lxb_char_t *)html, length) != LXB_STATUS_OK ||
        !document->body) {
        if (css)
            lxb_html_document_css_destroy(document);
        lxb_html_document_destroy(document);
        return;
    }

    if (links && document->head) {
        lxb_dom_node_t *head = lxb_dom_interface_node(document->head);
        for (lxb_dom_node_t *node = head->first_child; node; node = node->next) {
            if (node->type != LXB_DOM_NODE_TYPE_ELEMENT || node->local_name != LXB_TAG_BASE)
                continue;
            size_t length = 0;
            const lxb_char_t *href = lxb_dom_element_get_attribute(
                lxb_dom_interface_element(node), (const lxb_char_t *)"href", 4, &length);
            if (!href)
                continue;
            if (length < sizeof(links->base_href) && !memchr(href, 0, length)) {
                memcpy(links->base_href, href, length);
                links->base_href[length] = 0;
            }
            break;
        }
    }

    char *styles[STYLESHEET_LIMIT] = {0};
    if (css && load)
        attach_stylesheets(document, load, context, styles);
    if (scripts && length <= PAGE_SCRIPT_HTML_LIMIT)
        browser_run_scripts(document, script_source, context);

    lxb_dom_node_t *body = lxb_dom_interface_node(document->body);
    lxb_dom_node_t *root = body;
    for (lxb_dom_node_t *node = body->first_child; node;) {
        bool element = node->type == LXB_DOM_NODE_TYPE_ELEMENT;
        bool skip = (element && hidden(node->local_name)) || css_hidden(node, css);
        if (!skip) {
            if (root == body && element && node->local_name == LXB_TAG_MAIN)
                root = node;
            if (links) {
                if (node->local_name != LXB_TAG_IMG)
                    collect_link(node, links);
                if (!links->form.name[0] && element && node->local_name == LXB_TAG_FORM)
                    collect_form(node, &links->form);
            }
        }
        node = advance(node, body, skip);
    }

    size_t written = 0;
    char separator = 0;
    bool text_full = false;
    size_t active_link = BROWSER_LINK_LIMIT;
    lxb_dom_node_t *preformatted = NULL;
    for (lxb_dom_node_t *node = root->first_child; node;) {
        bool skip = node->type == LXB_DOM_NODE_TYPE_ELEMENT &&
                    (hidden(node->local_name) || css_hidden(node, css) ||
                     (root != body && content_navigation(node)));
        if (!skip && node->local_name == LXB_TAG_A)
            active_link = collect_link(node, links);
        if (!skip && !preformatted && preserve_space(node, css))
            preformatted = node;
        if (!skip && reader_block(node, css))
            separator = '\n';
        bool frame = node->local_name == LXB_TAG_IFRAME || node->local_name == LXB_TAG_FRAME;
        bool video = !skip && node->local_name == LXB_TAG_VIDEO;
        if (links && ((!skip && node->local_name == LXB_TAG_IMG) || video ||
                      (frame && !css_hidden(node, css)))) {
            size_t source = frame ? collect_link(node, links) : video ? video_link(node, links) :
                            picture_link(node, links);
            size_t link = !frame && !video && active_link < links->count ? active_link : source;
            char alt[128];
            if (!read_attribute(node, frame || video ? "title" : "alt", alt, sizeof(alt)) || !alt[0] ||
                strpbrk(alt, "\r\n\t"))
                strcpy(alt, frame ? "Open frame" : video ? "Open video" : "Image");
            size_t length = strlen(alt);
            if (length + 4 > capacity - written)
                break;
            if (written)
                out[written++] = separator == '\n' ? '\n' : ' ';
            size_t start = written;
            out[written++] = '[';
            memcpy(out + written, alt, length);
            written += length;
            out[written++] = ']';
            separator = ' ';
            if (link < links->count && links->span_count < BROWSER_SPAN_LIMIT)
                links->spans[links->span_count++] = (struct browser_link_span){start, written, link};
        }
        if (!text_full && node->type == LXB_DOM_NODE_TYPE_TEXT) {
            size_t start = written;
            lexbor_str_t *data = &lxb_dom_interface_character_data(node)->data;
            for (size_t i = 0; i < data->length; ) {
                unsigned char c = data->data[i];
                if (preformatted && c <= ' ') {
                    if (written && separator == '\n' && out[written - 1] != '\n') {
                        if (capacity - written < 2) {
                            text_full = true;
                            break;
                        }
                        out[written++] = '\n';
                    }
                    separator = 0;
                    unsigned repeat = c == '\t' ? 4 : 1;
                    if (repeat >= capacity - written) {
                        text_full = true;
                        break;
                    }
                    memset(out + written, c == '\n' ? '\n' : ' ', repeat);
                    written += repeat;
                    ++i;
                    continue;
                }
                if (c <= ' ') {
                    if (separator != '\n')
                        separator = ' ';
                    ++i;
                    continue;
                }
                size_t bytes = 1;
                while (i + bytes < data->length && (data->data[i + bytes] & 0xC0) == 0x80)
                    ++bytes;
                bool separate = written && separator;
                if (bytes + separate >= capacity - written) {
                    text_full = true;
                    break;
                }
                if (separate)
                    out[written++] = separator;
                separator = 0;
                memcpy(out + written, data->data + i, bytes);
                written += bytes;
                i += bytes;
            }
            if (links && active_link < links->count && start < written &&
                links->span_count < BROWSER_SPAN_LIMIT)
                links->spans[links->span_count++] =
                    (struct browser_link_span){start, written, active_link};
        }
        if (text_full)
            break;
        if (!skip && node->first_child) {
            node = node->first_child;
            continue;
        }
        while (node != root && !node->next) {
            if (node->local_name == LXB_TAG_A)
                active_link = BROWSER_LINK_LIMIT;
            if (node == preformatted)
                preformatted = NULL;
            if (reader_block(node, css))
                separator = '\n';
            node = node->parent;
        }
        if (node == root)
            break;
        if (node == preformatted)
            preformatted = NULL;
        if (reader_block(node, css))
            separator = '\n';
        if (node->local_name == LXB_TAG_A)
            active_link = BROWSER_LINK_LIMIT;
        node = node->next;
    }
    out[written] = 0;
    if (css)
        lxb_html_document_css_destroy(document);
    lxb_html_document_destroy(document);
    for (size_t i = 0; i < STYLESHEET_LIMIT; ++i)
        free(styles[i]);
}


void render_html_with_links(const char *html, size_t length, char *out, size_t capacity,
                            struct browser_links *links)
{
    render_document(html, length, out, capacity, links, false, NULL, NULL, NULL);
}

void render_html_with_styles(const char *html, size_t length, char *out, size_t capacity,
                             struct browser_links *links, browser_resource_loader styles, browser_resource_loader script_source,
                             void *context, bool scripts)
{
    render_document(html, length, out, capacity, links, scripts, styles, script_source, context);
}

enum {
    LAYOUT_MARKUP_LIMIT = 48 * 1024,
    LIVE_MARKUP_LIMIT = 256 * 1024,
    LIVE_SNAPSHOT_LIMIT = 512 * 1024
};
struct markup_output {
    char *text;
    size_t written, capacity;
};

static lxb_status_t append_markup(const lxb_char_t *data, size_t length, void *context)
{
    struct markup_output *out = context;
    if (length >= out->capacity - out->written)
        return LXB_STATUS_ERROR;
    memcpy(out->text + out->written, data, length);
    out->written += length;
    return LXB_STATUS_OK;
}

char *render_html_scripted_markup(const char *html, size_t length, size_t *written,
                                  browser_resource_loader load, void *context)
{
    *written = 0;
    if (!html || !length || length >= LAYOUT_MARKUP_LIMIT)
        return NULL;

    lxb_html_document_t *document = lxb_html_document_create();
    if (!document)
        return NULL;
    struct markup_output out = {.capacity = LAYOUT_MARKUP_LIMIT};
    if (lxb_html_document_parse(document, (const lxb_char_t *)html, length) == LXB_STATUS_OK) {
        browser_run_scripts(document, load, context);
        out.text = malloc(LAYOUT_MARKUP_LIMIT);
        if (out.text && lxb_html_serialize_tree_cb(lxb_dom_interface_node(document),
                                                   append_markup, &out) == LXB_STATUS_OK) {
            out.text[out.written] = 0;
            *written = out.written;
        } else {
            free(out.text);
            out.text = NULL;
        }
    }
    lxb_html_document_destroy(document);
    return out.text;
}

struct live_markup {
    lxb_html_document_t *document;
    struct script_run *scripts;
};

struct live_markup *live_markup_open(const char *html, size_t length, browser_resource_loader load, void *context, const char *address)
{
    if (!html || !length || length >= LIVE_MARKUP_LIMIT)
        return NULL;
    struct live_markup *page = calloc(1, sizeof(*page));
    if (!page)
        return NULL;
    page->document = lxb_html_document_create();
    if (!page->document ||
        lxb_html_document_parse(page->document, (const lxb_char_t *)html, length) != LXB_STATUS_OK) {
        live_markup_close(page);
        return NULL;
    }
    page->scripts = browser_script_start(page->document, load, context, address);
    if (!page->scripts) {
        live_markup_close(page);
        return NULL;
    }
    return page;
}

char *live_markup_snapshot(struct live_markup *page, size_t *written)
{
    *written = 0;
    struct markup_output out = {.text = malloc(LIVE_SNAPSHOT_LIMIT), .capacity = LIVE_SNAPSHOT_LIMIT};
    if (!out.text)
        return NULL;
    if (lxb_html_serialize_tree_cb(lxb_dom_interface_node(page->document), append_markup, &out) != LXB_STATUS_OK) {
        free(out.text);
        return NULL;
    }
    out.text[out.written] = 0;
    *written = out.written;
    return out.text;
}

bool live_markup_timer_due(const struct live_markup *page)
{
    return page && browser_script_timer_due(page->scripts);
}

bool live_markup_tick(struct live_markup *page)
{
    return page && browser_script_tick(page->scripts);
}

static lxb_dom_node_t *live_control(struct live_markup *page, const char *node_id)
{
    if (!page || !node_id || !*node_id)
        return NULL;
    lxb_dom_node_t *root = lxb_dom_interface_node(page->document);
    for (lxb_dom_node_t *node = root->first_child; node; node = advance(node, root, false)) {
        const char *id = form_control_node_id(node);
        if (id && !strcmp(id, node_id))
            return node;
    }
    return NULL;
}

bool live_markup_click_control(struct live_markup *page, const char *node_id, bool *edit)
{
    *edit = false;
    lxb_dom_node_t *node = live_control(page, node_id);
    if (!node)
        return false;
    const enum form_control_kind kind = form_control_kind(node);
    if (kind == FORM_CONTROL_NONE || kind == FORM_CONTROL_SUBMIT)
        return false;
    const bool checkable = kind == FORM_CONTROL_CHECKBOX || kind == FORM_CONTROL_RADIO;
    const bool was_checked = checkable && form_control_checked(node);
    lxb_dom_node_t *peer = kind == FORM_CONTROL_RADIO ? form_checked_radio_peer(node) : NULL;
    const bool preactivated = checkable && form_control_activate(node);
    bool canceled;
    bool changed = browser_script_click(page->scripts, node_id, &canceled);
    if (canceled) {
        if (preactivated)
            form_restore_checked(node, was_checked, peer);
        return changed;
    }
    const enum form_control_kind current = form_control_kind(node);
    if (live_control(page, node_id) != node || current != kind)
        return changed || preactivated;
    *edit = kind == FORM_CONTROL_TEXT || kind == FORM_CONTROL_PASSWORD;
    if (preactivated || (!checkable && !*edit && form_control_activate(node))) {
        lxb_dom_node_t *target = kind == FORM_CONTROL_OPTION ? form_option_select(node) : node;
        browser_script_form_changed(page->scripts, form_control_node_id(target));
        return true;
    }
    return changed;
}

bool live_markup_set_form_value(struct live_markup *page, const char *node_id, const char *value)
{
    return page && browser_script_set_form_value(page->scripts, live_control(page, node_id), value);
}

bool live_markup_submit(struct live_markup *page, const char *node_id, const char *document_url,
                        const char *base_href, struct form_submission *out, bool *changed, bool *missing_required)
{
    lxb_dom_node_t *submitter = live_control(page, node_id);
    lxb_dom_node_t *form = form_submitter_owner(submitter);
    *changed = false;
    *missing_required = false;
    if (!form)
        return false;
    bool canceled;
    *changed = browser_script_click(page->scripts, node_id, &canceled);
    if (canceled || live_control(page, node_id) != submitter)
        return false;
    form = form_submitter_owner(submitter);
    if (!form)
        return false;
    *changed |= browser_script_submit(page->scripts, form, submitter, &canceled, missing_required);
    return !*missing_required && !canceled &&
           form_submission_prepare(form, submitter, document_url, base_href, out);
}

bool live_markup_take_validation_hint(struct live_markup *page)
{
    return page && browser_script_take_validation_hint(page->scripts);
}

bool live_markup_form_changed(struct live_markup *page, const char *node_id)
{
    return page && browser_script_form_changed(page->scripts, node_id);
}

bool live_markup_click(struct live_markup *page, const char *node_id, bool *canceled)
{
    *canceled = false;
    return page && browser_script_click(page->scripts, node_id, canceled);
}

bool live_markup_link_url(struct live_markup *page, const char *node_id, const char *document,
                          const char *base_href, char *out, size_t capacity)
{
    lxb_dom_node_t *node = live_control(page, node_id);
    for (; node; node = node->parent) {
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT ||
            (node->local_name != LXB_TAG_A && node->local_name != LXB_TAG_AREA))
            continue;
        char href[BROWSER_URL_BYTES], base[BROWSER_URL_BYTES];
        if (!read_attribute(node, "href", href, sizeof(href)) || !href[0])
            return false;
        const char *against = document && *document ? document : NULL;
        if (against && base_href && *base_href && !resolve_page_link(against, base_href, base, sizeof(base)))
            against = base;
        return resolve_page_link(against, href, out, capacity) == 0;
    }
    return false;
}

void live_markup_close(struct live_markup *page)
{
    if (!page)
        return;
    browser_script_close(page->scripts);
    if (page->document)
        lxb_html_document_destroy(page->document);
    free(page);
}

void render_html_test(const char *html, size_t length, char *out, size_t capacity)
{
    render_document(html, length, out, capacity, NULL, true, NULL, NULL, NULL);
}

void render_html(const char *html, size_t length, char *out, size_t capacity)
{
    render_html_with_links(html, length, out, capacity, NULL);
}
