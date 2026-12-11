#include "form_submission.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <lexbor/dom/interfaces/element.h>
#include <lexbor/dom/interfaces/node.h>
#include <lexbor/tag/tag.h>

enum { FORM_FIELDS = 64, FORM_BYTES = 64 * 1024 };

static bool tag(const lxb_dom_node_t *node, lxb_tag_id_t id)
{
    return node && node->type == LXB_DOM_NODE_TYPE_ELEMENT && node->local_name == id;
}

static const char *attr(lxb_dom_node_t *node, const char *name)
{
    if (!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT)
        return NULL;
    return (const char *)lxb_dom_element_get_attribute(lxb_dom_interface_element(node),
        (const lxb_char_t *)name, strlen(name), NULL);
}

static bool has_attr(lxb_dom_node_t *node, const char *name)
{
    return node && node->type == LXB_DOM_NODE_TYPE_ELEMENT &&
           lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
               (const lxb_char_t *)name, strlen(name));
}

static bool ancestor(lxb_dom_node_t *parent, lxb_dom_node_t *node)
{
    for (; node; node = node->parent)
        if (node == parent)
            return true;
    return false;
}

static bool disabled(lxb_dom_node_t *node)
{
    if (has_attr(node, "disabled"))
        return true;
    for (lxb_dom_node_t *p = node->parent; p; p = p->parent) {
        if (!tag(p, LXB_TAG_FIELDSET) || !has_attr(p, "disabled"))
            continue;
        lxb_dom_node_t *legend = p->first_child;
        while (legend && !tag(legend, LXB_TAG_LEGEND))
            legend = legend->next;
        if (!legend || !ancestor(legend, node))
            return true;
    }
    return false;
}

static lxb_dom_node_t *next_in(lxb_dom_node_t *node, lxb_dom_node_t *root)
{
    if (node->first_child)
        return node->first_child;
    for (; node && node != root; node = node->parent)
        if (node->next)
            return node->next;
    return NULL;
}

static bool belongs_to(lxb_dom_node_t *node, lxb_dom_node_t *form, lxb_dom_node_t *root)
{
    const char *owner = attr(node, "form");
    if (owner) {
        if (!*owner)
            return false;
        for (lxb_dom_node_t *p = root; p; p = next_in(p, root)) {
            const char *id = attr(p, "id");
            if (id && !strcmp(owner, id))
                return p == form;
        }
        return false;
    }
    for (lxb_dom_node_t *p = node->parent; p; p = p->parent)
        if (tag(p, LXB_TAG_FORM))
            return p == form;
    return false;
}

static bool same(const char *text, const char *expected)
{
    return text && !strcasecmp(text, expected);
}

enum form_control_kind form_control_kind(lxb_dom_node_t *node)
{
    if ((!tag(node, LXB_TAG_INPUT) && !tag(node, LXB_TAG_TEXTAREA) && !tag(node, LXB_TAG_BUTTON)) ||
        disabled(node))
        return FORM_CONTROL_NONE;
    const char *type = attr(node, "type");
    if (tag(node, LXB_TAG_BUTTON))
        return same(type, "button") || same(type, "reset") ? FORM_CONTROL_NONE : FORM_CONTROL_SUBMIT;
    if (tag(node, LXB_TAG_INPUT) && same(type, "submit"))
        return FORM_CONTROL_SUBMIT;
    if (has_attr(node, "readonly"))
        return FORM_CONTROL_NONE;
    if (tag(node, LXB_TAG_INPUT) && same(type, "password"))
        return FORM_CONTROL_PASSWORD;
    if (tag(node, LXB_TAG_TEXTAREA) || !type || !*type || same(type, "text") ||
        same(type, "email") || same(type, "search") || same(type, "tel") || same(type, "url"))
        return FORM_CONTROL_TEXT;
    return FORM_CONTROL_NONE;
}

const char *form_control_node_id(lxb_dom_node_t *node)
{
    return attr(node, "data-xbw-node");
}

bool form_control_set_value(lxb_dom_node_t *node, const char *value)
{
    const enum form_control_kind kind = form_control_kind(node);
    if ((kind != FORM_CONTROL_TEXT && kind != FORM_CONTROL_PASSWORD) || strlen(value) >= 512)
        return false;
    if (tag(node, LXB_TAG_TEXTAREA))
        return lxb_dom_node_text_content_set(node, (const lxb_char_t *)value, strlen(value)) == LXB_STATUS_OK;
    return lxb_dom_element_set_attribute(lxb_dom_interface_element(node),
        (const lxb_char_t *)"value", 5, (const lxb_char_t *)value, strlen(value)) != NULL;
}

