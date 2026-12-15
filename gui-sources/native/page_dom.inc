/* SPDX-License-Identifier: GPL-2.0-only */
/* Lexbor owns every handle until the document closes, including detached nodes. */
static lxb_dom_node_t *dom_handle(struct script_run *run, const char *key)
{
    char *end;
    const unsigned long slot = strtoul(key + 1, &end, 10);
    return key[0] == '@' && key[1] && !*end && slot && slot <= run->handle_count ?
           run->handles[slot - 1] : NULL;
}

static JSValue dom_wrap(JSContext *ctx, struct script_run *run, lxb_dom_node_t *node)
{
    if (!node)
        return JS_NULL;
    size_t i = 0;
    while (i < run->handle_count && run->handles[i] != node)
        ++i;
    if (i == run->handle_count) {
        if (i == DOM_HANDLES)
            return JS_ThrowRangeError(ctx, "DOM handle budget exceeded");
        run->handles[run->handle_count++] = node;
    }
    char key[16];
    snprintf(key, sizeof(key), "@%u", (unsigned)i + 1);
    return JS_NewString(ctx, key);
}

static bool dom_charge(struct script_run *run, size_t bytes)
{
    if (bytes > DOM_BYTES - run->dom_bytes)
        return false;
    run->dom_bytes += bytes;
    return true;
}

static bool dom_set_text(struct script_run *run, lxb_dom_node_t *node, const lxb_char_t *text, size_t size)
{
    if ((node->type != LXB_DOM_NODE_TYPE_ELEMENT && node->type != LXB_DOM_NODE_TYPE_TEXT &&
         node->type != LXB_DOM_NODE_TYPE_DOCUMENT_FRAGMENT) ||
        !dom_charge(run, size + 96))
        return false;
    if (node->type == LXB_DOM_NODE_TYPE_TEXT)
        return lxb_dom_node_text_content_set(node, text, size) == LXB_STATUS_OK;
    lxb_dom_node_t *created = size ?
        lxb_dom_interface_node(lxb_dom_document_create_text_node(run->document, text, size)) : NULL;
    if (size && !created)
        return false;
    while (node->first_child)
        lxb_dom_node_remove(node->first_child);
    if (created)
        lxb_dom_node_insert_child(node, created);
    return true;
}

static lxb_dom_node_t *dom_argument(JSContext *ctx, struct script_run *run, JSValueConst value)
{
    const char *key = JS_ToCString(ctx, value);
    if (!key)
        return NULL;
    lxb_dom_node_t *node = *key == '@' ? dom_handle(run, key) : NULL;
    JS_FreeCString(ctx, key);
    return node;
}

struct dom_matches {
    JSContext *ctx;
    struct script_run *run;
    JSValue result;
    unsigned count;
    bool failed, first;
};

static lxb_status_t collect_match(lxb_dom_node_t *node, lxb_css_selector_specificity_t specificity, void *data)
{
    (void)specificity;
    struct dom_matches *matches = data;
    JSValue wrapped = dom_wrap(matches->ctx, matches->run, node);
    if (JS_IsException(wrapped) ||
        JS_SetPropertyUint32(matches->ctx, matches->result, matches->count, wrapped) < 0) {
        matches->failed = true;
        return LXB_STATUS_STOP;
    }
    ++matches->count;
    return matches->first ? LXB_STATUS_STOP : LXB_STATUS_OK;
}

static JSValue dom_query(JSContext *ctx, struct script_run *run, lxb_dom_node_t *root, JSValueConst value, bool first, bool match_self)
{
    size_t len;
    const char *key = JS_ToCStringLen(ctx, &len, value);
    if (!key)
        return JS_EXCEPTION;
    if (!len || len > 1024 || memchr(key, 0, len)) {
        JS_FreeCString(ctx, key);
        return JS_ThrowSyntaxError(ctx, "Invalid selector");
    }
    lxb_css_memory_t *memory = lxb_css_memory_create();
    lxb_css_parser_t *parser = lxb_css_parser_create();
    lxb_selectors_t *selectors = lxb_selectors_create();
    struct dom_matches matches = {ctx, run, JS_NewArray(ctx), 0, false, first};
    bool valid = !JS_IsException(matches.result) && memory && parser && selectors &&
        lxb_css_memory_init(memory, 32) == LXB_STATUS_OK &&
        lxb_css_parser_init(parser, NULL) == LXB_STATUS_OK &&
        lxb_selectors_init(selectors) == LXB_STATUS_OK;
    if (valid) {
        lxb_css_parser_memory_set(parser, memory);
        lxb_css_selector_list_t *list = lxb_css_selectors_parse(parser, (const lxb_char_t *)key, len);
        const lxb_status_t result = list ?
            (match_self ? lxb_selectors_match_node(selectors, root, list, collect_match, &matches) :
                          lxb_selectors_find(selectors, root, list, collect_match, &matches)) :
            LXB_STATUS_ERROR;
        valid = result == LXB_STATUS_OK || (first && result == LXB_STATUS_STOP);
    }
    JS_FreeCString(ctx, key);
    if (selectors)
        lxb_selectors_destroy(selectors, true);
    if (parser)
        lxb_css_parser_destroy(parser, true);
    if (memory)
        lxb_css_memory_destroy(memory, true);
    if (matches.failed || JS_IsException(matches.result)) {
        JS_FreeValue(ctx, matches.result);
        return JS_EXCEPTION;
    }
    if (!valid) {
        JS_FreeValue(ctx, matches.result);
        return JS_ThrowSyntaxError(ctx, "Invalid or unsupported selector");
    }
    return matches.result;
}

