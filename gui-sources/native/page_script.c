/* SPDX-License-Identifier: GPL-2.0-only */
#include "page_script.h"
#include "page_dom_bootstrap.h"
#include "form_submission.h"
#include "storage.h"
#include "fetch.h"
#include "fetch_bootstrap.h"
#include "certificates.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#ifdef __XSDK__
#include <unistd.h>
#include "xsdk/log.h"

static int xbox_script_random(void *opaque, uint8_t *buffer, size_t length)
{
    (void)opaque;
    while (length) {
        const size_t step = length > 256 ? 256 : length;
        if (getentropy(buffer, step))
            return -1;
        buffer += step;
        length -= step;
    }
    return 0;
}
#define SCRIPT_LOG(message) xsdk_log_write("script: %s", message)
#else
#define SCRIPT_LOG(message) ((void)0)
#endif


#include "quickjs.h"
#include <curl/curl.h>
#include <lexbor/css/css.h>
#include <lexbor/selectors/selectors.h>
#include <lexbor/dom/interfaces/character_data.h>
#include <lexbor/dom/interfaces/element.h>
#include <lexbor/dom/interfaces/attr.h>
#include <lexbor/html/serialize.h>

enum {
    HEAP_LIMIT = 2 * 1024 * 1024, SOURCE_LIMIT = 64 * 1024, SCRIPT_LIMIT = 16,
    EXTERNAL_LIMIT = 2, DOM_CALL_LIMIT = 256, JOB_LIMIT = 64, STACK_LIMIT = 96 * 1024,
    /* A3: watchdog на один скрипт страницы — по истечении interrupt прерывает QuickJS. */
    WATCHDOG_MS = 500
};

enum { TIMER_CAPACITY = 24, TIMER_BATCH = 4 };
enum { DOM_HANDLES = 512, DOM_BYTES = 256 * 1024, MODULE_LIMIT = 12, MODULE_BYTES = 256 * 1024 };

struct script_timer {
    JSValue callback;
    uint64_t due;
    uint32_t id, interval;
    bool animation;
};

struct form_default {
    lxb_dom_node_t *control, *initial;
};

struct script_run {
    lxb_dom_document_t *document;
    struct form_default defaults[256];
    size_t default_count;
    lxb_dom_node_t *handles[DOM_HANDLES];
    size_t handle_count, dom_bytes, module_bytes;
    unsigned node_serial, module_count;
    struct {
        char requested[BROWSER_URL_BYTES], resolved[BROWSER_URL_BYTES];
    } module_redirects[MODULE_LIMIT];
    unsigned module_redirect_count;
    char address[BROWSER_URL_BYTES], module_base[BROWSER_URL_BYTES];
    struct import_mapping *mappings;
    unsigned mapping_count;
    bool entry_loading, load_pending, write_open;
    lxb_dom_node_t *write_anchor;
    uint64_t started, module_wait_ms;
    size_t allocated;
    uint64_t deadline;
    unsigned dom_calls;
    uint64_t watchdog_started;     /* начало текущего скрипта (A3 watchdog) */
    unsigned watchdog_script;      /* 1..N — номер скрипта; 0 — событие/таймер */
    bool watchdog_fired;           /* interrupt прервал скрипт по времени */
    JSRuntime *runtime;
    JSContext *context;
    JSValue dispatch;
    struct script_fetch *fetch;
    struct browser_storage *storage, *session_storage;
    bool changed;
    bool validation_hint;
    bool validating;
    uint32_t next_timer;
    struct script_timer timers[TIMER_CAPACITY];
};

/* A5: отложенная нативная отправка формы из JS и method/action последней
 * отправки (нужны и при preventDefault, когда форма не собирается). */
static struct form_submission pending_submission;
static bool pending_submission_ready;
static char script_form_action[BROWSER_URL_BYTES];
static bool script_form_post;
static bool script_form_blocked;
static bool pending_timer_announced;

union allocation {
    size_t size;
    max_align_t alignment;
};

static void *resize(void *opaque, void *memory, size_t size)
{
    struct script_run *run = opaque;
    union allocation *old = memory ? (union allocation *)memory - 1 : NULL;
    size_t previous = old ? old->size + sizeof(*old) : 0;
    if (!size) {
        free(old);
        run->allocated -= previous;
        return NULL;
    }
    size_t remaining = HEAP_LIMIT - (run->allocated - previous);
    if (remaining < sizeof(*old) || size > remaining - sizeof(*old))
        return NULL;
    union allocation *block = realloc(old, sizeof(*block) + size);
    if (!block)
        return NULL;
    block->size = size;
    run->allocated = run->allocated - previous + sizeof(*block) + size;
    return block + 1;
}

static void *allocate(void *opaque, size_t size)
{
    return resize(opaque, NULL, size);
}

static void *allocate_zero(void *opaque, size_t count, size_t size)
{
    if (size && count > HEAP_LIMIT / size)
        return NULL;
    void *result = allocate(opaque, count * size);
    if (result)
        memset(result, 0, count * size);
    return result;
}

static void release(void *opaque, void *memory)
{
    resize(opaque, memory, 0);
}

static size_t allocation_size(const void *memory)
{
    return memory ? ((const union allocation *)memory)[-1].size : 0;
}

static uint64_t now_ms(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return 0;
    return (uint64_t)time.tv_sec * 1000 + (uint64_t)time.tv_nsec / 1000000;
}

/* A4: геометрия последнего layout для getBoundingClientRect. */
struct script_rect {
    char serial[12];
    float x, y, w, h;
};
enum { SCRIPT_RECT_CAPACITY = 8192 };
static struct script_rect script_rects[SCRIPT_RECT_CAPACITY];
static unsigned script_rect_count;
static float script_rect_scroll;

void browser_script_rects_begin(float scroll_y)
{
    script_rect_count = 0;
    script_rect_scroll = scroll_y;
}

void browser_script_rect_add(const char *serial, float x, float y, float w, float h)
{
    if (!serial || !*serial || script_rect_count >= SCRIPT_RECT_CAPACITY)
        return;
    const size_t length = strlen(serial);
    if (length >= sizeof(script_rects[0].serial))
        return;
    struct script_rect *rect = &script_rects[script_rect_count++];
    memcpy(rect->serial, serial, length + 1);
    rect->x = x;
    rect->y = y;
    rect->w = w;
    rect->h = h;
}

/* A3: всего срабатываний watchdog на скриптах (для повтора layout без JS). */
static unsigned script_watchdog_events;
unsigned browser_script_watchdogs(void)
{
    return script_watchdog_events;
}

/* QuickJS-NG 0.18: обработчик прерываний получает JSContext, а не JSRuntime.
 * A3: watchdog — единственная причина прерывания; флаг watchdog_fired ставится
 * только для нумерованных скриптов страницы (watchdog_script != 0). */
static int interrupt(JSContext *context, void *opaque)
{
    (void)context;
    struct script_run *run = opaque;
    if (now_ms() >= run->deadline) {
        if (run->watchdog_script)
            run->watchdog_fired = true;
        return 1;
    }
    return 0;
}

static bool script_time_expired(const struct script_run *run)
{
    return now_ms() >= run->deadline;
}

static void script_watchdog_log(uint64_t elapsed_ms, unsigned script)
{
#ifdef __XSDK__
    xsdk_log_write("js: watchdog timeout ms=%llu script=%u",
                   (unsigned long long)elapsed_ms, script);
#else
    printf("js: watchdog timeout ms=%llu script=%u\n",
           (unsigned long long)elapsed_ms, script);
#endif
}

static lxb_status_t first_match(lxb_dom_node_t *node, lxb_css_selector_specificity_t specificity, void *context)
{
    (void)specificity;
    *(lxb_dom_element_t **)context = lxb_dom_interface_element(node);
    return LXB_STATUS_STOP;
}

