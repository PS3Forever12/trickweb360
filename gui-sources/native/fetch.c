/* SPDX-License-Identifier: GPL-2.0-only */
#include "fetch.h"
#include "transport.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

/* Bound completed response buffers to 8 MiB across documents. */
enum { FETCH_LIMIT = 16, POST_LIMIT = 256 * 1024 };

struct request {
    struct request *next;
    char url[512], document[512];
    char *ca_file, *body, *headers;
    size_t body_size;
    bool post, done, abandoned, failed;
    atomic_bool canceled;
    enum web_request_credentials credentials;
    struct page page;
};

struct slot {
    struct request *job;
    JSValue callbacks[2];
    uint32_t ticket;
};

struct script_fetch {
    JSContext *ctx;
    char *document, *ca_file;
    uint32_t next_ticket;
    struct slot slots[FETCH_LIMIT];
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t available = PTHREAD_COND_INITIALIZER;
static pthread_t worker;
static struct request *head, *tail;
static unsigned outstanding;
static bool started, stopping;

static void destroy_request(struct request *job)
{
    free_page(&job->page);
    free(job->body);
    free(job->headers);
    free(job->ca_file);
    free(job);
}

static void *network_loop(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (!head && !stopping)
            pthread_cond_wait(&available, &lock);
        if (!head && stopping)
            break;
        struct request *job = head;
        head = job->next;
        if (!head)
            tail = NULL;
        bool skip = job->abandoned;
        pthread_mutex_unlock(&lock);
        if (!skip) {
            char error[256];
            struct web_request request = {
                .method = job->post ? WEB_REQUEST_POST_URLENCODED : WEB_REQUEST_GET,
                .script_origin = job->document, .body = job->body, .body_size = job->body_size,
                .headers = job->headers, .cancel = &job->canceled, .credentials = job->credentials
            };
            job->failed = transport_web_request(job->url, job->ca_file, &request,
                                                &job->page, error, sizeof(error)) != 0;
        }
        pthread_mutex_lock(&lock);
        job->done = true;
        if (job->abandoned) {
            --outstanding;
            destroy_request(job);
        }
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

static bool enqueue(struct request *job)
{
    pthread_mutex_lock(&lock);
    if (!started && !stopping)
        started = pthread_create(&worker, NULL, network_loop, NULL) == 0;
    bool accepted = started && !stopping && outstanding < FETCH_LIMIT;
    if (accepted) {
        if (tail)
            tail->next = job;
        else
            head = job;
        tail = job;
        ++outstanding;
        pthread_cond_signal(&available);
    }
    pthread_mutex_unlock(&lock);
    return accepted;
}

static void abandon(struct request *job)
{
    pthread_mutex_lock(&lock);
    if (job->done) {
        --outstanding;
        destroy_request(job);
    } else {
        job->abandoned = true;
        atomic_store(&job->canceled, true);
    }
    pthread_mutex_unlock(&lock);
}

void script_fetch_shutdown(void)
{
    pthread_mutex_lock(&lock);
    stopping = true;
    const bool join = started;
    pthread_cond_signal(&available);
    pthread_mutex_unlock(&lock);
    if (join)
        pthread_join(worker, NULL);
    pthread_mutex_lock(&lock);
    started = stopping = false;
    pthread_mutex_unlock(&lock);
}

static void abort_slot(JSContext *ctx, struct slot *slot)
{
    struct request *job = slot->job;
    slot->job = NULL;
    abandon(job);
    JSValue error = JS_NewError(ctx);
    if (!JS_IsException(error)) {
        JS_SetPropertyStr(ctx, error, "name", JS_NewString(ctx, "AbortError"));
        JS_SetPropertyStr(ctx, error, "message", JS_NewString(ctx, "Request aborted"));
    } else {
        error = JS_GetException(ctx);
    }
    JSValue result = JS_Call(ctx, slot->callbacks[1], JS_UNDEFINED, 1, &error);
    if (JS_IsException(result))
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, error);
    JS_FreeValue(ctx, slot->callbacks[0]);
    JS_FreeValue(ctx, slot->callbacks[1]);
}

static JSValue cancel_request(JSContext *ctx, JSValueConst self, int argc,
                              JSValueConst *argv, int magic, JSValue *data)
{
    (void)self; (void)argc; (void)argv;
    struct script_fetch *state = JS_GetOpaque(data[0], (JSClassID)magic);
    uint32_t ticket = 0;
    if (!state || JS_ToUint32(ctx, &ticket, data[1]) < 0)
        return JS_UNDEFINED;
    for (unsigned i = 0; i < FETCH_LIMIT; ++i) {
        struct slot *slot = &state->slots[i];
        if (!slot->job || slot->ticket != ticket)
            continue;
        abort_slot(ctx, slot);
        break;
    }
    return JS_UNDEFINED;
}

static JSValue start_request(JSContext *ctx, JSValueConst self, int argc,
                             JSValueConst *argv, int magic, JSValue *data)
{
    (void)self;
    struct script_fetch *state = JS_GetOpaque(data[0], (JSClassID)magic);
    if (!state || argc < 3 || !JS_IsString(argv[0]) || !JS_IsString(argv[1]))
        return JS_ThrowTypeError(ctx, "Invalid request");
    unsigned i = 0;
    for (; i < FETCH_LIMIT && state->slots[i].job; ++i) {}
    if (i == FETCH_LIMIT || state->next_ticket == UINT32_MAX)
        return JS_ThrowRangeError(ctx, "Network request limit reached");
    struct request *job = calloc(1, sizeof(*job));
    if (!job)
        return JS_ThrowOutOfMemory(ctx);
    atomic_init(&job->canceled, false);
    size_t input_size;
    const char *input = JS_ToCStringLen(ctx, &input_size, argv[0]);
    const char *method = JS_ToCString(ctx, argv[1]);
    if (!input || !method) {
        JS_FreeCString(ctx, input);
        JS_FreeCString(ctx, method);
        destroy_request(job);
        return JS_EXCEPTION;
    }
    job->post = strcmp(method, "POST") == 0;
    bool valid = !memchr(input, 0, input_size) && (job->post || !strcmp(method, "GET")) &&
                 !resolve_page_link(state->document, input, job->url, sizeof(job->url));
    JS_FreeCString(ctx, input);
    JS_FreeCString(ctx, method);
    if (!JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2])) {
        size_t size;
        const char *body = JS_ToCStringLen(ctx, &size, argv[2]);
        if (!body) {
            destroy_request(job);
            return JS_EXCEPTION;
        }
        if (!job->post || size > POST_LIMIT)
            valid = false;
        else {
            job->body = malloc(size + 1);
            if (job->body) {
                memcpy(job->body, body, size + 1);
                job->body_size = size;
            } else
                valid = false;
        }
        JS_FreeCString(ctx, body);
    }
    if (!valid) {
        destroy_request(job);
        return JS_ThrowTypeError(ctx, "Unsupported URL, method or body");
    }
    if (argc > 3 && JS_IsString(argv[3])) {
        size_t size;
        const char *headers = JS_ToCStringLen(ctx, &size, argv[3]);
        if (!headers) {
            destroy_request(job);
            return JS_EXCEPTION;
        }
        if (size <= 4096 && !memchr(headers, 0, size))
            job->headers = strdup(headers);
        JS_FreeCString(ctx, headers);
        if (!job->headers) {
            destroy_request(job);
            return JS_ThrowTypeError(ctx, "Invalid request headers");
        }
    }
    if (argc > 4) {
        int32_t credentials;
        if (JS_ToInt32(ctx, &credentials, argv[4]) < 0 ||
            credentials < WEB_CREDENTIALS_SAME_ORIGIN || credentials > WEB_CREDENTIALS_INCLUDE) {
            destroy_request(job);
            return JS_ThrowTypeError(ctx, "Invalid credentials mode");
        }
        job->credentials = credentials;
    }
    strcpy(job->document, state->document);
    if (state->ca_file && !(job->ca_file = strdup(state->ca_file))) {
        destroy_request(job);
        return JS_ThrowOutOfMemory(ctx);
    }
    struct slot *slot = &state->slots[i];
    JSValue promise = JS_NewPromiseCapability(ctx, slot->callbacks);
    if (JS_IsException(promise)) {
        destroy_request(job);
        return promise;
    }
    slot->ticket = ++state->next_ticket;
    JSValue closure[2] = {data[0], JS_NewUint32(ctx, slot->ticket)};
    JSValue cancel = JS_NewCFunctionData(ctx, cancel_request, 0, magic, 2, closure);
    JS_FreeValue(ctx, closure[1]);
    if (JS_SetPropertyStr(ctx, promise, "cancel", cancel) < 0) {
        JS_FreeValue(ctx, promise);
        JS_FreeValue(ctx, slot->callbacks[0]);
        JS_FreeValue(ctx, slot->callbacks[1]);
        destroy_request(job);
        return JS_EXCEPTION;
    }
    if (!enqueue(job)) {
        JS_FreeValue(ctx, promise);
        JS_FreeValue(ctx, slot->callbacks[0]);
        JS_FreeValue(ctx, slot->callbacks[1]);
        destroy_request(job);
        return JS_ThrowRangeError(ctx, "Network queue unavailable");
    }
    slot->job = job;
    return promise;
}

