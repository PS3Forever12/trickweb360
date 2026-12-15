/* SPDX-License-Identifier: GPL-2.0-only */
#include "form_submission.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef __XSDK__
#include <xsdk/log.h>
#endif

#include <lexbor/dom/interfaces/element.h>
#include <lexbor/dom/interfaces/node.h>
#include <lexbor/tag/tag.h>

enum { FORM_FIELDS = 64, FORM_BYTES = 64 * 1024 };

/* A6: строки формы — новые префиксы formdata: и form: file field skipped. */
static void form_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void form_log(const char *format, ...)
{
    char line[256];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
#ifdef __XSDK__
    xsdk_log_write("%s", line);
#else
    printf("%s\n", line);
#endif
}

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

static lxb_dom_node_t *form_owner(lxb_dom_node_t *node, lxb_dom_node_t *root)
{
    if (has_attr(node, "form")) {
        const char *owner = attr(node, "form");
        if (!owner || !*owner)
            return NULL;
        for (lxb_dom_node_t *p = root; p; p = next_in(p, root)) {
            const char *id = attr(p, "id");
            if (id && !strcmp(owner, id))
                return tag(p, LXB_TAG_FORM) ? p : NULL;
        }
        return NULL;
    }
    for (lxb_dom_node_t *p = node->parent; p; p = p->parent)
        if (tag(p, LXB_TAG_FORM))
            return p;
    return NULL;
}

static bool same(const char *text, const char *expected)
{
    return text && !strcasecmp(text, expected);
}

static bool enabled_option(lxb_dom_node_t *node);

lxb_dom_node_t *form_option_select(lxb_dom_node_t *option)
{
    if (!tag(option, LXB_TAG_OPTION))
        return NULL;
    lxb_dom_node_t *select = option->parent;
    if (tag(select, LXB_TAG_OPTGROUP))
        select = select->parent;
    return tag(select, LXB_TAG_SELECT) ? select : NULL;
}

enum form_control_kind form_control_kind(lxb_dom_node_t *node)
{
    if (tag(node, LXB_TAG_OPTION)) {
        lxb_dom_node_t *select = form_option_select(node);
        return select && has_attr(select, "multiple") && !disabled(select) && enabled_option(node)
               ? FORM_CONTROL_OPTION : FORM_CONTROL_NONE;
    }
    if ((!tag(node, LXB_TAG_INPUT) && !tag(node, LXB_TAG_TEXTAREA) && !tag(node, LXB_TAG_BUTTON) &&
         !tag(node, LXB_TAG_SELECT)) ||
        disabled(node))
        return FORM_CONTROL_NONE;
    if (tag(node, LXB_TAG_SELECT))
        return has_attr(node, "multiple") ? FORM_CONTROL_NONE : FORM_CONTROL_SELECT;
    const char *type = attr(node, "type");
    if (tag(node, LXB_TAG_BUTTON))
        return same(type, "button") || same(type, "reset") ? FORM_CONTROL_NONE : FORM_CONTROL_SUBMIT;
    if (tag(node, LXB_TAG_INPUT) && same(type, "submit"))
        return FORM_CONTROL_SUBMIT;
    if (same(type, "checkbox"))
        return FORM_CONTROL_CHECKBOX;
    if (same(type, "radio"))
        return FORM_CONTROL_RADIO;
    if (has_attr(node, "readonly"))
        return FORM_CONTROL_NONE;
    if (tag(node, LXB_TAG_INPUT) && same(type, "password"))
        return FORM_CONTROL_PASSWORD;
    if (tag(node, LXB_TAG_TEXTAREA) || !type || !*type || same(type, "text") ||
        same(type, "email") || same(type, "search") || same(type, "tel") || same(type, "url"))
        return FORM_CONTROL_TEXT;
    return FORM_CONTROL_NONE;
}

static bool enabled_option(lxb_dom_node_t *node)
{
    return tag(node, LXB_TAG_OPTION) && !has_attr(node, "disabled") &&
           !(tag(node->parent, LXB_TAG_OPTGROUP) && has_attr(node->parent, "disabled"));
}

static bool select_lists_options(lxb_dom_node_t *select)
{
    const char *size = attr(select, "size");
    return has_attr(select, "multiple") || (size && strtol(size, NULL, 10) > 1);
}

lxb_dom_node_t *form_selected_option(lxb_dom_node_t *select)
{
    if (!tag(select, LXB_TAG_SELECT) || has_attr(select, "data-xbw-no-selection"))
        return NULL;
    lxb_dom_node_t *first = NULL, *selected = NULL;
    for (lxb_dom_node_t *node = select->first_child; node; node = next_in(node, select)) {
        if (tag(node, LXB_TAG_OPTION) && has_attr(node, "selected"))
            selected = node;
        if (selected && has_attr(select, "multiple"))
            return selected;
        if (!first && enabled_option(node))
            first = node;
    }
    return selected || select_lists_options(select) ? selected : first;
}