struct dom_serialization {
    char text[16 * 1024];
    size_t size;
};

static lxb_status_t append_dom_html(const lxb_char_t *bytes, size_t size, void *opaque)
{
    struct dom_serialization *out = opaque;
    if (size > sizeof(out->text) - out->size)
        return LXB_STATUS_ERROR;
    memcpy(out->text + out->size, bytes, size);
    out->size += size;
    return LXB_STATUS_OK;
}

static bool dom_assign_serials(struct script_run *run, lxb_dom_node_t *fragment)
{
    for (lxb_dom_node_t *child = fragment; child;) {
        if (child->type == LXB_DOM_NODE_TYPE_ELEMENT) {
            char id[16];
            const int length = snprintf(id, sizeof(id), "%u", ++run->node_serial);
            if (!lxb_dom_element_set_attribute(lxb_dom_interface_element(child),
                (const lxb_char_t *)"data-xbw-node", 13, (const lxb_char_t *)id, (size_t)length)) {
                return false;
            }
        }
        if (child->first_child && child->local_name != LXB_TAG_TEMPLATE) {
            child = child->first_child;
        } else {
            while (child != fragment && !child->next)
                child = child->parent;
            child = child == fragment ? NULL : child->next;
        }
    }
    return true;
}

static JSValue dom_location(JSContext *ctx, struct script_run *run, JSValueConst address, JSValueConst base)
{
    CURLU *url = curl_url();
    if (!url)
        return JS_ThrowOutOfMemory(ctx);
    CURLUcode status = curl_url_set(url, CURLUPART_URL, run->address, 0);
    if (JS_IsString(base)) {
        const char *text = JS_ToCString(ctx, base);
        if (!text) {
            curl_url_cleanup(url);
            return JS_EXCEPTION;
        }
        status = curl_url_set(url, CURLUPART_URL, text, 0);
        JS_FreeCString(ctx, text);
    }
    if (!JS_IsNull(address)) {
        const char *text = JS_ToCString(ctx, address);
        if (!text) {
            curl_url_cleanup(url);
            return JS_EXCEPTION;
        }
        status = curl_url_set(url, CURLUPART_URL, text, 0);
        JS_FreeCString(ctx, text);
        if (status != CURLUE_OK) {
            curl_url_cleanup(url);
            return JS_ThrowTypeError(ctx, "Invalid history URL");
        }
    }
    static const char *const keys[] = {"href", "protocol", "hostname", "port", "pathname", "search", "hash"};
    static const CURLUPart parts[] = {CURLUPART_URL, CURLUPART_SCHEME, CURLUPART_HOST, CURLUPART_PORT,
                                      CURLUPART_PATH, CURLUPART_QUERY, CURLUPART_FRAGMENT};
    JSValue object = JS_NewObject(ctx);
    if (!JS_IsException(object)) {
        for (size_t i = 0; i < sizeof(parts) / sizeof(*parts); ++i) {
            char *part = NULL;
            if (status == CURLUE_OK)
                curl_url_get(url, parts[i], &part, CURLU_NO_DEFAULT_PORT);
            const int set = JS_SetPropertyStr(ctx, object, keys[i], JS_NewString(ctx, part ? part : ""));
            curl_free(part);
            if (set < 0) {
                JS_FreeValue(ctx, object);
                object = JS_EXCEPTION;
                break;
            }
        }
    }
    curl_url_cleanup(url);
    return object;
}

static lxb_dom_node_t *dom_parse_fragment(struct script_run *run, lxb_dom_node_t *context,
                                           const char *html, size_t size)
{
    return lxb_html_document_parse_fragment(lxb_html_interface_document(run->document),
        lxb_dom_interface_element(context), (const lxb_char_t *)html, size);
}