static lxb_dom_element_t *lookup(struct script_run *run, const char *name, size_t size, bool selector)
{
    lxb_dom_element_t *root = lxb_dom_document_element(run->document);
    if (!root || !size || size > 96 || memchr(name, 0, size))
        return NULL;
    if (!selector)
        return lxb_dom_element_by_id(root, (const lxb_char_t *)name, size);
    if (memchr(name, '(', size))
        return NULL;

    lxb_dom_element_t *match = NULL;
    lxb_css_memory_t *memory = lxb_css_memory_create();
    lxb_css_parser_t *parser = lxb_css_parser_create();
    lxb_selectors_t *selectors = lxb_selectors_create();
    if (memory && parser && selectors && lxb_css_memory_init(memory, 32) == LXB_STATUS_OK &&
        lxb_css_parser_init(parser, NULL) == LXB_STATUS_OK &&
        lxb_selectors_init(selectors) == LXB_STATUS_OK) {
        lxb_css_parser_memory_set(parser, memory);
        lxb_css_selector_list_t *list = lxb_css_selectors_parse(parser, (const lxb_char_t *)name, size);
        if (list)
            lxb_selectors_find(selectors, lxb_dom_interface_node(run->document), list, first_match, &match);
    }
    if (selectors)
        lxb_selectors_destroy(selectors, true);
    if (parser)
        lxb_css_parser_destroy(parser, true);
    if (memory)
        lxb_css_memory_destroy(memory, true);
    return match;
}

static void script_note_form_submit(struct script_run *run, lxb_dom_node_t *form, lxb_dom_node_t *submitter);

#include "page_dom.inc"

static bool validate(struct script_run *run, lxb_dom_node_t *target, bool report);

enum dom_operation { DOM_EXISTS, DOM_TEXT, DOM_SET_TEXT, DOM_HIDDEN, DOM_SET_HIDDEN,
                     DOM_CLASS, DOM_SET_CLASS, DOM_NODE_ID, DOM_STYLE, DOM_SET_STYLE , DOM_GET_ATTRIBUTE, DOM_SET_ATTRIBUTE, DOM_REMOVE_ATTRIBUTE, DOM_VALUE, DOM_SET_VALUE, DOM_VALIDATE};

static JSValue dom_access(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int operation)
{
    (void)self;
    struct script_run *run = JS_GetContextOpaque(ctx);
    if (argc < 2)
        return JS_UNDEFINED;
    if (!run->dom_calls)
        return JS_ThrowRangeError(ctx, "DOM call budget exceeded");
    --run->dom_calls;

    size_t size;
    const char *name = JS_ToCStringLen(ctx, &size, argv[0]);
    if (!name)
        return JS_EXCEPTION;
    const bool handle = size && name[0] == '@' && !JS_ToBool(ctx, argv[1]);
    lxb_dom_node_t *node = handle ? dom_handle(run, name) : NULL;
    lxb_dom_element_t *element = handle ?
        (node && node->type == LXB_DOM_NODE_TYPE_ELEMENT ? lxb_dom_interface_element(node) : NULL) :
        lookup(run, name, size, JS_ToBool(ctx, argv[1]));
    if (element)
        node = lxb_dom_interface_node(element);
    JS_FreeCString(ctx, name);
    if (operation == DOM_EXISTS)
        return JS_NewBool(ctx, node != NULL);
    if (!node || (!element && operation != DOM_TEXT && operation != DOM_SET_TEXT))
        return JS_UNDEFINED;
    if (operation >= DOM_GET_ATTRIBUTE && operation <= DOM_REMOVE_ATTRIBUTE && argc >= 3) {
        size_t attr_size = 0, value_size = 0;
        const char *attr = JS_ToCStringLen(ctx, &attr_size, argv[2]);
        if (!attr)
            return JS_EXCEPTION;
        bool valid = attr_size > 0 && attr_size <= 96;
        for (size_t i = 0; i < attr_size && valid; ++i) {
            unsigned char c = (unsigned char)attr[i];
            valid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-' || c == ':';
        }
        if (!valid || !strncasecmp(attr, "data-xbw-", 9)) {
            JS_FreeCString(ctx, attr);
            return operation == DOM_GET_ATTRIBUTE ? JS_NULL :
                   JS_ThrowTypeError(ctx, "Invalid or reserved attribute name");
        }
        JSValue result = JS_UNDEFINED;
        const lxb_char_t *key = (const lxb_char_t *)attr;
        if (operation == DOM_GET_ATTRIBUTE) {
            const lxb_char_t *value = lxb_dom_element_get_attribute(element, key, attr_size, &value_size);
            if (value && value_size <= 4096)
                result = JS_NewStringLen(ctx, (const char *)value, value_size);
            else if (!value && lxb_dom_element_has_attribute(element, key, attr_size))
                result = JS_NewString(ctx, "");
            else
                result = JS_NULL;
        } else if (operation == DOM_REMOVE_ATTRIBUTE) {
            if (lxb_dom_element_has_attribute(element, key, attr_size)) {
                lxb_dom_element_remove_attribute(element, key, attr_size);
                run->changed = true;
            }
        } else if (argc >= 4) {
            /* The wrapper converts arguments before native lookup. */
            if (!JS_IsString(argv[3])) {
                JS_FreeCString(ctx, attr);
                return JS_ThrowTypeError(ctx, "Attribute value must be a string");
            }
            const char *value = JS_ToCStringLen(ctx, &value_size, argv[3]);
            if (!value)
                result = JS_EXCEPTION;
            else {
                if (value_size <= 4096 && lxb_dom_element_set_attribute(
                        element, key, attr_size, (const lxb_char_t *)value, value_size))
                    run->changed = true;
                else
                    result = JS_ThrowRangeError(ctx, "Attribute unavailable or too large");
                JS_FreeCString(ctx, value);
            }
        }
        JS_FreeCString(ctx, attr);
        return result;
    }
    if (operation == DOM_NODE_ID) {
        size_t length = 0;
        const lxb_char_t *id = lxb_dom_element_get_attribute(element, (const lxb_char_t *)"data-xbw-node", 13, &length);
        return id ? JS_NewStringLen(ctx, (const char *)id, length) : JS_NULL;
    }
    if (operation == DOM_VALIDATE)
        return JS_NewBool(ctx, validate(run, node, argc >= 3 && JS_ToBool(ctx, argv[2])));
    if (operation == DOM_SET_VALUE) {
        const bool textarea = node->local_name == LXB_TAG_TEXTAREA;
        if (argc < 3 || (!textarea && node->local_name != LXB_TAG_INPUT && node->local_name != LXB_TAG_SELECT))
            return JS_UNDEFINED;
        size_t length = 0;
        const char *value = JS_ToCStringLen(ctx, &length, argv[2]);
        if (!value)
            return JS_EXCEPTION;
        bool written = false;
        if (length <= 4096) {
            const lxb_char_t *bytes = (const lxb_char_t *)value;
            if (node->local_name == LXB_TAG_SELECT)
                written = dom_select_value(run, node, bytes, length);
            else if (dom_remember_control(run, node))
                written = textarea ? dom_set_text(run, node, bytes, length) :
                    lxb_dom_element_set_attribute(element, (const lxb_char_t *)"value", 5, bytes, length) != NULL;
        }
        JS_FreeCString(ctx, value);
        if (!written)
            return JS_ThrowRangeError(ctx, "Form value unavailable or too large");
        run->changed = true;
        return JS_UNDEFINED;
    }
    if (operation == DOM_VALUE) {
        if (node->local_name == LXB_TAG_SELECT) {
            node = form_selected_option(node);
            if (!node)
                return JS_NewString(ctx, "");
        }
        if (node->local_name != LXB_TAG_TEXTAREA) {
            size_t length = 0;
            const lxb_char_t *value = dom_attr(node, "value", &length);
            if (value)
                return JS_NewStringLen(ctx, (const char *)value, length <= 4096 ? length : 0);
            if (node->local_name != LXB_TAG_OPTION) {
                const enum form_control_kind kind = form_control_kind(node);
                return JS_NewString(ctx, kind == FORM_CONTROL_CHECKBOX ||
                                              kind == FORM_CONTROL_RADIO ? "on" : "");
            }
        }
    }
    if (operation == DOM_TEXT || operation == DOM_VALUE) {
        size_t length = 0;
        lxb_char_t *text = lxb_dom_node_text_content(node, &length);
        JSValue result = JS_NewStringLen(ctx, text ? (const char *)text : "",
                                         text && length <= 4096 ? length : 0);
        if (text)
            lxb_dom_document_destroy_text(run->document, text);
        return result;
    }
    static const lxb_char_t hidden[] = "hidden", classname[] = "class";
    static const lxb_char_t style[] = "style";
    if (operation == DOM_CLASS || operation == DOM_STYLE) {
        const lxb_char_t *attr = operation == DOM_STYLE ? style : classname;
        size_t attr_size = operation == DOM_STYLE ? sizeof(style) - 1 : sizeof(classname) - 1;
        size_t length = 0;
        const lxb_char_t *value = lxb_dom_element_get_attribute(element, attr, attr_size, &length);
        return JS_NewStringLen(ctx, value ? (const char *)value : "", value && length <= 4096 ? length : 0);
    }
    if (operation == DOM_HIDDEN)
        return JS_NewBool(ctx, lxb_dom_element_has_attribute(element, hidden, sizeof(hidden) - 1));
    if (argc < 3)
        return JS_UNDEFINED;
    if (operation == DOM_SET_HIDDEN) {
        if (JS_ToBool(ctx, argv[2]))
            lxb_dom_element_set_attribute(element, hidden, sizeof(hidden) - 1, (const lxb_char_t *)"", 0);
        else
            lxb_dom_element_remove_attribute(element, hidden, sizeof(hidden) - 1);
        run->changed = true;
        return JS_UNDEFINED;
    }
    const char *text = JS_ToCStringLen(ctx, &size, argv[2]);
    if (!text)
        return JS_EXCEPTION;
    /* Conversion can call JavaScript, so resolve the element again afterwards. */
    size_t name_size;
    name = JS_ToCStringLen(ctx, &name_size, argv[0]);
    if (!name) {
        JS_FreeCString(ctx, text);
        return JS_EXCEPTION;
    }
    if (handle) {
        node = name[0] == '@' ? dom_handle(run, name) : NULL;
        element = node && node->type == LXB_DOM_NODE_TYPE_ELEMENT ? lxb_dom_interface_element(node) : NULL;
    } else {
        element = lookup(run, name, name_size, JS_ToBool(ctx, argv[1]));
        node = element ? lxb_dom_interface_node(element) : NULL;
    }
    JS_FreeCString(ctx, name);
    bool okay = node && size <= 4096;
    if (okay && operation == DOM_SET_CLASS)
        okay = lxb_dom_element_set_attribute(element, classname, sizeof(classname) - 1,
                                             (const lxb_char_t *)text, size) != NULL;
    else if (okay && operation == DOM_SET_STYLE)
        okay = lxb_dom_element_set_attribute(element, style, sizeof(style) - 1,
                                             (const lxb_char_t *)text, size) != NULL;
    else if (okay)
        okay = dom_set_text(run, node, (const lxb_char_t *)text, size);
    JS_FreeCString(ctx, text);
    if (okay)
        run->changed = true;
    return okay ? JS_UNDEFINED : JS_ThrowRangeError(ctx, "DOM text unavailable or too large");
}