static bool set_boolean(lxb_dom_node_t *node, const char *name, bool value)
{
    lxb_dom_element_t *element = lxb_dom_interface_element(node);
    if (!value) {
        lxb_dom_element_remove_attribute(element, (const lxb_char_t *)name, strlen(name));
        return true;
    }
    return lxb_dom_element_set_attribute(element, (const lxb_char_t *)name, strlen(name),
                                         (const lxb_char_t *)"", 0) != NULL;
}

bool form_control_disabled(lxb_dom_node_t *node)
{
    if (tag(node, LXB_TAG_OPTION)) {
        lxb_dom_node_t *select = form_option_select(node);
        return !enabled_option(node) || (select && disabled(select));
    }
    return (tag(node, LXB_TAG_INPUT) || tag(node, LXB_TAG_TEXTAREA) || tag(node, LXB_TAG_BUTTON) ||
            tag(node, LXB_TAG_SELECT)) && disabled(node);
}

bool form_control_checked(lxb_dom_node_t *node)
{
    return has_attr(node, "checked");
}

static lxb_dom_node_t *tree_root(lxb_dom_node_t *node)
{
    while (node->parent)
        node = node->parent;
    return node;
}

static bool same_radio_group(lxb_dom_node_t *node, lxb_dom_node_t *peer, lxb_dom_node_t *root)
{
    if (node == peer || !tag(peer, LXB_TAG_INPUT) || !same(attr(peer, "type"), "radio"))
        return false;
    const char *name = attr(node, "name"), *other = attr(peer, "name");
    return name && *name && other && !strcmp(name, other) && form_owner(node, root) == form_owner(peer, root);
}

lxb_dom_node_t *form_checked_radio_peer(lxb_dom_node_t *node)
{
    lxb_dom_node_t *root = tree_root(node);
    for (lxb_dom_node_t *p = root; p; p = next_in(p, root))
        if (has_attr(p, "checked") && same_radio_group(node, p, root))
            return p;
    return NULL;
}

void form_restore_checked(lxb_dom_node_t *node, bool checked, lxb_dom_node_t *peer)
{
    set_boolean(node, "checked", checked);
    if (peer && tree_root(node) == tree_root(peer) && same_radio_group(node, peer, tree_root(node)))
        set_boolean(peer, "checked", true);
}