static JSValue dom_write(JSContext *ctx, struct script_run *run, JSValueConst value)
{
    size_t size;
    const char *html = JS_ToCStringLen(ctx, &size, value);
    if (!html)
        return JS_EXCEPTION;
    if (size > 4096 || !dom_charge(run, size * 8 + 512)) {
        JS_FreeCString(ctx, html);
        return JS_ThrowRangeError(ctx, "Document write budget exceeded");
    }
    lxb_html_document_t *document = lxb_html_interface_document(run->document);
    lxb_dom_node_t *anchor = run->write_anchor;
    if (!anchor && !run->write_open) {
        lxb_html_document_t *replacement = lxb_html_document_create();
        lxb_dom_node_t *root = NULL, *doctype = NULL;
        bool doctype_ok = true;
        if (replacement && lxb_html_document_parse(replacement, (const lxb_char_t *)html, size)
            == LXB_STATUS_OK) {
            root = lxb_html_document_import_node(document,
                lxb_dom_interface_node(lxb_dom_document_element(&replacement->dom_document)), true);
            if (replacement->dom_document.doctype) {
                doctype = lxb_html_document_import_node(document,
                    lxb_dom_interface_node(replacement->dom_document.doctype), false);
                doctype_ok = doctype != NULL;
            }
        }
        JS_FreeCString(ctx, html);
        if (replacement)
            lxb_html_document_destroy(replacement);
        if (!root || !doctype_ok || !dom_assign_serials(run, root)) {
            if (root)
                lxb_dom_node_destroy_deep(root);
            if (doctype)
                lxb_dom_node_destroy(doctype);
            return JS_ThrowOutOfMemory(ctx);
        }
        lxb_dom_node_t *document_node = lxb_dom_interface_node(run->document);
        while (document_node->first_child)
            lxb_dom_node_remove(document_node->first_child);
        lxb_dom_document_attach_doctype(run->document, (lxb_dom_document_type_t *)doctype);
        if (doctype)
            lxb_dom_node_insert_child(document_node, doctype);
        lxb_dom_document_attach_element(run->document, lxb_dom_interface_element(root));
        lxb_dom_node_insert_child(document_node, root);
        document->head = NULL;
        document->body = NULL;
        for (lxb_dom_node_t *node = root->first_child; node; node = node->next) {
            if (node->local_name == LXB_TAG_HEAD)
                document->head = (lxb_html_head_element_t *)node;
            if (node->local_name == LXB_TAG_BODY)
                document->body = (lxb_html_body_element_t *)node;
        }
        run->write_open = true;
    } else {
        lxb_dom_node_t *parent = anchor ? anchor->parent : lxb_dom_interface_node(document->body);
        lxb_dom_node_t *fragment = parent && parent->type == LXB_DOM_NODE_TYPE_ELEMENT ?
            dom_parse_fragment(run, parent, html, size) : NULL;
        JS_FreeCString(ctx, html);
        if (!fragment || !dom_assign_serials(run, fragment)) {
            if (fragment)
                lxb_dom_node_destroy_deep(fragment);
            return JS_ThrowTypeError(ctx, "Invalid document insertion point");
        }
        while (fragment->first_child) {
            lxb_dom_node_t *child = fragment->first_child;
            lxb_dom_node_remove(child);
            if (anchor) {
                lxb_dom_node_insert_after(anchor, child);
                anchor = child;
            } else {
                lxb_dom_node_insert_child(parent, child);
            }
        }
        if (run->write_anchor)
            run->write_anchor = anchor;
        lxb_dom_node_destroy(fragment);
    }
    run->changed = true;
    return JS_UNDEFINED;
}

/* A4: внутренний атрибут data-xbw-node не должен попадать в innerHTML:
 * на время сериализации снимаем его с поддерева и возвращаем обратно. */
struct dom_saved_serial {
    lxb_dom_node_t *node;
    char *value;
    size_t length;
};
struct dom_serial_strip {
    struct dom_saved_serial *items;
    size_t count, capacity;
};
static void dom_strip_serials(lxb_dom_node_t *node, struct dom_serial_strip *strip)
{
    if (node->type == LXB_DOM_NODE_TYPE_ELEMENT) {
        size_t length = 0;
        lxb_dom_element_t *element = lxb_dom_interface_element(node);
        const lxb_char_t *value = lxb_dom_element_get_attribute(element,
            (const lxb_char_t *)"data-xbw-node", 13, &length);
        if (value && strip->count < strip->capacity) {
            char *copy = malloc(length + 1);
            if (copy) {
                memcpy(copy, value, length);
                copy[length] = 0;
                strip->items[strip->count].node = node;
                strip->items[strip->count].value = copy;
                strip->items[strip->count].length = length;
                ++strip->count;
                lxb_dom_element_remove_attribute(element, (const lxb_char_t *)"data-xbw-node", 13);
            }
        }
    }
    for (lxb_dom_node_t *child = node->first_child; child; child = child->next)
        dom_strip_serials(child, strip);
}
static void dom_restore_serials(struct dom_serial_strip *strip)
{
    for (size_t i = 0; i < strip->count; ++i)
        lxb_dom_element_set_attribute(lxb_dom_interface_element(strip->items[i].node),
            (const lxb_char_t *)"data-xbw-node", 13,
            (const lxb_char_t *)strip->items[i].value, strip->items[i].length);
    for (size_t i = 0; i < strip->count; ++i)
        free(strip->items[i].value);
    free(strip->items);
}