static int script_type(lxb_dom_node_t *node)
{
    if (node->type != LXB_DOM_NODE_TYPE_ELEMENT || node->local_name != LXB_TAG_SCRIPT)
        return -1;
    lxb_dom_element_t *element = lxb_dom_interface_element(node);
    size_t length;
    const lxb_char_t *type = lxb_dom_element_get_attribute(element, (const lxb_char_t *)"type", 4, &length);
    if (type && length == 6 && !strncasecmp((const char *)type, "module", length))
        return JS_EVAL_TYPE_MODULE;
    if (!type || !length || (length == 15 && !strncasecmp((const char *)type, "text/javascript", length)) ||
        (length == 22 && !strncasecmp((const char *)type, "application/javascript", length)))
        return JS_EVAL_TYPE_GLOBAL;
    return -1;
}

static void free_exception(JSContext *ctx)
{
    JSValue error = JS_GetException(ctx);
    JS_FreeValue(ctx, error);
}

/* A4: счётчики вызовов DOM API из JS-шима (js: dom call=<name> count=<N>). */
static void dom_log_stats(JSContext *ctx, struct script_run *run)
{
    if (!ctx || !run || !JS_IsFunction(ctx, run->dispatch))
        return;
    JSValue stats = JS_GetPropertyStr(ctx, run->dispatch, "domStats");
    if (JS_IsException(stats)) {
        free_exception(ctx);
        return;
    }
    if (!JS_IsFunction(ctx, stats)) {
        JS_FreeValue(ctx, stats);
        return;
    }
    JSValue list = JS_Call(ctx, stats, run->dispatch, 0, NULL);
    JS_FreeValue(ctx, stats);
    if (JS_IsException(list)) {
        free_exception(ctx);
        return;
    }
    JSValue length_value = JS_GetPropertyStr(ctx, list, "length");
    uint32_t length = 0;
    if (!JS_IsException(length_value))
        JS_ToUint32(ctx, &length, length_value);
    JS_FreeValue(ctx, length_value);
    for (uint32_t i = 0; i < length && i < 64; ++i) {
        JSValue pair = JS_GetPropertyUint32(ctx, list, i);
        if (JS_IsException(pair)) {
            free_exception(ctx);
            break;
        }
        JSValue name_value = JS_GetPropertyUint32(ctx, pair, 0);
        JSValue count_value = JS_GetPropertyUint32(ctx, pair, 1);
        const char *name = JS_ToCString(ctx, name_value);
        uint32_t count = 0;
        JS_ToUint32(ctx, &count, count_value);
        if (name) {
#ifdef __XSDK__
            xsdk_log_write("js: dom call=%s count=%u", name, count);
#else
            printf("js: dom call=%s count=%u\n", name, count);
#endif
            JS_FreeCString(ctx, name);
        }
        JS_FreeValue(ctx, name_value);
        JS_FreeValue(ctx, count_value);
        JS_FreeValue(ctx, pair);
    }
    JS_FreeValue(ctx, list);
}