bool form_control_activate(lxb_dom_node_t *node)
{
    const enum form_control_kind kind = form_control_kind(node);
    if (kind == FORM_CONTROL_CHECKBOX)
        return set_boolean(node, "checked", !has_attr(node, "checked"));
    if (kind == FORM_CONTROL_OPTION)
        return set_boolean(node, "selected", !has_attr(node, "selected"));
    if (kind == FORM_CONTROL_RADIO) {
        if (has_attr(node, "checked"))
            return false;
        lxb_dom_node_t *root = tree_root(node);
        if (!set_boolean(node, "checked", true))
            return false;
        for (lxb_dom_node_t *p = root; p; p = next_in(p, root))
            if (has_attr(p, "checked") && same_radio_group(node, p, root))
                set_boolean(p, "checked", false);
        return true;
    }
    if (kind != FORM_CONTROL_SELECT)
        return false;
    lxb_dom_node_t *current = form_selected_option(node), *first = NULL, *next = NULL;
    bool passed = !current;
    for (lxb_dom_node_t *p = node->first_child; p; p = next_in(p, node)) {
        if (enabled_option(p)) {
            if (!first)
                first = p;
            if (passed) {
                next = p;
                break;
            }
        }
        if (p == current)
            passed = true;
    }
    if (!next)
        next = first;
    if (!next || next == current || !set_boolean(next, "selected", true))
        return false;
    set_boolean(node, "data-xbw-no-selection", false);
    for (lxb_dom_node_t *p = node->first_child; p; p = next_in(p, node))
        if (p != next && tag(p, LXB_TAG_OPTION) && has_attr(p, "selected"))
            set_boolean(p, "selected", false);
    return true;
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

lxb_dom_node_t *form_control_owner(lxb_dom_node_t *node)
{
    lxb_dom_node_t *root = node;
    while (root->parent)
        root = root->parent;
    return form_owner(node, root);
}

lxb_dom_node_t *form_submitter_owner(lxb_dom_node_t *submitter)
{
    return form_control_kind(submitter) == FORM_CONTROL_SUBMIT ?
        form_control_owner(submitter) : NULL;
}

static bool radio_is_missing(lxb_dom_node_t *radio, lxb_dom_node_t *form, lxb_dom_node_t *root)
{
    if (has_attr(radio, "checked"))
        return false;
    bool required = has_attr(radio, "required");
    const char *name = attr(radio, "name");
    if (!name || !*name)
        return required;
    for (lxb_dom_node_t *node = root; node; node = next_in(node, root)) {
        if (!tag(node, LXB_TAG_INPUT) || !same(attr(node, "type"), "radio"))
            continue;
        const char *other = attr(node, "name");
        if (!other || strcmp(name, other) || form_owner(node, root) != form)
            continue;
        if (has_attr(node, "checked"))
            return false;
        required |= has_attr(node, "required");
    }
    return required;
}

static bool text_is_empty(lxb_dom_node_t *node, bool ignore_whitespace)
{
    size_t length = 0;
    lxb_char_t *text = lxb_dom_node_text_content(node, &length);
    bool empty = !length;
    if (text) {
        if (ignore_whitespace)
            empty = strspn((const char *)text, " \t\n\r\f") == length;
        lxb_dom_document_destroy_text(node->owner_document, text);
    }
    return empty;
}

static bool select_is_missing(lxb_dom_node_t *select)
{
    lxb_dom_node_t *option = form_selected_option(select);
    if (!option)
        return true;
    if (select_lists_options(select))
        return false;
    /* Only the first option can be the placeholder, and it must be a direct child. */
    lxb_dom_node_t *first = select->first_child;
    while (first && !tag(first, LXB_TAG_OPTION))
        first = next_in(first, select);
    if (option != first || option->parent != select)
        return false;
    const char *value = attr(option, "value");
    return value ? !*value : text_is_empty(option, true);
}

static bool control_is_missing(lxb_dom_node_t *node, lxb_dom_node_t *form, lxb_dom_node_t *root)
{
    if (form_control_kind(node) == FORM_CONTROL_RADIO)
        return radio_is_missing(node, form, root);
    if (!has_attr(node, "required") || disabled(node))
        return false;
    if (tag(node, LXB_TAG_SELECT))
        return select_is_missing(node);
    switch (form_control_kind(node)) {
    case FORM_CONTROL_CHECKBOX:
        return !has_attr(node, "checked");
    case FORM_CONTROL_TEXT:
    case FORM_CONTROL_PASSWORD: {
        const char *value = attr(node, "value");
        return tag(node, LXB_TAG_TEXTAREA) ? text_is_empty(node, false) : !value || !*value;
    }
    default:
        return false;
    }
}

bool form_visit_invalid(lxb_dom_node_t *target, form_invalid_callback callback, void *context)
{
    if (!target)
        return false;
    lxb_dom_node_t *root = target;
    while (root->parent)
        root = root->parent;
    if (!tag(target, LXB_TAG_FORM)) {
        if (!control_is_missing(target, form_owner(target, root), root))
            return false;
        if (callback)
            callback(target, context);
        return true;
    }
    bool missing = false;
    for (lxb_dom_node_t *node = root; node; node = next_in(node, root)) {
        if (!(tag(node, LXB_TAG_INPUT) || tag(node, LXB_TAG_TEXTAREA) || tag(node, LXB_TAG_SELECT)) ||
            form_owner(node, root) != target || !control_is_missing(node, target, root))
            continue;
        if (!callback)
            return true;
        missing = true;
        callback(node, context);
    }
    return missing;
}

bool form_skips_validation(lxb_dom_node_t *form, lxb_dom_node_t *submitter)
{
    return has_attr(form, "novalidate") || has_attr(submitter, "formnovalidate");
}

bool form_required_missing(lxb_dom_node_t *form, lxb_dom_node_t *submitter)
{
    return tag(form, LXB_TAG_FORM) && !form_skips_validation(form, submitter) &&
           form_visit_invalid(form, NULL, NULL);
}

bool form_submission_from_button(lxb_dom_node_t *submitter, const char *document_url,
                                 const char *base_href, struct form_submission *out)
{
    return form_submission_prepare(form_submitter_owner(submitter), submitter,
                                   document_url, base_href, out);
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
    if (!has_attr(select, "multiple")) {
        lxb_dom_node_t *option = form_selected_option(select);
        if (!enabled_option(option))
            return true;
        const char *value = attr(option, "value");
        return value ? add_field(out, name, value, left) : add_text_node(out, name, option, left);
    }
    for (lxb_dom_node_t *node = select->first_child; node; node = next_in(node, select)) {
        if (!enabled_option(node) || !has_attr(node, "selected"))
            continue;
        const char *value = attr(node, "value");
        if (!(value ? add_field(out, name, value, left) : add_text_node(out, name, node, left)))
            return false;
    }
    return true;
}

static bool gather(struct form_submission *out, lxb_dom_node_t *form, lxb_dom_node_t *submitter,
                   lxb_dom_node_t *root)
{
    size_t left = FORM_BYTES;
    for (lxb_dom_node_t *node = root; node; node = next_in(node, root)) {
        const bool input = tag(node, LXB_TAG_INPUT), button = tag(node, LXB_TAG_BUTTON);
        const bool textarea = tag(node, LXB_TAG_TEXTAREA), select = tag(node, LXB_TAG_SELECT);
        if ((!input && !button && !textarea && !select) || form_owner(node, root) != form || disabled(node))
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
        /* A6: файловые поля на этом этапе пропускаем с логом; image-координаты
         * без пользовательского ввода не отправляем. */
        if (same(type, "file")) {
            form_log("form: file field skipped name=%s", name);
            continue;
        }
        if (same(type, "image"))
            continue;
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

/* A6: text/plain — строки name=value с переводом строки, без %-кодирования. */
static bool encode_text_plain(struct form_submission *out, char *body, size_t size)
{
    char *next = body;
    const char *end = body + size - 1;
    for (size_t i = 0; i < out->count; ++i) {
        const char *parts[3] = { out->fields[i].name, "=", out->fields[i].value };
        for (int p = 0; p < 3; ++p) {
            const char *text = parts[p] ? parts[p] : "";
            while (*text) {
                if (*text == '\r' || *text == '\n') {
                    if (*text == '\r' && text[1] == '\n')
                        ++text;
                    if (end - next < 2)
                        return false;
                    *next++ = '\r';
                    *next++ = '\n';
                } else {
                    if (next == end)
                        return false;
                    *next++ = *text;
                }
                ++text;
            }
        }
        if (end - next < 2)
            return false;
        *next++ = '\r';
        *next++ = '\n';
    }
    *next = 0;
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
    free((void *)out->request.headers);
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
                      form_owner(submitter, root) != form || disabled(submitter)))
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
    if (same(method, "dialog"))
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
    {
        const char *enctype_name = out->post ?
            (same(encoding, "multipart/form-data") ? "multipart/form-data" :
             same(encoding, "text/plain") ? "text/plain" : "application/x-www-form-urlencoded") :
            "application/x-www-form-urlencoded";
        form_log("formdata: fields=%zu enctype=%s", out->count, enctype_name);
    }
    if (out->post) {
        if (same(encoding, "multipart/form-data")) {
            out->request.method = WEB_REQUEST_POST_MULTIPART;
            out->request.fields = out->fields;
            out->request.field_count = out->count;
        } else if (same(encoding, "text/plain")) {
            const size_t max_body = 256 * 1024;
            char *body = malloc(max_body);
            out->request.body = body;
            if (!body || !encode_text_plain(out, body, max_body))
                goto fail;
            out->request.method = WEB_REQUEST_POST_URLENCODED;
            out->request.body_size = strlen(body);
            char *headers = malloc(32);
            if (!headers)
                goto fail;
            strcpy(headers, "Content-Type: text/plain");
            out->request.headers = headers;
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
        char fragment[sizeof(out->url)] = "";
        const char *hash = strchr(out->url, '#');
        if (hash)
            strcpy(fragment, hash);
        char *query = out->url + strcspn(out->url, "?#");
        const size_t space = sizeof(out->url) - (size_t)(query - out->url);
        const size_t fragment_size = strlen(fragment);
        if (space < fragment_size + 2)
            goto fail;
        *query++ = '?';
        if (!encode(out, query, space - fragment_size - 1))
            goto fail;
        strcat(query, fragment);
    }
    return true;

fail:
    form_submission_free(out);
    return false;
}

bool form_collect_fields(lxb_dom_node_t *form, lxb_dom_node_t *submitter,
                         struct form_submission *out)
{
    *out = (struct form_submission){0};
    if (!form || !tag(form, LXB_TAG_FORM))
        return false;
    lxb_dom_node_t *root = form;
    while (root->parent)
        root = root->parent;
    out->fields = calloc(FORM_FIELDS, sizeof(*out->fields));
    if (!out->fields)
        return false;
    if (!gather(out, form, submitter, root)) {
        form_submission_free(out);
        return false;
    }
    const char *encoding = attr(form, "enctype");
    const char *enctype_name = same(encoding, "multipart/form-data") ? "multipart/form-data" :
                               same(encoding, "text/plain") ? "text/plain" :
                               "application/x-www-form-urlencoded";
    form_log("formdata: fields=%zu enctype=%s", out->count, enctype_name);
    return true;
}