static JSValue dom_inner_html(JSContext *ctx, struct script_run *run, lxb_dom_node_t *node,
                              int argc, JSValueConst *argv)
{
    if (node->type != LXB_DOM_NODE_TYPE_ELEMENT)
        return JS_UNDEFINED;
    if (argc < 3) {
        struct dom_serialization *out = malloc(sizeof(*out));
        if (!out)
            return JS_ThrowOutOfMemory(ctx);
        out->size = 0;
        struct dom_serial_strip strip = {0};
        strip.capacity = 1024;
        strip.items = malloc(strip.capacity * sizeof(*strip.items));
        if (strip.items)
            dom_strip_serials(node, &strip);
        const lxb_status_t status = lxb_html_serialize_deep_cb(node, append_dom_html, out);
        if (strip.items)
            dom_restore_serials(&strip);
        JSValue result = status == LXB_STATUS_OK ? JS_NewStringLen(ctx, out->text, out->size) :
            JS_ThrowRangeError(ctx, "DOM serialization budget exceeded");
        free(out);
        return result;
    }

    size_t size;
    const char *html = JS_ToCStringLen(ctx, &size, argv[2]);
    if (!html)
        return JS_EXCEPTION;
    lxb_dom_node_t *fragment = NULL;
    if (size <= 4096 && dom_charge(run, size * 8 + 256))
        fragment = dom_parse_fragment(run, node, html, size);
    JS_FreeCString(ctx, html);
    if (!fragment)
        return JS_ThrowRangeError(ctx, "DOM fragment unavailable or too large");
    if (!dom_assign_serials(run, fragment)) {
        lxb_dom_node_destroy_deep(fragment);
        return JS_ThrowOutOfMemory(ctx);
    }
    while (node->first_child)
        lxb_dom_node_remove(node->first_child);
    while (fragment->first_child) {
        lxb_dom_node_t *child = fragment->first_child;
        lxb_dom_node_remove(child);
        lxb_dom_node_insert_child(node, child);
    }
    lxb_dom_node_destroy(fragment);
    run->changed = true;
    return JS_UNDEFINED;
}

enum tree_operation { TREE_FIND, TREE_ELEMENT, TREE_TEXT, TREE_PARENT, TREE_CHILDREN,
                      TREE_INSERT, TREE_REMOVE, TREE_TAG, TREE_QUERY, TREE_ROOT, TREE_HTML, TREE_CLONE, TREE_MATCH,
                      TREE_WRITE, TREE_LOCATION, TREE_DIALOG, TREE_FRAGMENT, TREE_ADJACENT,
                      TREE_FORM_ELEMENTS, TREE_SUBMIT, TREE_RESET, TREE_CHECKED, TREE_RECT,
                      TREE_SUBMIT_BLOCKED, TREE_FORM_DATA };

static lxb_dom_node_t *dom_next_in(lxb_dom_node_t *node, lxb_dom_node_t *root)
{
    if (node->first_child)
        return node->first_child;
    for (; node != root; node = node->parent)
        if (node->next)
            return node->next;
    return NULL;
}

static const lxb_char_t *dom_attr(lxb_dom_node_t *node, const char *name, size_t *size)
{
    return lxb_dom_element_get_attribute(lxb_dom_interface_element(node),
                                         (const lxb_char_t *)name, strlen(name), size);
}

static bool dom_has_attr(lxb_dom_node_t *node, const char *name)
{
    return lxb_dom_element_has_attribute(lxb_dom_interface_element(node),
                                         (const lxb_char_t *)name, strlen(name));
}

static bool dom_boolean(lxb_dom_node_t *node, const char *name, bool value)
{
    lxb_dom_element_t *element = lxb_dom_interface_element(node);
    const lxb_char_t *key = (const lxb_char_t *)name;
    if (value)
        return lxb_dom_element_set_attribute(element, key, strlen(name), (const lxb_char_t *)"", 0) != NULL;
    lxb_dom_element_remove_attribute(element, key, strlen(name));
    return true;
}

static bool dom_remember_control(struct script_run *run, lxb_dom_node_t *node)
{
    for (size_t i = 0; i < run->default_count; ++i)
        if (run->defaults[i].control == node)
            return true;
    if (run->default_count == sizeof(run->defaults) / sizeof(*run->defaults))
        return false;
    const bool textarea = node->local_name == LXB_TAG_TEXTAREA;
    size_t bytes = 0;
    for (lxb_dom_attr_t *attr = lxb_dom_interface_element(node)->first_attr; attr; attr = attr->next) {
        size_t name = 0, value = 0;
        lxb_dom_attr_qualified_name(attr, &name);
        lxb_dom_attr_value(attr, &value);
        if (name > 4096 || value > 4096 || bytes > 8192)
            return false;
        bytes += name + value + 96;
    }
    if (textarea) {
        for (lxb_dom_node_t *child = node->first_child; child; child = dom_next_in(child, node)) {
            if (child->type == LXB_DOM_NODE_TYPE_TEXT)
                bytes += lxb_dom_interface_character_data(child)->data.length;
            if (bytes > 8192)
                return false;
            bytes += 96;
        }
    }
    if (!dom_charge(run, bytes + 256))
        return false;
    lxb_dom_node_t *initial = lxb_dom_node_clone(node, textarea);
    if (!initial)
        return false;
    run->defaults[run->default_count++] = (struct form_default){node, initial};
    return true;
}