static JSValue schedule_timer(JSContext *ctx, JSValueConst self, int argc,
                              JSValueConst *argv, int repeating)
{
    (void)self;
    if (!argc || !JS_IsFunction(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "Timer requires a function");
    double delay = 0;
    const bool animation = repeating == 2;
    if (!animation && argc > 1 && JS_ToFloat64(ctx, &delay, argv[1]) < 0)
        return JS_EXCEPTION;
    uint32_t ms = delay >= 2147483647.0 ? 2147483647u :
                  delay >= 4 ? (uint32_t)delay : 4;
    struct script_run *run = JS_GetContextOpaque(ctx);
    for (unsigned i = 0; i < TIMER_CAPACITY; ++i) {
        struct script_timer *timer = &run->timers[i];
        if (timer->id)
            continue;
        if (run->next_timer == UINT32_MAX)
            break;
        timer->id = ++run->next_timer;
        const uint64_t now = now_ms();
        timer->due = animation ? run->started + ((now - run->started) / 16 + 1) * 16 : now + ms;
        timer->interval = repeating == 1 ? ms : 0;
        timer->animation = animation;
        timer->callback = JS_DupValue(ctx, argv[0]);
        return JS_NewUint32(ctx, timer->id);
    }
    return JS_ThrowRangeError(ctx, "Timer budget exceeded");
}

static JSValue clear_timer(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    uint32_t id = 0;
    if (argc && JS_ToUint32(ctx, &id, argv[0]) < 0)
        return JS_EXCEPTION;
    struct script_run *run = JS_GetContextOpaque(ctx);
    for (unsigned i = 0; id && i < TIMER_CAPACITY; ++i) {
        struct script_timer *timer = &run->timers[i];
        if (timer->id == id) {
            JS_FreeValue(ctx, timer->callback);
            timer->id = 0;
            break;
        }
    }
    return JS_UNDEFINED;
}

static void clear_all_timers(struct script_run *run)
{
    for (unsigned i = 0; i < TIMER_CAPACITY; ++i)
        if (run->timers[i].id)
            JS_FreeValue(run->context, run->timers[i].callback);
}

#include "page_import_map.inc"

static char *normalize_module(JSContext *ctx, const char *base, const char *name, void *opaque)
{
    struct script_run *run = opaque;
    const bool entry = run->entry_loading;
    run->entry_loading = false;
    char url[BROWSER_URL_BYTES];
    const char *parent = !strncmp(base, "http://", 7) || !strncmp(base, "https://", 8) ? base : run->module_base;
    for (unsigned i = 0; i < run->module_redirect_count; ++i)
        if (!strcmp(base, run->module_redirects[i].requested)) {
            parent = run->module_redirects[i].resolved;
            break;
        }
    const bool has_url = run->module_base[0] && url_specifier(name) &&
                         !resolve_page_link(parent, name, url, sizeof(url));
    const char *specifier = has_url ? url : name;
    const struct import_mapping *mapping = entry ? NULL : find_mapping(run, parent, specifier);
    if (!mapping && has_url)
        return js_strdup(ctx, url);
    if (mapping && mapping->target[0]) {
        const char *suffix = specifier + strlen(mapping->key);
        if (!*suffix)
            return js_strdup(ctx, mapping->target);
        /* Prevent a mapped package subpath from escaping its target directory. */
        char joined[BROWSER_URL_BYTES];
        const size_t prefix = strlen(mapping->target);
        if (prefix + strlen(suffix) < sizeof(joined)) {
            snprintf(joined, sizeof(joined), "%s%s", mapping->target, suffix);
            if (!resolve_page_link(parent, joined, url, sizeof(url)) && !strncmp(url, mapping->target, prefix))
                return js_strdup(ctx, url);
        }
    }
    JS_ThrowTypeError(ctx, "Unresolved or blocked module specifier");
    return NULL;
}

static JSModuleDef *load_module(JSContext *ctx, const char *name, void *opaque)
{
    struct script_run *run = opaque;
    enum { MODULE_WAIT_MS = 4000, MODULE_TRANSFER_MS = 1200 };
    if (run->module_count >= MODULE_LIMIT || run->module_bytes >= MODULE_BYTES ||
        run->module_wait_ms >= MODULE_WAIT_MS || script_time_expired(run)) {
        JS_ThrowRangeError(ctx, "Module budget exceeded");
        return NULL;
    }
    ++run->module_count;
    const uint64_t start = now_ms();
    const uint64_t remaining = MODULE_WAIT_MS - run->module_wait_ms;
    size_t size = 0;
    char final_url[BROWSER_URL_BYTES];
    char *source = fetch_module_source(run->address, name, browser_ca_file(), &size,
        (long)(remaining < MODULE_TRANSFER_MS ? remaining : MODULE_TRANSFER_MS), final_url, sizeof(final_url));
    const uint64_t elapsed = now_ms() - start;
    run->module_wait_ms += elapsed;
    run->deadline += elapsed;
    if (!source || size > MODULE_BYTES - run->module_bytes) {
        free(source);
        SCRIPT_LOG("module fetch rejected (network, CORS, MIME or source budget)");
        JS_ThrowTypeError(ctx, "Module fetch failed or exceeded its source budget");
        return NULL;
    }
    run->module_bytes += size;
    if (strcmp(name, final_url)) {
        const unsigned i = run->module_redirect_count++;
        strcpy(run->module_redirects[i].requested, name);
        strcpy(run->module_redirects[i].resolved, final_url);
    }
    JSValue module = JS_Eval(ctx, source, size, name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    free(source);
    if (JS_IsException(module)) {
        SCRIPT_LOG("module compilation failed");
        return NULL;
    }
    SCRIPT_LOG("module fetched and compiled");
    JSModuleDef *definition = JS_VALUE_GET_PTR(module);
    JSValue meta = JS_GetImportMeta(ctx, definition);
    int status = JS_IsException(meta) ? -1 :
        JS_SetPropertyStr(ctx, meta, "url", JS_NewString(ctx, final_url));
    JS_FreeValue(ctx, meta);
    JS_FreeValue(ctx, module);
    return status < 0 ? NULL : definition;
}

/* A7: console.log/warn/... -> строка js: console <text> в журнале. */
static JSValue script_console_log(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    char line[512];
    size_t used = 0;
    for (int i = 0; i < argc; ++i) {
        if (i && used + 1 < sizeof(line))
            line[used++] = ' ';
        size_t length = 0;
        const char *text = JS_ToCStringLen(ctx, &length, argv[i]);
        if (!text)
            return JS_EXCEPTION;
        if (used + 1 < sizeof(line)) {
            const size_t take = length < sizeof(line) - 1 - used ? length : sizeof(line) - 1 - used;
            memcpy(line + used, text, take);
            used += take;
        }
        JS_FreeCString(ctx, text);
    }
    line[used] = 0;
#ifdef __XSDK__
    xsdk_log_write("js: console %s", line);
#else
    printf("js: console %s\n", line);
#endif
    return JS_UNDEFINED;
}

/* A8: localStorage/sessionStorage -> storage.c. kind 0 — локальное,
 * kind 1 — сессионное; младшие биты magic — операция. */
enum { STORAGE_API_LENGTH, STORAGE_API_KEY, STORAGE_API_GET, STORAGE_API_SET,
       STORAGE_API_REMOVE, STORAGE_API_CLEAR, STORAGE_API_STRIDE = 16 };

static JSValue storage_api_call(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic)
{
    (void)self;
    struct script_run *run = JS_GetContextOpaque(ctx);
    struct browser_storage *storage = magic >= STORAGE_API_STRIDE ?
        (run ? run->session_storage : NULL) : (run ? run->storage : NULL);
    const int operation = magic % STORAGE_API_STRIDE;
    if (!storage && operation != STORAGE_API_SET)
        return operation == STORAGE_API_LENGTH ? JS_NewInt32(ctx, 0) : JS_NULL;
    switch (operation) {
    case STORAGE_API_LENGTH:
        return JS_NewInt32(ctx, (int)browser_storage_count(storage));
    case STORAGE_API_KEY: {
        uint32_t index = 0;
        if (!argc || JS_ToUint32(ctx, &index, argv[0]) < 0)
            return JS_EXCEPTION;
        const char *key = browser_storage_key(storage, index);
        return key ? JS_NewString(ctx, key) : JS_NULL;
    }
    case STORAGE_API_GET: {
        if (!argc)
            return JS_NULL;
        const char *key = JS_ToCString(ctx, argv[0]);
        if (!key)
            return JS_EXCEPTION;
        const char *value = browser_storage_get(storage, key);
        JS_FreeCString(ctx, key);
        return value ? JS_NewString(ctx, value) : JS_NULL;
    }
    case STORAGE_API_SET: {
        if (argc < 2)
            return JS_NewInt32(ctx, 1);
        const char *key = JS_ToCString(ctx, argv[0]);
        if (!key)
            return JS_EXCEPTION;
        const char *value = JS_ToCString(ctx, argv[1]);
        if (!value) {
            JS_FreeCString(ctx, key);
            return JS_EXCEPTION;
        }
        const int status = browser_storage_set(storage, key, value);
        JS_FreeCString(ctx, key);
        JS_FreeCString(ctx, value);
        return JS_NewInt32(ctx, status);
    }
    case STORAGE_API_REMOVE: {
        if (!argc)
            return JS_UNDEFINED;
        const char *key = JS_ToCString(ctx, argv[0]);
        if (!key)
            return JS_EXCEPTION;
        browser_storage_remove(storage, key);
        JS_FreeCString(ctx, key);
        return JS_UNDEFINED;
    }
    case STORAGE_API_CLEAR:
        browser_storage_clear(storage);
        return JS_UNDEFINED;
    }
    return JS_UNDEFINED;
}

static JSValue storage_api_new(JSContext *ctx, int kind)
{
    static const char *const names[] = { "length", "key", "get", "set", "remove", "clear" };
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object))
        return object;
    for (int i = 0; i < (int)(sizeof(names) / sizeof(*names)); ++i) {
        JSValue function = JS_NewCFunctionMagic(ctx, storage_api_call, names[i], i == 3 ? 2 : 1,
                                                JS_CFUNC_generic_magic,
                                                kind * STORAGE_API_STRIDE + i);
        if (JS_IsException(function) || JS_SetPropertyStr(ctx, object, names[i], function) < 0) {
            JS_FreeValue(ctx, object);
            return JS_EXCEPTION;
        }
    }
    return object;
}

struct script_metrics {
    size_t scripts, ran;
    bool mutated;
};

