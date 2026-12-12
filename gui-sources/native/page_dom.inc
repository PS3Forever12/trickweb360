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
    if ((node->type != LXB_DOM_NODE_TYPE_ELEMENT && node->type != LXB_DOM_NODE_TYPE_TEXT) ||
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

static JSValue dom_query(JSContext *ctx, struct script_run *run, lxb_dom_node_t *root, JSValueConst value, bool first)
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
            lxb_selectors_find(selectors, root, list, collect_match, &matches) : LXB_STATUS_ERROR;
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
        const lxb_status_t status = lxb_html_serialize_deep_cb(node, append_dom_html, out);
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
        fragment = lxb_html_document_parse_fragment(lxb_html_interface_document(run->document),
                                                     lxb_dom_interface_element(node),
                                                     (const lxb_char_t *)html, size);
    JS_FreeCString(ctx, html);
    if (!fragment)
        return JS_ThrowRangeError(ctx, "DOM fragment unavailable or too large");
    for (lxb_dom_node_t *child = fragment->first_child; child;) {
        if (child->type == LXB_DOM_NODE_TYPE_ELEMENT) {
            char id[16];
            const int length = snprintf(id, sizeof(id), "%u", ++run->node_serial);
            if (!lxb_dom_element_set_attribute(lxb_dom_interface_element(child),
                (const lxb_char_t *)"data-xbw-node", 13, (const lxb_char_t *)id, (size_t)length)) {
                lxb_dom_node_destroy_deep(fragment);
                return JS_ThrowOutOfMemory(ctx);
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
                      TREE_INSERT, TREE_REMOVE, TREE_TAG, TREE_QUERY, TREE_ROOT, TREE_HTML };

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
    if (op == TREE_PARENT)
        return dom_wrap(ctx, run, node->parent && node->parent->type != LXB_DOM_NODE_TYPE_DOCUMENT ?
                        node->parent : NULL);
    if (op == TREE_TAG) {
        size_t size;
        const lxb_char_t *name = lxb_dom_node_name(node, &size);
        return name ? JS_NewStringLen(ctx, (const char *)name, size) : JS_NULL;
    }
    if (op == TREE_QUERY && argc >= 3)
        return dom_query(ctx, run, node, argv[2], argc >= 4 && JS_ToBool(ctx, argv[3]));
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