static void dom_remember_controls(struct script_run *run, lxb_dom_node_t *root)
{
    for (lxb_dom_node_t *node = root; node; node = dom_next_in(node, root)) {
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT)
            continue;
        switch (node->local_name) {
        case LXB_TAG_INPUT:
        case LXB_TAG_TEXTAREA:
        case LXB_TAG_OPTION:
            dom_remember_control(run, node);
            break;
        default:
            break;
        }
    }
}

static bool dom_select_value(struct script_run *run, lxb_dom_node_t *select,
                             const lxb_char_t *value, size_t length)
{
    lxb_dom_node_t *match = NULL;
    for (lxb_dom_node_t *option = select->first_child; option; option = dom_next_in(option, select)) {
        if (option->local_name != LXB_TAG_OPTION)
            continue;
        if (!dom_remember_control(run, option))
            return false;
        size_t len = 0;
        const lxb_char_t *text = dom_attr(option, "value", &len);
        lxb_char_t *owned = NULL;
        if (!text)
            text = owned = lxb_dom_node_text_content(option, &len);
        if (!match && len == length && (!length || (text && !memcmp(text, value, len))))
            match = option;
        if (owned)
            lxb_dom_document_destroy_text(run->document, owned);
    }
    if (!dom_boolean(select, "data-xbw-no-selection", !match))
        return false;
    for (lxb_dom_node_t *option = select->first_child; option; option = dom_next_in(option, select))
        if (option->local_name == LXB_TAG_OPTION && !dom_boolean(option, "selected", option == match))
            return false;
    return true;
}

static bool dom_restore_control(struct script_run *run, lxb_dom_node_t *node)
{
    for (size_t i = 0; i < run->default_count; ++i) {
        const struct form_default *entry = &run->defaults[i];
        if (entry->control != node)
            continue;
        if (node->local_name == LXB_TAG_OPTION)
            return dom_boolean(node, "selected", dom_has_attr(entry->initial, "selected"));
        size_t size = 0;
        if (node->local_name == LXB_TAG_TEXTAREA) {
            lxb_char_t *text = lxb_dom_node_text_content(entry->initial, &size);
            const bool ok = dom_set_text(run, node, text, size);
            if (text)
                lxb_dom_document_destroy_text(run->document, text);
            return ok;
        }
        const lxb_char_t *value = dom_attr(entry->initial, "value", &size);
        lxb_dom_element_t *element = lxb_dom_interface_element(node);
        if (value) {
            if (!lxb_dom_element_set_attribute(element, (const lxb_char_t *)"value", 5, value, size))
                return false;
        } else {
            lxb_dom_element_remove_attribute(element, (const lxb_char_t *)"value", 5);
        }
        return dom_boolean(node, "checked", dom_has_attr(entry->initial, "checked"));
    }
    return true;
}

/* A6: поля формы для JS FormData(form) — массив пар [name, value] строк. */
static JSValue dom_form_data(JSContext *ctx, struct script_run *run, lxb_dom_node_t *form)
{
    (void)run;
    if (!form || form->local_name != LXB_TAG_FORM)
        return JS_ThrowTypeError(ctx, "Expected form");
    struct form_submission submission;
    if (!form_collect_fields(form, NULL, &submission))
        return JS_NewArray(ctx);
    JSValue list = JS_NewArray(ctx);
    if (JS_IsException(list)) {
        form_submission_free(&submission);
        return list;
    }
    for (size_t i = 0; i < submission.count; ++i) {
        const struct web_form_field *field = &submission.fields[i];
        JSValue pair = JS_NewArray(ctx);
        if (JS_IsException(pair)) {
            JS_FreeValue(ctx, list);
            form_submission_free(&submission);
            return pair;
        }
        const size_t name_length = strlen(field->name);
        JSValue name = JS_NewStringLen(ctx, field->name, name_length);
        JSValue value = JS_NewStringLen(ctx, field->value ? field->value : "", field->value ? field->size : 0);
        if (JS_IsException(name) || JS_IsException(value) ||
            JS_SetPropertyUint32(ctx, pair, 0, name) < 0 ||
            JS_SetPropertyUint32(ctx, pair, 1, value) < 0 ||
            JS_SetPropertyUint32(ctx, list, (uint32_t)i, pair) < 0) {
            JS_FreeValue(ctx, pair);
            JS_FreeValue(ctx, list);
            form_submission_free(&submission);
            return JS_EXCEPTION;
        }
    }
    form_submission_free(&submission);
    return list;
}