static JSValue response_value(JSContext *ctx, const struct page *page)
{
    JSValue result = JS_NewObject(ctx);
    if (JS_IsException(result))
        return result;
    if (JS_SetPropertyStr(ctx, result, "status", JS_NewInt32(ctx, (int)page->status)) < 0 ||
        JS_SetPropertyStr(ctx, result, "url", JS_NewString(ctx, page->effective_url)) < 0 ||
        JS_SetPropertyStr(ctx, result, "body", JS_NewStringLen(ctx, page->body ? page->body : "", page->size)) < 0 ||
        JS_SetPropertyStr(ctx, result, "type", JS_NewString(ctx, page->media_type)) < 0 ||
        JS_SetPropertyStr(ctx, result, "headers", JS_NewString(ctx, page->response_headers ? page->response_headers : "")) < 0 ||
        JS_SetPropertyStr(ctx, result, "bytes", JS_NewArrayBufferCopy(ctx,
            (const uint8_t *)(page->body ? page->body : ""), page->size)) < 0) {
        JS_FreeValue(ctx, result);
        return JS_EXCEPTION;
    }
    return result;
}

bool script_fetch_ready(const struct script_fetch *state)
{
    if (!state)
        return false;
    bool ready = false;
    pthread_mutex_lock(&lock);
    for (unsigned i = 0; i < FETCH_LIMIT && !ready; ++i)
        ready = state->slots[i].job && state->slots[i].job->done;
    pthread_mutex_unlock(&lock);
    return ready;
}