bool form_submission_from_button(lxb_dom_node_t *submitter, const char *document_url,
                                 const char *base_href, struct form_submission *out)
{
    *out = (struct form_submission){0};
    if (form_control_kind(submitter) != FORM_CONTROL_SUBMIT)
        return false;
    const char *owner = attr(submitter, "form");
    lxb_dom_node_t *form = submitter->parent;
    if (owner) {
        lxb_dom_node_t *root = submitter;
        while (root->parent)
            root = root->parent;
        form = NULL;
        for (lxb_dom_node_t *node = root; node; node = next_in(node, root)) {
            const char *id = attr(node, "id");
            if (id && !strcmp(owner, id)) {
                form = node;
                break;
            }
        }
    } else {
        while (form && !tag(form, LXB_TAG_FORM))
            form = form->parent;
    }
    return form_submission_prepare(form, submitter, document_url, base_href, out);
}

static bool add_field(struct form_submission *out, const char *name, const char *value, size_t *left)
{
    if (!value)
        value = "";
    size_t name_len = strnlen(name, 1025), len = strnlen(value, FORM_BYTES + 1);
    if (out->count >= FORM_FIELDS || name_len > 1024 || len > *left || name_len > *left - len)
        return false;
    char *key = strdup(name), *text = strdup(value);
    if (!key || !text) {
        free(key);
        free(text);
        return false;
    }
    out->fields[out->count++] = (struct web_form_field){key, text, len};
    *left -= name_len + len;
    return true;
}

static bool add_text_node(struct form_submission *out, const char *name, lxb_dom_node_t *node, size_t *left)
{
    size_t len = 0;
    lxb_char_t *text = lxb_dom_node_text_content(node, &len);
    bool ok = len <= *left && add_field(out, name, (const char *)text, left);
    if (text)
        lxb_dom_document_destroy_text(node->owner_document, text);
    return ok;
}

static bool collect_select(struct form_submission *out, const char *name, lxb_dom_node_t *select, size_t *left)
{
    const bool multiple = has_attr(select, "multiple");
    lxb_dom_node_t *selected = NULL, *first = NULL;
    for (lxb_dom_node_t *node = select->first_child; node; node = next_in(node, select)) {
        if (!tag(node, LXB_TAG_OPTION) || has_attr(node, "disabled") ||
            (tag(node->parent, LXB_TAG_OPTGROUP) && has_attr(node->parent, "disabled")))
            continue;
        if (!first)
            first = node;
        if (!has_attr(node, "selected"))
            continue;
        if (!multiple) {
            selected = node;
            continue;
        }
        const char *value = attr(node, "value");
        if (!(value ? add_field(out, name, value, left) : add_text_node(out, name, node, left)))
            return false;
    }
    if (multiple)
        return true;
    if (!selected)
        selected = first;
    if (!selected)
        return true;
    const char *value = attr(selected, "value");
    return value ? add_field(out, name, value, left) : add_text_node(out, name, selected, left);
}

static bool gather(struct form_submission *out, lxb_dom_node_t *form, lxb_dom_node_t *submitter,
                   lxb_dom_node_t *root)
{
    size_t left = FORM_BYTES;
    for (lxb_dom_node_t *node = root; node; node = next_in(node, root)) {
        const bool input = tag(node, LXB_TAG_INPUT), button = tag(node, LXB_TAG_BUTTON);
        const bool textarea = tag(node, LXB_TAG_TEXTAREA), select = tag(node, LXB_TAG_SELECT);
        if ((!input && !button && !textarea && !select) || !belongs_to(node, form, root) || disabled(node))
            continue;
        const char *name = attr(node, "name");
        if (!name || !*name)
            continue;
        if (select) {
            if (!collect_select(out, name, node, &left))
                return false;
            continue;
        }
        if (textarea) {
            if (!add_text_node(out, name, node, &left))
                return false;
            continue;
        }
        const char *type = attr(node, "type"), *value = attr(node, "value");
        if (same(type, "reset") || same(type, "button"))
            continue;
        if ((button || same(type, "submit") || same(type, "image")) && node != submitter)
            continue;
        // File controls and image coordinates require native user-input state.
        if (same(type, "file") || same(type, "image"))
            return false;
        if (input && (same(type, "checkbox") || same(type, "radio"))) {
            if (!has_attr(node, "checked"))
                continue;
            if (!value)
                value = "on";
        }
        if (!add_field(out, name, value, &left))
            return false;
    }
    return true;
}