static JSValue dom_form(JSContext *ctx, struct script_run *run, lxb_dom_node_t *form, int op,
                        int argc, JSValueConst *argv)
{
    if (form->local_name != LXB_TAG_FORM)
        return JS_ThrowTypeError(ctx, "Expected form");
    lxb_dom_node_t *root = form;
    while (root->parent)
        root = root->parent;
    if (op == TREE_SUBMIT_BLOCKED) {
        lxb_dom_node_t *blocked_submitter = argc >= 3 && !JS_IsNull(argv[2]) ?
            dom_argument(ctx, run, argv[2]) : NULL;
        script_note_form_submit(run, form, blocked_submitter);
        script_form_blocked = true;
        pending_timer_announced = false;
        return JS_UNDEFINED;
    }
    if (op == TREE_SUBMIT) {
        lxb_dom_node_t *submitter = argc >= 3 && !JS_IsNull(argv[2]) ?
            dom_argument(ctx, run, argv[2]) : NULL;
        if (pending_submission_ready) {
            form_submission_free(&pending_submission);
            pending_submission_ready = false;
        }
        script_note_form_submit(run, form, submitter);
        if (!form_submission_prepare(form, submitter, run->address, run->module_base, &pending_submission))
            return JS_ThrowTypeError(ctx, "Cannot prepare form submission");
        pending_submission_ready = true;
        pending_timer_announced = false;
        return JS_UNDEFINED;
    }
    JSValue list = op == TREE_FORM_ELEMENTS ? JS_NewArray(ctx) : JS_UNDEFINED;
    if (JS_IsException(list))
        return list;
    uint32_t i = 0;
    for (lxb_dom_node_t *node = root; node; node = dom_next_in(node, root)) {
        const bool input = node->local_name == LXB_TAG_INPUT || node->local_name == LXB_TAG_TEXTAREA;
        const bool select = node->local_name == LXB_TAG_SELECT;
        if ((!input && !select && node->local_name != LXB_TAG_BUTTON) || form_control_owner(node) != form)
            continue;
        if (op == TREE_FORM_ELEMENTS) {
            JSValue wrapped = dom_wrap(ctx, run, node);
            if (JS_IsException(wrapped) || JS_SetPropertyUint32(ctx, list, i++, wrapped) < 0) {
                JS_FreeValue(ctx, list);
                return JS_EXCEPTION;
            }
        } else if (select) {
            dom_boolean(node, "data-xbw-no-selection", false);
            for (lxb_dom_node_t *option = node->first_child; option; option = dom_next_in(option, node))
                if (option->local_name == LXB_TAG_OPTION && !dom_restore_control(run, option))
                    return JS_ThrowOutOfMemory(ctx);
        } else if (input && !dom_restore_control(run, node)) {
            return JS_ThrowOutOfMemory(ctx);
        }
    }
    if (op == TREE_RESET)
        run->changed = true;
    return list;
}

static JSValue dom_adjacent(JSContext *ctx, struct script_run *run, lxb_dom_node_t *node,
                            int argc, JSValueConst *argv)
{
    int32_t position;
    if (argc < 5 || JS_ToInt32(ctx, &position, argv[2]) < 0)
        return JS_EXCEPTION;
    if (node->type != LXB_DOM_NODE_TYPE_ELEMENT || position < 0 || position > 3)
        return JS_ThrowSyntaxError(ctx, "Invalid adjacent insertion position");
    const bool outer = position == 0 || position == 3;
    lxb_dom_node_t *parent = outer ? node->parent : node;
    if (!parent || parent->type != LXB_DOM_NODE_TYPE_ELEMENT) {
        if (!JS_ToBool(ctx, argv[4]) && !parent)
            return JS_UNDEFINED;
        return JS_ThrowTypeError(ctx, "Missing adjacent element parent");
    }
    lxb_dom_node_t *before = position == 0 ? node : position == 1 ? node->first_child :
                             position == 3 ? node->next : NULL;
    size_t size;
    const char *value = JS_ToCStringLen(ctx, &size, argv[3]);
    if (!value)
        return JS_EXCEPTION;
    if (size > 4096 || !dom_charge(run, size * 8 + 256)) {
        JS_FreeCString(ctx, value);
        return JS_ThrowRangeError(ctx, "Adjacent insertion budget exceeded");
    }
    const bool html = JS_ToBool(ctx, argv[4]);
    lxb_dom_node_t *fragment = html ? dom_parse_fragment(run, parent, value, size) : NULL;
    lxb_dom_node_t *text = html ? NULL : lxb_dom_interface_node(lxb_dom_document_create_text_node(
        run->document, (const lxb_char_t *)value, size));
    JS_FreeCString(ctx, value);
    if ((!html && !text) || (html && (!fragment || !dom_assign_serials(run, fragment)))) {
        if (fragment)
            lxb_dom_node_destroy_deep(fragment);
        return JS_ThrowOutOfMemory(ctx);
    }
    if (text) {
        if (before)
            lxb_dom_node_insert_before(before, text);
        else
            lxb_dom_node_insert_child(parent, text);
    }
    if (fragment) {
        while (fragment->first_child) {
            lxb_dom_node_t *child = fragment->first_child;
            lxb_dom_node_remove(child);
            if (before)
                lxb_dom_node_insert_before(before, child);
            else
                lxb_dom_node_insert_child(parent, child);
        }
        lxb_dom_node_destroy(fragment);
    }
    run->changed = true;
    return JS_UNDEFINED;
}