static struct script_run *run_scripts_impl(lxb_html_document_t *document, browser_resource_loader load,
                                      void *context, bool live, const char *address,
                                           struct script_metrics *metrics)
{
    struct {
        size_t start, size;
        int type;
        char url[BROWSER_URL_BYTES];
        lxb_dom_node_t *node;
    } scripts[SCRIPT_LIMIT];
    size_t count = 0, used = 0, external = 0;
    lxb_dom_document_t *doc = lxb_dom_interface_document(document);
    lxb_dom_node_t *root = lxb_dom_interface_node(lxb_dom_document_element(doc));
    if (!root)
        return NULL;
    char *source = NULL;
    const char *map_source = NULL;
    size_t map_size = 0;
    bool module_seen = false, base_seen = false;
    char module_base[BROWSER_URL_BYTES] = "";
    if (address)
        snprintf(module_base, sizeof(module_base), "%s", address);
    for (lxb_dom_node_t *node = root->first_child; node && count < SCRIPT_LIMIT;) {
        if (node->type == LXB_DOM_NODE_TYPE_ELEMENT && module_base[0] &&
            !base_seen && node->local_name == LXB_TAG_BASE) {
            const lxb_char_t *href = lxb_dom_element_get_attribute(lxb_dom_interface_element(node),
                (const lxb_char_t *)"href", 4, NULL);
            if (href && *href) {
                base_seen = true;
                resolve_page_link(address, (const char *)href, module_base, sizeof(module_base));
            }
        }
        if (!module_seen && !map_source && node->type == LXB_DOM_NODE_TYPE_ELEMENT &&
            node->local_name == LXB_TAG_SCRIPT && node->first_child &&
            node->first_child->type == LXB_DOM_NODE_TYPE_TEXT) {
            lxb_dom_element_t *element = lxb_dom_interface_element(node);
            const lxb_char_t *kind = lxb_dom_element_get_attribute(element, (const lxb_char_t *)"type", 4, NULL);
            if (kind && !strcasecmp((const char *)kind, "importmap") &&
                !lxb_dom_element_has_attribute(element, (const lxb_char_t *)"src", 3)) {
                const lexbor_str_t *text = &lxb_dom_interface_character_data(node->first_child)->data;
                map_source = (const char *)text->data;
                map_size = text->length;
            }
        }
        const int type = script_type(node);
        module_seen |= type == JS_EVAL_TYPE_MODULE;
        if (type >= 0) {
            lxb_dom_element_t *element = lxb_dom_interface_element(node);
            size_t href_size = 0, length = 0;
            const lxb_char_t *href = lxb_dom_element_get_attribute(element, (const lxb_char_t *)"src", 3,
                                                                    &href_size);
            char *download = NULL;
            const char *data = NULL;
            char url[BROWSER_URL_BYTES] = "";
            if (href && module_base[0] && href_size && href_size < sizeof(url) &&
                !memchr(href, 0, href_size))
                resolve_page_link(module_base, (const char *)href, url, sizeof(url));
            if (type == JS_EVAL_TYPE_MODULE && href && url[0] &&
                !lxb_dom_element_has_attribute(element, (const lxb_char_t *)"integrity", 9)) {
                scripts[count].start = scripts[count].size = 0;
                scripts[count].type = type;
                scripts[count].node = node;
                strcpy(scripts[count++].url, url);
            } else if (type != JS_EVAL_TYPE_MODULE && href && load && href_size && href_size < BROWSER_URL_BYTES &&
                external < EXTERNAL_LIMIT && used < SOURCE_LIMIT - 1 &&
                !memchr(href, 0, href_size) &&
                !lxb_dom_element_has_attribute(element, (const lxb_char_t *)"integrity", 9)) {
                ++external;
                download = load(context, (const char *)href, &length);
                data = download;
            } else if (!href && node->first_child && node->first_child->type == LXB_DOM_NODE_TYPE_TEXT) {
                lexbor_str_t *text = &lxb_dom_interface_character_data(node->first_child)->data;
                data = (const char *)text->data;
                length = text->length;
            }
            if (data && length && length < SOURCE_LIMIT - used) {
                if (!source && !(source = malloc(SOURCE_LIMIT))) {
                    metrics->scripts = count;
                    free(download);
                    return NULL;
                }
                memcpy(source + used, data, length);
                source[used + length] = 0;
                scripts[count].start = used;
                scripts[count].size = length;
                scripts[count].type = type;
                scripts[count].node = node;
                strcpy(scripts[count].url, url);
                ++count;
                used += length + 1;
            }
            free(download);
        }
        if (node->first_child && node->local_name != LXB_TAG_TEMPLATE) {
            node = node->first_child;
        } else {
            while (node != root && !node->next)
                node = node->parent;
            node = node == root ? NULL : node->next;
        }
    }
    metrics->scripts = count;
    if (!count)
        return NULL;
    unsigned serial = 0;
    {
        for (lxb_dom_node_t *node = root; node;) {
            if (node->type == LXB_DOM_NODE_TYPE_ELEMENT) {
                char id[16];
                int size = snprintf(id, sizeof(id), "%u", ++serial);
                if (!lxb_dom_element_set_attribute(lxb_dom_interface_element(node),
                    (const lxb_char_t *)"data-xbw-node", 13, (const lxb_char_t *)id, (size_t)size)) {
                    free(source);
                    return NULL;
                }
            }
            if (node->first_child && node->local_name != LXB_TAG_TEMPLATE) {
                node = node->first_child;
            } else {
                while (node != root && !node->next)
                    node = node->parent;
                node = node == root ? NULL : node->next;
            }
        }
    }

    static const JSMallocFunctions memory = {allocate_zero, allocate, release, resize, allocation_size};
    struct script_run *run = calloc(1, sizeof(*run));
    if (!run) {
        free(source);
        return NULL;
    }
    run->document = doc;
    run->node_serial = serial;
    /* A8: локальное хранилище — только для живой страницы с адресом;
     * предварительный прогон скриптов работает в памяти. */
    run->storage = browser_storage_open(address, live && address && *address);
    run->session_storage = browser_storage_open(address, false);
    dom_remember_controls(run, root);
    if (address)
        snprintf(run->address, sizeof(run->address), "%s", address);
    snprintf(run->module_base, sizeof(run->module_base), "%s", module_base);
    run->started = now_ms();
    run->deadline = run->started + WATCHDOG_MS;
    run->dom_calls = DOM_CALL_LIMIT;
    const JSRuntimeOptions options = {
        .version = JS_RUNTIME_OPTIONS_VERSION,
        .malloc_functions = &memory,
        .malloc_opaque = run,
#ifdef __XSDK__
        .random_bytes = xbox_script_random,
#endif
    };
    JSRuntime *runtime = JS_NewRuntime3(&options);
    if (!runtime) {
        SCRIPT_LOG("QuickJS runtime initialization failed");
        free(run);
        free(source);
        return NULL;
    }
    JS_SetInterruptHandler(runtime, interrupt, run);
    JS_SetModuleLoaderFunc(runtime, normalize_module, load_module, run);
    JS_SetMaxStackSize(runtime, STACK_LIMIT);
    JS_SetCanBlock(runtime, false);
    JSContext *ctx = JS_NewContext(runtime);
    if (!ctx) {
        SCRIPT_LOG("QuickJS context initialization failed");
        JS_FreeRuntime(runtime);
        free(run);
        free(source);
        return NULL;
    }