void script_fetch_poll(struct script_fetch *state)
{
    if (!state)
        return;
    JSContext *ctx = state->ctx;
    unsigned completed = 0;
    for (unsigned i = 0; i < FETCH_LIMIT && completed < 4; ++i) {
        struct slot *slot = &state->slots[i];
        pthread_mutex_lock(&lock);
        struct request *job = slot->job;
        bool done = job && job->done;
        if (done)
            --outstanding;
        pthread_mutex_unlock(&lock);
        if (!done)
            continue;
        ++completed;
        JSValue resolve = slot->callbacks[0], reject = slot->callbacks[1];
        slot->job = NULL;
        bool failed = job->failed;
        JSValue value = failed ? JS_NewString(ctx, "Network request failed") : response_value(ctx, &job->page);
        if (JS_IsException(value)) {
            value = JS_GetException(ctx);
            failed = true;
        }
        destroy_request(job);
        JSValue result = JS_Call(ctx, failed ? reject : resolve, JS_UNDEFINED, 1, &value);
        if (JS_IsException(result))
            JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeValue(ctx, result);
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, resolve);
        JS_FreeValue(ctx, reject);
    }
}

void script_fetch_close(struct script_fetch *state)
{
    if (!state)
        return;
    for (unsigned i = 0; i < FETCH_LIMIT; ++i) {
        struct slot *slot = &state->slots[i];
        if (!slot->job)
            continue;
        // A retiring document never runs callbacks again. Settle the
        // promises and detach the jobs before destroying its runtime.
        abort_slot(state->ctx, slot);
    }
    free(state->document);
    free(state->ca_file);
    free(state);
}

static JSValue parse_json(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    if (!argc)
        return JS_ThrowTypeError(ctx, "Missing JSON body");
    size_t size;
    const char *text = JS_ToCStringLen(ctx, &size, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    JSValue result = JS_ParseJSON(ctx, text, size, "<response>");
    JS_FreeCString(ctx, text);
    return result;
}

struct script_fetch *script_fetch_open(JSContext *ctx, const char *document, const char *ca_file)
{
    if (!document || strlen(document) >= sizeof(((struct request *)0)->document) ||
        (strncmp(document, "http://", 7) && strncmp(document, "https://", 8)))
        return NULL;
    struct script_fetch *state = calloc(1, sizeof(*state));
    if (!state)
        return NULL;
    state->ctx = ctx;
    state->document = strdup(document);
    state->ca_file = ca_file ? strdup(ca_file) : NULL;
    if (!state->document || (ca_file && !state->ca_file))
        goto fail;
    JSRuntime *rt = JS_GetRuntime(ctx);
    JSClassID class_id = 0;
    JS_NewClassID(rt, &class_id);
    const JSClassDef definition = {.class_name = "NativeFetch"};
    if (JS_NewClass(rt, class_id, &definition) < 0)
        goto fail;
    JSValue holder = JS_NewObjectClass(ctx, class_id);
    if (JS_IsException(holder))
        goto fail;
    JS_SetOpaque(holder, state);
    JSValue start = JS_NewCFunctionData(ctx, start_request, 3, (int)class_id, 1, &holder);
    JSValue global = JS_GetGlobalObject(ctx);
    const int parser = JS_SetPropertyStr(ctx, global, "__fetchParseJSON",
                                         JS_NewCFunction(ctx, parse_json, "__fetchParseJSON", 1));
    int installed = -1;
    if (parser >= 0)
        installed = JS_SetPropertyStr(ctx, global, "__startFetch", start);
    else
        JS_FreeValue(ctx, start);
    if (installed < 0)
        JS_SetOpaque(holder, NULL);
    JS_FreeValue(ctx, global);
    JS_FreeValue(ctx, holder);
    if (installed < 0)
        goto fail;
    return state;

fail:
    script_fetch_close(state);
    return NULL;
}