static JSValue dom_tree(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    struct script_run *run = JS_GetContextOpaque(ctx);
    if (argc < 2)
        return JS_UNDEFINED;
    if (!run->dom_calls)
        return JS_ThrowRangeError(ctx, "DOM call budget exceeded");
    --run->dom_calls;
    int32_t op;
    if (JS_ToInt32(ctx, &op, argv[0]) < 0)
        return JS_EXCEPTION;
    if (op == TREE_WRITE)
        return dom_write(ctx, run, argv[1]);
    if (op == TREE_LOCATION)
        return dom_location(ctx, run, argv[1], argc > 2 ? argv[2] : JS_UNDEFINED);
    if (op == TREE_DIALOG) {
        const int op_name = JS_ToInt32(ctx, &op, argv[1]);
        if (op_name < 0)
            return JS_EXCEPTION;
        const char *name = op == 0 ? "alert (no UI)" : op == 1 ? "confirm (no UI)" : "prompt (no UI)";
#ifdef __XSDK__
        SCRIPT_LOG(name);
#else
        printf("script: %s\n", name);
#endif
        return JS_UNDEFINED;
    }
    if (op == TREE_FRAGMENT) {
        if (run->handle_count >= DOM_HANDLES || !dom_charge(run, 256))
            return JS_ThrowRangeError(ctx, "DOM fragment budget exceeded");
        lxb_dom_document_fragment_t *fragment = lxb_dom_document_create_document_fragment(run->document);
        return fragment ? dom_wrap(ctx, run, lxb_dom_interface_node(fragment)) : JS_ThrowOutOfMemory(ctx);
    }
    if (op == TREE_ROOT)
        return dom_wrap(ctx, run, lxb_dom_interface_node(lxb_dom_document_element(run->document)));
    if (op == TREE_FIND || op == TREE_ELEMENT || op == TREE_TEXT) {
        size_t size;
        const char *value = JS_ToCStringLen(ctx, &size, argv[1]);
        if (!value)
            return JS_EXCEPTION;
        lxb_dom_node_t *node = NULL;
        if (op == TREE_FIND) {
            lxb_dom_element_t *element = lookup(run, value, size, argc > 2 && JS_ToBool(ctx, argv[2]));
            node = element ? lxb_dom_interface_node(element) : NULL;
        } else if (size <= 4096 && run->handle_count < DOM_HANDLES && dom_charge(run, size + 256)) {
            if (op == TREE_TEXT) {
                node = lxb_dom_interface_node(lxb_dom_document_create_text_node(
                    run->document, (const lxb_char_t *)value, size));
            } else if (size && size <= 64 && !memchr(value, 0, size) &&
                       strspn(value, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_:") == size) {
                lxb_dom_element_t *element = lxb_dom_document_create_element(
                    run->document, (const lxb_char_t *)value, size, NULL);
                if (element) {
                    char serial[16];
                    const int length = snprintf(serial, sizeof(serial), "%u", ++run->node_serial);
                    if (lxb_dom_element_set_attribute(element, (const lxb_char_t *)"data-xbw-node",
                                                       13, (const lxb_char_t *)serial, (size_t)length))
                        node = lxb_dom_interface_node(element);
                }
            }
        }
        JS_FreeCString(ctx, value);
        if (!node && op != TREE_FIND)
            return JS_ThrowTypeError(ctx, "Invalid node or DOM creation budget exceeded");
        return dom_wrap(ctx, run, node);
    }

    lxb_dom_node_t *node = JS_IsNull(argv[1]) && op == TREE_QUERY ?
        lxb_dom_interface_node(run->document) : dom_argument(ctx, run, argv[1]);
    if (!node)
        return JS_NULL;
    if (op == TREE_ADJACENT)
        return dom_adjacent(ctx, run, node, argc, argv);
    if (op == TREE_FORM_ELEMENTS || op == TREE_SUBMIT || op == TREE_RESET ||
        op == TREE_SUBMIT_BLOCKED)
        return dom_form(ctx, run, node, op, argc, argv);
    if (op == TREE_CHECKED && argc >= 3) {
        if (node->local_name != LXB_TAG_INPUT)
            return JS_UNDEFINED;
        const bool checked = JS_ToBool(ctx, argv[2]);
        if (!dom_remember_control(run, node))
            return JS_ThrowRangeError(ctx, "Form default budget exceeded");
        const bool ok = checked && form_control_kind(node) == FORM_CONTROL_RADIO ?
            (form_control_checked(node) || form_control_activate(node)) :
            dom_boolean(node, "checked", checked);
        if (!ok)
            return JS_ThrowOutOfMemory(ctx);
        run->changed = true;
        return JS_UNDEFINED;
    }
    if (op == TREE_FORM_DATA)
        return dom_form_data(ctx, run, node);
    if (op == TREE_RECT) {
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT)
            return JS_NULL;
        size_t serial_length = 0;
        const lxb_char_t *serial = lxb_dom_element_get_attribute(lxb_dom_interface_element(node),
            (const lxb_char_t *)"data-xbw-node", 13, &serial_length);
        if (!serial || !serial_length || serial_length >= 12)
            return JS_NULL;
        char serial_key[12];
        memcpy(serial_key, serial, serial_length);
        serial_key[serial_length] = 0;
        for (unsigned i = 0; i < script_rect_count; ++i) {
            if (strcmp(script_rects[i].serial, serial_key) != 0)
                continue;
            JSValue rect = JS_NewArray(ctx);
            if (JS_IsException(rect))
                return rect;
            const double values[4] = {
                (double)script_rects[i].x, (double)(script_rects[i].y - script_rect_scroll),
                (double)script_rects[i].w, (double)script_rects[i].h
            };
            for (uint32_t k = 0; k < 4; ++k) {
                JSValue number = JS_NewFloat64(ctx, values[k]);
                if (JS_IsException(number) || JS_SetPropertyUint32(ctx, rect, k, number) < 0) {
                    JS_FreeValue(ctx, rect);
                    return JS_EXCEPTION;
                }
            }
            return rect;
        }
        return JS_NULL;
    }
    if (op == TREE_PARENT)
        return dom_wrap(ctx, run, node->parent && node->parent->type != LXB_DOM_NODE_TYPE_DOCUMENT ?
                        node->parent : NULL);
    if (op == TREE_TAG) {
        size_t size;
        const lxb_char_t *name = lxb_dom_node_name(node, &size);
        return name ? JS_NewStringLen(ctx, (const char *)name, size) : JS_NULL;
    }
    if (op == TREE_QUERY && argc >= 3)
        return dom_query(ctx, run, node, argv[2], argc >= 4 && JS_ToBool(ctx, argv[3]), false);
    if (op == TREE_MATCH && argc >= 3) {
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT)
            return JS_FALSE;
        JSValue matches = dom_query(ctx, run, node, argv[2], true, true);
        if (JS_IsException(matches))
            return matches;
        JSValue first = JS_GetPropertyUint32(ctx, matches, 0);
        JS_FreeValue(ctx, matches);
        if (JS_IsException(first))
            return first;
        const bool found = !JS_IsUndefined(first);
        JS_FreeValue(ctx, first);
        return JS_NewBool(ctx, found);
    }
    if (op == TREE_CLONE) {
        const bool deep = argc >= 3 && JS_ToBool(ctx, argv[2]);
        struct dom_serialization *out = malloc(sizeof(*out));
        if (!out)
            return JS_ThrowOutOfMemory(ctx);
        out->size = 0;
        const lxb_status_t status = deep ? lxb_html_serialize_tree_cb(node, append_dom_html, out) :
                                           lxb_html_serialize_cb(node, append_dom_html, out);
        const bool budget = status == LXB_STATUS_OK && dom_charge(run, out->size * 8 + 256);
        free(out);
        if (!budget || run->handle_count >= DOM_HANDLES)
            return JS_ThrowRangeError(ctx, "DOM clone budget exceeded");
        lxb_dom_node_t *copy = lxb_dom_node_clone(node, deep);
        if (!copy || !dom_assign_serials(run, copy)) {
            if (copy)
                lxb_dom_node_destroy_deep(copy);
            return JS_ThrowOutOfMemory(ctx);
        }
        return dom_wrap(ctx, run, copy);
    }
    if (op == TREE_HTML)
        return dom_inner_html(ctx, run, node, argc, argv);
    if (op == TREE_CHILDREN) {
        JSValue list = JS_NewArray(ctx);
        if (JS_IsException(list))
            return list;
        uint32_t i = 0;
        for (lxb_dom_node_t *child = node->first_child; child; child = child->next) {
            JSValue wrapped = dom_wrap(ctx, run, child);
            if (JS_IsException(wrapped) || JS_SetPropertyUint32(ctx, list, i++, wrapped) < 0) {
                JS_FreeValue(ctx, list);
                return JS_EXCEPTION;
            }
        }
        return list;
    }
    lxb_dom_node_t *child = argc >= 3 ? dom_argument(ctx, run, argv[2]) : NULL;
    if (!child)
        return JS_ThrowTypeError(ctx, "Expected a child node");
    if (op == TREE_REMOVE) {
        if (child->parent != node)
            return JS_ThrowTypeError(ctx, "Node is not a child");
        lxb_dom_node_remove(child);
    } else if (op == TREE_INSERT) {
        lxb_dom_node_t *before = argc >= 4 && !JS_IsNull(argv[3]) ?
            dom_argument(ctx, run, argv[3]) : NULL;
        if ((argc >= 4 && !JS_IsNull(argv[3]) && !before) ||
            lxb_dom_node_pre_insert(node, child, before) != LXB_DOM_EXCEPTION_OK)
            return JS_ThrowTypeError(ctx, "Invalid child insertion");
    } else {
        return JS_UNDEFINED;
    }
    run->changed = true;
    return JS_UNDEFINED;
}