    run->runtime = runtime;
    JS_SetGCThreshold(runtime, 256 * 1024);
    run->context = ctx;
    JS_SetContextOpaque(ctx, run);
    read_import_map(run, map_source, map_size);
    JSValue global = JS_GetGlobalObject(ctx);
    const char *const names[] = {"__has", "__text", "__setText", "__hidden", "__setHidden", "__class", "__setClass", "__nodeId", "__style", "__setStyle", "__getAttr", "__setAttr", "__removeAttr", "__value", "__setValue", "__validate"};
    for (int i = 0; i < (int)(sizeof(names) / sizeof(*names)); ++i)
        JS_SetPropertyStr(ctx, global, names[i],
                          JS_NewCFunctionMagic(ctx, dom_access, names[i], 3, JS_CFUNC_generic_magic, i));
    JS_SetPropertyStr(ctx, global, "setTimeout",
                      JS_NewCFunctionMagic(ctx, schedule_timer, "setTimeout", 2, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, global, "setInterval",
                      JS_NewCFunctionMagic(ctx, schedule_timer, "setInterval", 2, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, global, "clearTimeout", JS_NewCFunction(ctx, clear_timer, "clearTimeout", 1));
    JS_SetPropertyStr(ctx, global, "clearInterval", JS_NewCFunction(ctx, clear_timer, "clearInterval", 1));
    JS_SetPropertyStr(ctx, global, "requestAnimationFrame",
                      JS_NewCFunctionMagic(ctx, schedule_timer, "requestAnimationFrame", 1, JS_CFUNC_generic_magic, 2));
    JS_SetPropertyStr(ctx, global, "cancelAnimationFrame", JS_NewCFunction(ctx, clear_timer, "cancelAnimationFrame", 1));
    JS_SetPropertyStr(ctx, global, "__tree", JS_NewCFunction(ctx, dom_tree, "__tree", 4));
    JS_SetPropertyStr(ctx, global, "__twLog", JS_NewCFunction(ctx, script_console_log, "__twLog", 4));
    JSValue local_storage_api = storage_api_new(ctx, 0);
    if (JS_IsException(local_storage_api))
        free_exception(ctx);
    else
        JS_SetPropertyStr(ctx, global, "__localStorage", local_storage_api);
    JSValue session_storage_api = storage_api_new(ctx, 1);
    if (JS_IsException(session_storage_api))
        free_exception(ctx);
    else
        JS_SetPropertyStr(ctx, global, "__sessionStorage", session_storage_api);
    JS_FreeValue(ctx, global);

    static const char setup[] =
        "(function(has,text,setText,hidden,setHidden,getClass,setClass,nodeId,getStyle,setStyle,getAttr,setAttr,removeAttr,value,setValue,validate,tree,localStorageApi,sessionStorageApi){"
        "  if(typeof console==='undefined'){"
        "    const __emit=function(){if(typeof globalThis.__twLog==='function')globalThis.__twLog.apply(null,arguments);};"
        "    globalThis.console={log:__emit,warn:__emit,error:__emit,info:__emit,debug:__emit,trace:__emit};"
        "  }"
        PAGE_DOM_BOOTSTRAP
        "  function declarations(css){"
        "    const out=[];let start=0,colon=-1,quote='',depth=0;"
        "    for(let i=0;i<=css.length;i++){"
        "      const c=css[i];"
        "      if(c==='\\\\'){i++;continue;}"
        "      if(quote){if(c===quote)quote='';continue;}"
        "      if(c===\"'\"||c==='\"'){quote=c;continue;}"
        "      if(c==='/'&&css[i+1]==='*'){const end=css.indexOf('*/',i+2);"
        "        if(end<0)break;i=end+1;continue;}"
        "      if(c==='('||c==='['||c==='{')depth++;"
        "      if(c===')'||c===']'||c==='}')depth--;"
        "      if(depth===0&&c===':'&&colon<0)colon=i;"
        "      if(depth===0&&(c===';'||i===css.length)){"
        "        if(colon>=0){const name=css.slice(start,colon).replace(/\\/\\*[\\s\\S]*?\\*\\//g,'').trim();"
        "          const raw=css.slice(colon+1,i).trim(),important=/!\\s*important$/i.test(raw);"
        "          out.push([name,important?raw.replace(/!\\s*important$/i,'').trim():raw,important]);}"
        "        start=i+1;colon=-1;}"
        "    }return out;"
        "  }"
        "  const normalize=name=>name.startsWith('--')?name:name.toLowerCase();"
        "  function elementWrapper(key){"
        "    const selector=false;"
        "    const style=countObject({get cssText(){return getStyle(key,selector);},"
        "      set cssText(value){write('style',value);},"
        "      getPropertyValue(name){name=normalize(String(name));let best;"
        "        for(const entry of declarations(this.cssText))"
        "          if(normalize(entry[0])===name&&(!best||!best[2]||entry[2]))best=entry;"
        "        return best?best[1]:'';},"
        "      removeProperty(name){name=normalize(String(name));const old=this.getPropertyValue(name);"
        "        this.cssText=declarations(this.cssText).filter(d=>normalize(d[0])!==name)"
        "          .map(d=>d[0]+':'+d[1]+(d[2]?' !important':'')+';').join('');return old;},"
        "      setProperty(name,value,priority=''){name=normalize(String(name));value=String(value);"
        "        priority=String(priority).toLowerCase();"
        "        if(!/^(?:--[\\w-]+|-?[a-z][a-z0-9-]*)$/.test(name)||(priority&&priority!=='important'))return;"
        "        if(!value){this.removeProperty(name);return;}"
        "        const parsed=declarations(name+':'+value);"
        "        if(parsed.length!==1||parsed[0][2]||parsed[0][1]!==value.trim())return;"
        "        const rest=declarations(this.cssText).filter(d=>normalize(d[0])!==name);"
        "        rest.push([name,value,!!priority]);"
        "        this.cssText=rest.map(d=>d[0]+':'+d[1]+(d[2]?' !important':'')+';').join('');}},'style');"
        "    const read=name=>getAttr(key,selector,String(name));"
        "    const write=(name,value)=>{name=String(name).toLowerCase();value=String(value);"
        "      const oldValue=records.size?read(name):null;setAttr(key,selector,name,value);"
        "      mutation('attributes',wrap(key),{attributeName:name,oldValue});};"
        "    const remove=name=>{name=String(name).toLowerCase();const oldValue=read(name);"
        "      if(oldValue!==null){removeAttr(key,selector,name);mutation('attributes',wrap(key),{attributeName:name,oldValue});}};"
        "    const tokens=()=>[...new Set((read('class')||'').split(/[\\t\\n\\f\\r ]+/).filter(Boolean))];"
        "    const token=value=>{value=String(value);if(!value||/[\\t\\n\\f\\r ]/.test(value))"
        "      throw new TypeError('Invalid class token');return value;};"
        "    const classList=countObject({contains(value){return tokens().includes(token(value));},"
        "      add(...values){const adding=values.map(token);write('class',[...new Set([...tokens(),...adding])].join(' '));},"
        "      remove(...values){const removing=values.map(token);write('class',tokens().filter(v=>!removing.includes(v)).join(' '));},"
        "      toggle(value,force){value=token(value);const present=this.contains(value);"
        "        const next=arguments.length>1?!!force:!present;"
        "        if(next!==present){if(next)this.add(value);else this.remove(value);}return next;}},'classList');"
        "    const cssName=name=>name==='cssFloat'?'float':name.replace(/[A-Z]/g,c=>'-'+c.toLowerCase());"
        "    const inlineStyle=new Proxy(style,{"
        "      get(target,key){return typeof key!=='string'||key in target?Reflect.get(target,key):target.getPropertyValue(cssName(key));},"
        "      set(target,key,value){if(typeof key!=='string'||key in target)return Reflect.set(target,key,value);"
        "        target.setProperty(cssName(key),value?? '');return true;}});"
        "    return countObject({get checked(){return read('checked')!=null;},set checked(v){tree(21,key,!!v);},get value(){return value(key,selector);},set value(v){setValue(key,selector,String(v));},get style(){return inlineStyle;},get classList(){return classList;},"
        "      checkValidity(){return validate(key,selector,false);},reportValidity(){return validate(key,selector,true);},"
        "      getAttribute:read,setAttribute:write,removeAttribute:remove,hasAttribute:name=>read(name)!=null,"
        "      get textContent(){return text(key,selector);},"
        "      set textContent(value){"
        "        const target=wrap(key), watched=records.size>0, isText=target.nodeType===3;"
        "        const oldValue=watched&&isText?text(key,selector):null;"
        "        const removedNodes=watched&&!isText?target.childNodes:[];"
        "        setText(key,selector,String(value ?? ''));"
        "        if(watched)mutation(isText?'characterData':'childList',target,"
        "          isText?{oldValue}:{removedNodes,addedNodes:target.childNodes});},"
        "      get className(){return getClass(key,selector);},"
        "      set className(value){write('class',value);},"
        "      get hidden(){return hidden(key,selector);},"
        "      set hidden(value){if(value)write('hidden','');else remove('hidden');}},'');"
        "  }"
        "  globalThis.window=globalThis;"
        "  for(const name of ['setTimeout','setInterval']){"
        "    const schedule=globalThis[name];"
        "    globalThis[name]=(fn,delay,...args)=>schedule("
        "      typeof fn==='function'&&args.length?()=>fn.apply(globalThis,args):fn,delay);}"
        "  initializeDocument();"
        "  for(const key of ['__has','__text','__setText','__hidden','__setHidden','__class','__setClass','__nodeId','__style','__setStyle','__getAttr','__setAttr','__removeAttr','__value','__setValue','__validate','__tree','__localStorage','__sessionStorage'])delete globalThis[key];"
        "  return nativeEvent;"
        "})(__has,__text,__setText,__hidden,__setHidden,__class,__setClass,__nodeId,__style,__setStyle,__getAttr,__setAttr,__removeAttr,__value,__setValue,__validate,__tree,__localStorage,__sessionStorage);";
    if (live) {
        run->fetch = script_fetch_open(ctx, address, browser_ca_file());
        if (run->fetch) {
            JSValue result = JS_Eval(ctx, FETCH_BOOTSTRAP, sizeof(FETCH_BOOTSTRAP) - 1,
                                     "<fetch>", JS_EVAL_TYPE_GLOBAL);
            if (JS_IsException(result))
                free_exception(ctx);
            JS_FreeValue(ctx, result);
        }
    }
    JSValue ready = JS_Eval(ctx, setup, sizeof(setup) - 1, "<dom>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(ready)) {
        SCRIPT_LOG("DOM bootstrap failed");
        free_exception(ctx);
    } else {
        run->dispatch = ready;
        bool watchdog_stopped = false;
        for (size_t i = 0; i < count && !script_time_expired(run); ++i) {
            run->write_anchor = scripts[i].node;
            /* A3: watchdog 500 мс на каждый скрипт страницы. */
            run->watchdog_started = now_ms();
            run->deadline = run->watchdog_started + WATCHDOG_MS;
            run->watchdog_script = (unsigned)i + 1;
            run->watchdog_fired = false;
            char filename[BROWSER_URL_BYTES + 24];
            if (scripts[i].url[0])
                snprintf(filename, sizeof(filename), "%s", scripts[i].url);
            else if (run->module_base[0])
                snprintf(filename, sizeof(filename), "%.*s#inline-%u",
                         (int)strcspn(run->module_base, "#"), run->module_base, (unsigned)i);
            else
                snprintf(filename, sizeof(filename), "<inline-%u>", (unsigned)i);
            JSValue result;
            if (scripts[i].type == JS_EVAL_TYPE_MODULE && !scripts[i].size) {
                run->entry_loading = true;
                result = JS_LoadModule(ctx, run->module_base, scripts[i].url, JS_UNDEFINED);
                run->entry_loading = false;
            } else {
                result = JS_Eval(ctx, source + scripts[i].start, scripts[i].size, filename, scripts[i].type);
            }
            if (JS_IsException(result))
                free_exception(ctx);
            else if (scripts[i].type != JS_EVAL_TYPE_MODULE ||
                     JS_PromiseState(ctx, result) == JS_PROMISE_FULFILLED)
                ++metrics->ran;
            JS_FreeValue(ctx, result);
            if (run->watchdog_fired) {
                const uint64_t spent = now_ms() - run->watchdog_started;
                script_watchdog_log(spent, run->watchdog_script);
                ++script_watchdog_events;
                watchdog_stopped = true;
                break;
            }
        }
        run->watchdog_script = 0;
        run->write_anchor = NULL;
        run->deadline = now_ms() + WATCHDOG_MS;
        if (!watchdog_stopped && !script_time_expired(run)) {
            JSValue result = JS_Call(ctx, ready, JS_UNDEFINED, 0, NULL);
            if (JS_IsException(result))
                free_exception(ctx);
            JS_FreeValue(ctx, result);
        }
        for (unsigned i = 0; i < JOB_LIMIT && !watchdog_stopped && !script_time_expired(run); ++i) {
            JSContext *job_ctx = NULL;
            int result = JS_ExecutePendingJob(runtime, &job_ctx);
            if (result < 0 && job_ctx)
                free_exception(job_ctx);
            if (result <= 0)
                break;
        }
    }
    metrics->mutated = run->changed;
    free(source);
    if (live && !JS_IsException(ready)) {
        run->load_pending = true;
        SCRIPT_LOG("QuickJS runtime and DOM initialized");
        return run;
    }
    JS_FreeValue(ctx, ready);
    dom_log_stats(ctx, run);
    if (pending_submission_ready) {
        form_submission_free(&pending_submission);
        pending_submission_ready = false;
        pending_timer_announced = false;
    }
    script_fetch_close(run->fetch);
    browser_storage_close(run->storage);
    browser_storage_close(run->session_storage);
    clear_all_timers(run);
    JS_FreeContext(ctx);
    JS_FreeRuntime(runtime);
    free(run->mappings);
    free(run);
    return NULL;
}

static struct script_run *run_scripts(lxb_html_document_t *document, browser_resource_loader load,
                                      void *context, bool live, const char *address)
{
    struct script_metrics metrics = {0};
    const uint64_t start = now_ms();
    struct script_run *run = run_scripts_impl(document, load, context, live, address, &metrics);
#ifdef __XSDK__
    xsdk_log_write(
#else
    printf(
#endif
        "js: run live=%d scripts=%zu ran=%zu mutated=%d ms=%llu"
#ifndef __XSDK__
        "\n"
#endif
        , metrics.ran != 0, metrics.scripts, metrics.ran, metrics.mutated,
        (unsigned long long)(now_ms() - start));
    return run;
}

void browser_run_scripts(lxb_html_document_t *document, browser_resource_loader load, void *context)
{
    run_scripts(document, load, context, false, NULL);
}

struct script_run *browser_script_start(lxb_html_document_t *document, browser_resource_loader load, void *context, const char *address)
{
    return run_scripts(document, load, context, true, address);
}

static void call_event(struct script_run *run, lxb_dom_node_t *target, bool form_change,
                       const char *submitter, bool invalid, bool *canceled)
{
    JSContext *ctx = run->context;
    JSValue argument = JS_NewArray(ctx);
    if (JS_IsException(argument)) {
        free_exception(ctx);
        return;
    }
    unsigned count = 0;
    for (lxb_dom_node_t *node = target;
         node && count < 1u; node = node->parent) {
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT)
            continue;
        size_t size = 0;
        const lxb_char_t *serial = lxb_dom_element_get_attribute(
            lxb_dom_interface_element(node), (const lxb_char_t *)"data-xbw-node", 13, &size);
        if (!serial)
            continue;
        if (JS_SetPropertyUint32(ctx, argument, count++,
                                 JS_NewStringLen(ctx, (const char *)serial, size)) < 0) {
            JS_FreeValue(ctx, argument);
            free_exception(ctx);
            return;
        }
    }
    if (!count) {
        JS_FreeValue(ctx, argument);
        return;
    }
    JSValue arguments[] = {argument, JS_NewBool(ctx, form_change),
                           submitter ? JS_NewString(ctx, submitter) : JS_UNDEFINED,
                           JS_NewBool(ctx, invalid)};
    JSValue result = JS_Call(ctx, run->dispatch, JS_UNDEFINED, 4, arguments);
    if (canceled && !JS_IsException(result))
        *canceled = JS_ToBool(ctx, result) != 0;
    JS_FreeValue(ctx, arguments[2]);
    if (JS_IsException(result))
        free_exception(run->context);
    JS_FreeValue(run->context, result);
    JS_FreeValue(run->context, argument);
}

static void begin_event(struct script_run *run)
{
    JS_UpdateStackTop(run->runtime);
    run->deadline = now_ms() + 12;
    run->watchdog_script = 0;
    run->dom_calls = DOM_CALL_LIMIT;
    run->changed = false;
}

static void finish_event(struct script_run *run)
{
    for (unsigned i = 0; i < JOB_LIMIT && !script_time_expired(run); ++i) {
        JSContext *job = NULL;
        int status = JS_ExecutePendingJob(run->runtime, &job);
        if (status < 0 && job)
            free_exception(job);
        if (status <= 0)
            break;
    }
}

static bool dispatch_event(struct script_run *run, lxb_dom_node_t *target, bool form_change, bool *canceled)
{
    if (!run || !target)
        return false;
    begin_event(run);
    call_event(run, target, form_change, NULL, false, canceled);
    finish_event(run);
    return run->changed;
}

struct validation {
    struct script_run *run;
    bool report;
};

static void invalid_event(lxb_dom_node_t *control, void *context)
{
    const struct validation *validation = context;
    struct script_run *run = validation->run;
    bool canceled = false;
    if (!script_time_expired(run))
        call_event(run, control, false, NULL, true, &canceled);
    if (validation->report && !canceled)
        run->validation_hint = true;
}

static bool validate(struct script_run *run, lxb_dom_node_t *target, bool report)
{
    if (run->validating)
        return !form_visit_invalid(target, NULL, NULL);
    run->validating = true;
    struct validation validation = {run, report};
    const bool valid = !form_visit_invalid(target, invalid_event, &validation);
    run->validating = false;
    return valid;
}

static lxb_dom_node_t *event_target(struct script_run *run, const char *id)
{
    if (!run || !id || !*id || strlen(id) > 10 || id[strspn(id, "0123456789")])
        return NULL;
    char selector[40];
    int length = snprintf(selector, sizeof(selector), "[data-xbw-node=\"%s\"]", id);
    if (length <= 0 || (size_t)length >= sizeof(selector))
        return NULL;
    lxb_dom_element_t *element = lookup(run, selector, (size_t)length, true);
    return element ? lxb_dom_interface_node(element) : NULL;
}

bool browser_script_click(struct script_run *run, const char *id, bool *canceled)
{
    *canceled = false;
    return dispatch_event(run, event_target(run, id), false, canceled);
}

bool browser_script_set_form_value(struct script_run *run, lxb_dom_node_t *node, const char *value)
{
    if (!node)
        return false;
    if (run && node->local_name == LXB_TAG_TEXTAREA) {
        const size_t size = strlen(value);
        return form_control_kind(node) == FORM_CONTROL_TEXT && size < 512 &&
               dom_set_text(run, node, (const lxb_char_t *)value, size);
    }
    return form_control_set_value(node, value);
}

bool browser_script_form_changed(struct script_run *run, const char *id)
{
    return dispatch_event(run, event_target(run, id), true, NULL);
}

const char *browser_script_form_action(void)
{
    return script_form_action;
}

bool browser_script_form_post(void)
{
    return script_form_post;
}

bool browser_script_has_pending_submission(void)
{
    return pending_submission_ready;
}

bool browser_script_take_blocked_submit(void)
{
    const bool blocked = script_form_blocked;
    script_form_blocked = false;
    pending_timer_announced = false;
    return blocked;
}

bool browser_script_take_pending_submission(struct form_submission *out)
{
    if (!pending_submission_ready || !out)
        return false;
    *out = pending_submission;
    pending_submission = (struct form_submission){0};
    pending_submission_ready = false;
    pending_timer_announced = false;
    return true;
}

static void script_attr_copy(lxb_dom_node_t *node, const char *name, char *out, size_t capacity)
{
    out[0] = 0;
    if (!node)
        return;
    size_t length = 0;
    const lxb_char_t *value = dom_attr(node, name, &length);
    if (!value || !length || length >= capacity)
        return;
    memcpy(out, value, length);
    out[length] = 0;
}

/* A5: запомнить method/action формы до событий — нужно и при preventDefault. */
static void script_note_form_submit(struct script_run *run, lxb_dom_node_t *form, lxb_dom_node_t *submitter)
{
    script_form_action[0] = 0;
    script_form_post = false;
    if (!run || !form)
        return;
    char method[16] = "", action[BROWSER_URL_BYTES] = "";
    if (submitter)
        script_attr_copy(submitter, "formmethod", method, sizeof(method));
    if (!method[0])
        script_attr_copy(form, "method", method, sizeof(method));
    script_form_post = !strcasecmp(method, "post");
    if (submitter)
        script_attr_copy(submitter, "formaction", action, sizeof(action));
    if (!action[0])
        script_attr_copy(form, "action", action, sizeof(action));
    const char *document = run->address[0] ? run->address : run->module_base;
    if (!document[0]) {
        snprintf(script_form_action, sizeof(script_form_action), "%s", action);
        return;
    }
    if (!action[0]) {
        snprintf(script_form_action, sizeof(script_form_action), "%s", document);
        return;
    }
    if (resolve_page_link(document, action, script_form_action, sizeof(script_form_action)))
        snprintf(script_form_action, sizeof(script_form_action), "%s", action);
}

bool browser_script_submit(struct script_run *run, lxb_dom_node_t *form,
                           lxb_dom_node_t *submitter, bool *canceled, bool *missing_required)
{
    const char *id = form_control_node_id(submitter);
    *canceled = false;
    *missing_required = false;
    if (!form)
        return false;
    script_note_form_submit(run, form, submitter);
    const bool skip = form_skips_validation(form, submitter);
    if (!run) {
        *missing_required = !skip && form_required_missing(form, submitter);
        return false;
    }
    begin_event(run);
    *canceled = true;
    *missing_required = !skip && !validate(run, form, true);
    if (!*missing_required && id)
        call_event(run, form, false, id, false, canceled);
    finish_event(run);
    return run->changed;
}

bool browser_script_take_validation_hint(struct script_run *run)
{
    if (!run)
        return false;
    const bool hint = run->validation_hint;
    run->validation_hint = false;
    return hint;
}

bool browser_script_timer_due(const struct script_run *run)
{
    if (!run)
        return false;
    if ((pending_submission_ready || script_form_blocked) && !pending_timer_announced) {
        pending_timer_announced = true;
        return true;
    }
    if (run->load_pending || script_fetch_ready(run->fetch) || JS_IsJobPending(run->runtime))
        return true;
    const uint64_t now = now_ms();
    for (unsigned i = 0; i < TIMER_CAPACITY; ++i)
        if (run->timers[i].id && run->timers[i].due <= now)
            return true;
    return false;
}

bool browser_script_tick(struct script_run *run)
{
    if (!run)
        return false;
    JS_UpdateStackTop(run->runtime);
    const uint64_t now = now_ms();
    const uint32_t batch_end = run->next_timer;
    run->deadline = now + 12;
    run->watchdog_script = 0;
    run->dom_calls = DOM_CALL_LIMIT;
    run->changed = false;
    JSContext *ctx = run->context;
    if (run->load_pending) {
        run->load_pending = false;
        JSValue result = JS_Call(ctx, run->dispatch, JS_UNDEFINED, 1, (JSValueConst[]){JS_NULL});
        if (JS_IsException(result))
            free_exception(ctx);
        JS_FreeValue(ctx, result);
    }
    script_fetch_poll(run->fetch);
    for (unsigned i = 0; i < JOB_LIMIT && !script_time_expired(run); ++i) {
        JSContext *job = NULL;
        int status = JS_ExecutePendingJob(run->runtime, &job);
        if (status < 0 && job)
            free_exception(job);
        if (status <= 0)
            break;
    }
    for (unsigned count = 0; count < TIMER_BATCH && !script_time_expired(run); ++count) {
        struct script_timer *next = NULL;
        for (unsigned i = 0; i < TIMER_CAPACITY; ++i) {
            struct script_timer *timer = &run->timers[i];
            if (timer->id && timer->id <= batch_end && timer->due <= now &&
                (!next || timer->due < next->due ||
                 (timer->due == next->due && timer->id < next->id)))
                next = timer;
        }
        if (!next)
            break;
        JSValue callback = next->callback;
        if (next->interval) {
            callback = JS_DupValue(ctx, callback);
            next->due = now + next->interval;
        } else {
            next->id = 0;
        }
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue timestamp = JS_NewFloat64(ctx, (double)(now - run->started));
        JSValue result = JS_Call(ctx, callback, global, next->animation ? 1 : 0, &timestamp);
        JS_FreeValue(ctx, timestamp);
        if (JS_IsException(result))
            free_exception(ctx);
        JS_FreeValue(ctx, result);
        JS_FreeValue(ctx, global);
        JS_FreeValue(ctx, callback);
        for (unsigned i = 0; i < JOB_LIMIT && !script_time_expired(run); ++i) {
            JSContext *job = NULL;
            int status = JS_ExecutePendingJob(run->runtime, &job);
            if (status < 0 && job)
                free_exception(job);
            if (status <= 0)
                break;
        }
    }
    return run->changed;
}

void browser_script_close(struct script_run *run)
{
    if (!run)
        return;
    JS_UpdateStackTop(run->runtime);
    dom_log_stats(run->context, run);
    if (pending_submission_ready) {
        form_submission_free(&pending_submission);
        pending_submission_ready = false;
        pending_timer_announced = false;
    }
    script_fetch_close(run->fetch);
    browser_storage_close(run->storage);
    browser_storage_close(run->session_storage);
    clear_all_timers(run);
    JS_FreeValue(run->context, run->dispatch);
    JS_FreeContext(run->context);
    JS_FreeRuntime(run->runtime);
    free(run->mappings);
    free(run);
}