static bool append_encoded(char **out, const char *end, const char *value)
{
    static const char hex[] = "0123456789ABCDEF";
    while (*value) {
        unsigned char c = (unsigned char)*value++;
        if (c == '\r' || c == '\n') {
            if (c == '\r' && *value == '\n')
                ++value;
            if (end - *out < 6)
                return false;
            memcpy(*out, "%0D%0A", 6);
            *out += 6;
        } else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || strchr("*-._ ", c)) {
            if (*out == end)
                return false;
            *(*out)++ = c == ' ' ? '+' : (char)c;
        } else {
            if (end - *out < 3)
                return false;
            *(*out)++ = '%';
            *(*out)++ = hex[c >> 4];
            *(*out)++ = hex[c & 15];
        }
    }
    return true;
}

static bool encode(struct form_submission *out, char *body, size_t size)
{
    char *next = body;
    const char *end = body + size - 1;
    for (size_t i = 0; i < out->count; ++i) {
        if (i) {
            if (next == end)
                return false;
            *next++ = '&';
        }
        if (!append_encoded(&next, end, out->fields[i].name) || next == end)
            return false;
        *next++ = '=';
        if (!append_encoded(&next, end, out->fields[i].value))
            return false;
    }
    *next = 0;
    return true;
}

void form_submission_free(struct form_submission *out)
{
    for (size_t i = 0; i < out->count; ++i) {
        free((void *)out->fields[i].name);
        free((void *)out->fields[i].value);
    }
    free(out->fields);
    free((void *)out->request.body);
    *out = (struct form_submission){0};
}

bool form_submission_prepare(lxb_dom_node_t *form, lxb_dom_node_t *submitter,
                             const char *document_url, const char *base_href,
                             struct form_submission *out)
{
    *out = (struct form_submission){0};
    if (!tag(form, LXB_TAG_FORM) || !document_url)
        return false;
    lxb_dom_node_t *root = form;
    while (root->parent)
        root = root->parent;
    if (submitter && (!(tag(submitter, LXB_TAG_INPUT) || tag(submitter, LXB_TAG_BUTTON)) ||
                      !belongs_to(submitter, form, root) || disabled(submitter)))
        return false;
    const char *submit_type = attr(submitter, "type");
    if (submitter && ((tag(submitter, LXB_TAG_INPUT) && !same(submit_type, "submit")) ||
                      same(submit_type, "button") || same(submit_type, "reset")))
        return false;
    const char *method = attr(submitter, "formmethod"), *action = attr(submitter, "formaction");
    const char *encoding = attr(submitter, "formenctype");
    if (!method) method = attr(form, "method");
    if (!action) action = attr(form, "action");
    if (!encoding) encoding = attr(form, "enctype");
    if (same(method, "dialog") || (same(method, "post") && same(encoding, "text/plain")))
        return false;
    out->post = same(method, "post");
    char base[512];
    if (normalize_page_url(document_url, out->url, sizeof(out->url)))
        return false;
    if (action && *action) {
        if (!base_href || !*base_href || resolve_page_link(out->url, base_href, base, sizeof(base)))
            strcpy(base, out->url);
        if (resolve_page_link(base, action, out->url, sizeof(out->url)))
            return false;
    }
    if (strncasecmp(out->url, "https://", 8) &&
        (strncasecmp(out->url, "http://", 7) || !strncasecmp(document_url, "https://", 8)))
        return false;
    out->fields = calloc(FORM_FIELDS, sizeof(*out->fields));
    if (!out->fields || !gather(out, form, submitter, root))
        goto fail;
    if (out->post) {
        if (same(encoding, "multipart/form-data")) {
            out->request.method = WEB_REQUEST_POST_MULTIPART;
            out->request.fields = out->fields;
            out->request.field_count = out->count;
        } else {
            const size_t max_body = 256 * 1024;
            char *body = malloc(max_body);
            out->request.body = body;
            if (!body || !encode(out, body, max_body))
                goto fail;
            out->request.method = WEB_REQUEST_POST_URLENCODED;
            out->request.body_size = strlen(body);
        }
    } else {
        char *query = out->url + strcspn(out->url, "?#");
        size_t space = sizeof(out->url) - (size_t)(query - out->url);
        if (space < 2)
            goto fail;
        *query++ = '?';
        if (!encode(out, query, space - 1))
            goto fail;
    }
    return true;

fail:
    form_submission_free(out);
    return false;
}
