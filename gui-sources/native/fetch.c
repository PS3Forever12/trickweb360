/* Test99-fetch, патч 1/5 — базовый fetch().
 *
 * Устройство:
 *   js_fetch()          создаёт Promise, ставит заявку в очередь, будит worker;
 *   fetch_worker()      один поток: transport_fetch_http(), результат в слот;
 *   fetch_poll()        main loop: готовые слоты -> Response -> resolve(), потом
 *                       JS_ExecutePendingJob(), иначе await не проснётся;
 *   Response.text()     строка из C-буфера;
 *   Response.json()     JS_ParseJSON.
 *
 * Ограничения патча 1 (осознанные):
 *   - тело ответа: 4 МБ (Xenon/512 МБ: 8 МБ + копия в JS = риск OOM);
 *   - text()/json() возвращают значение сразу, а не Promise (await работает);
 *   - заголовки запроса — до 6 штук, тело — только строка;
 *   - same-origin не проверяется (патч 5), credentials не отправляются (патч 5);
 *   - хранится 4 последних тела Response: старые освобождаются по кругу.
 */

#include "fetch.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "transport.h"
#include <xsdk/log.h>

enum {
    FETCH_JOBS = 32,
    FETCH_RESPS = 4,
    FETCH_BODY_LIMIT = 4 * 1024 * 1024,
    FETCH_URL_MAX = 1024,
    FETCH_METHOD_MAX = 8,
    FETCH_HEADERS = 6,
    FETCH_HEADER_MAX = 200,
    FETCH_STATUS_OK = 0
};

enum job_state { JOB_FREE = 0, JOB_PENDING, JOB_RUNNING, JOB_DONE, JOB_FAILED, JOB_CANCELLED };

struct fetch_job {
    int state;
    char url[FETCH_URL_MAX];
    char method[FETCH_METHOD_MAX];
    char headers[FETCH_HEADERS][FETCH_HEADER_MAX];
    unsigned header_count;
    char *body;
    size_t body_size;
    JSValue resolve;
    JSValue reject;
    long status;
    char *result;
    size_t result_size;
    char effective[512];
    char error[160];
};

struct fetch_resp {
    int used;
    char *body;
    size_t size;
    long status;
    char url[512];
};

static struct fetch_job jobs[FETCH_JOBS];
static struct fetch_resp resps[FETCH_RESPS];
static unsigned resp_next;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static pthread_t worker;
static bool worker_started;
static bool shutdown_worker;

static JSContext *g_ctx;
static JSRuntime *g_rt;
static atomic_int js_busy;
static atomic_int pending_now;

/* ------------------------------------------------------------------ */
/* worker                                                            */
/* ------------------------------------------------------------------ */

static void *fetch_worker(void *arg)
{
    (void)arg;
    for (;;) {
        int index = -1;
        pthread_mutex_lock(&lock);
        for (;;) {
            if (shutdown_worker) {
                pthread_mutex_unlock(&lock);
                return NULL;
            }
            for (int i = 0; i < FETCH_JOBS; ++i) {
                if (jobs[i].state == JOB_PENDING) {
                    jobs[i].state = JOB_RUNNING;
                    index = i;
                    break;
                }
            }
            if (index >= 0)
                break;
            pthread_cond_wait(&wake, &lock);
        }
        char url[FETCH_URL_MAX];
        memcpy(url, jobs[index].url, sizeof(url));
        char method[FETCH_METHOD_MAX];
        memcpy(method, jobs[index].method, sizeof(method));
        const char *headers[FETCH_HEADERS];
        unsigned header_count = jobs[index].header_count;
        for (unsigned i = 0; i < header_count; ++i)
            headers[i] = jobs[index].headers[i];
        char *request_body = jobs[index].body;
        size_t request_size = jobs[index].body_size;
        jobs[index].body = NULL;
        jobs[index].body_size = 0;
        pthread_mutex_unlock(&lock);

        struct page page;
        char error[160] = {0};
        int failed = transport_fetch_http(url, method, headers, header_count,
                                          request_body, request_size, &page,
                                          error, sizeof(error));
        xsdk_log_write("js: http %s -> %ld bytes=%zu err=%s", method, page.status, page.size,
                       failed ? error : "-");
        free(request_body);

        pthread_mutex_lock(&lock);
        jobs[index].status = page.status;
        jobs[index].result = page.body;
        jobs[index].result_size = page.size;
        snprintf(jobs[index].effective, sizeof(jobs[index].effective), "%s",
                 page.effective_url[0] ? page.effective_url : url);
        snprintf(jobs[index].error, sizeof(jobs[index].error), "%s", failed ? error : "");
        if (jobs[index].state == JOB_RUNNING)
            jobs[index].state = failed ? JOB_FAILED : JOB_DONE;
        int pending = 0;
        for (int i = 0; i < FETCH_JOBS; ++i)
            if (jobs[i].state == JOB_PENDING || jobs[i].state == JOB_RUNNING)
                ++pending;
        atomic_store(&pending_now, (unsigned)pending);
        pthread_cond_broadcast(&wake);
        pthread_mutex_unlock(&lock);
    }
}

static bool ensure_worker(void)
{
    pthread_mutex_lock(&lock);
    bool ok = true;
    if (!worker_started) {
        shutdown_worker = false;
        if (pthread_create(&worker, NULL, fetch_worker, NULL) == 0)
            worker_started = true;
        else
            ok = false;
    }
    pthread_mutex_unlock(&lock);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Response                                                           */
/* ------------------------------------------------------------------ */

static int resp_store(char *body, size_t size, long status, const char *url)
{
    unsigned index = resp_next++ % FETCH_RESPS;
    struct fetch_resp *slot = &resps[index];
    free(slot->body);
    slot->used = 1;
    slot->body = body;
    slot->size = size;
    slot->status = status;
    snprintf(slot->url, sizeof(slot->url), "%s", url ? url : "");
    return (int)index;
}

static JSValue resp_slot(JSContext *ctx, JSValueConst this_val)
{
    JSValue id = JS_GetPropertyStr(ctx, this_val, "__rw");
    int32_t index = -1;
    int rc = JS_ToInt32(ctx, &index, id);
    JS_FreeValue(ctx, id);
    if (rc < 0)
        return JS_EXCEPTION;
    if (index < 0 || index >= FETCH_RESPS || !resps[index].used)
        return JS_ThrowTypeError(ctx, "Response body is no longer available");
    return JS_UNDEFINED;
}

static JSValue js_resp_text(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc;
    (void)argv;
    if (JS_IsException(resp_slot(ctx, this_val)))
        return JS_EXCEPTION;
    JSValue id = JS_GetPropertyStr(ctx, this_val, "__rw");
    int32_t index = -1;
    JS_ToInt32(ctx, &index, id);
    JS_FreeValue(ctx, id);
    if (index < 0 || index >= FETCH_RESPS || !resps[index].used)
        return JS_ThrowTypeError(ctx, "Response body is no longer available");
    struct fetch_resp *slot = &resps[index];
    return JS_NewStringLen(ctx, slot->body ? slot->body : "", slot->body ? slot->size : 0);
}

static JSValue js_resp_json(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc;
    (void)argv;
    if (JS_IsException(resp_slot(ctx, this_val)))
        return JS_EXCEPTION;
    JSValue id = JS_GetPropertyStr(ctx, this_val, "__rw");
    int32_t index = -1;
    JS_ToInt32(ctx, &index, id);
    JS_FreeValue(ctx, id);
    if (index < 0 || index >= FETCH_RESPS || !resps[index].used)
        return JS_ThrowTypeError(ctx, "Response body is no longer available");
    struct fetch_resp *slot = &resps[index];
    if (!slot->body || !slot->size)
        return JS_ThrowSyntaxError(ctx, "Response body is empty");
    return JS_ParseJSON(ctx, slot->body, slot->size, "<fetch>");
}

static JSValue make_response(JSContext *ctx, const char *body, size_t size, long status, const char *url)
{
    int index = resp_store(body, size, status, url);
    JSValue response = JS_NewObject(ctx);
    if (JS_IsException(response))
        return response;
    JS_SetPropertyStr(ctx, response, "status", JS_NewInt32(ctx, (int32_t)status));
    JS_SetPropertyStr(ctx, response, "ok", JS_NewBool(ctx, status >= 200 && status < 300));
    JS_SetPropertyStr(ctx, response, "url", JS_NewString(ctx, url ? url : ""));
    JS_SetPropertyStr(ctx, response, "redirected", JS_NewBool(ctx, 0));
    JS_SetPropertyStr(ctx, response, "statusText", JS_NewString(ctx, ""));
    JS_SetPropertyStr(ctx, response, "headers", JS_NewObject(ctx));
    JS_SetPropertyStr(ctx, response, "__rw", JS_NewInt32(ctx, index));
    JS_SetPropertyStr(ctx, response, "text",
                      JS_NewCFunction(ctx, js_resp_text, "text", 0));
    JS_SetPropertyStr(ctx, response, "json",
                      JS_NewCFunction(ctx, js_resp_json, "json", 0));
    return response;
}

/* ------------------------------------------------------------------ */
/* fetch()                                                            */
/* ------------------------------------------------------------------ */

static JSValue make_error(JSContext *ctx, const char *name, const char *message)
{
    JSValue error = JS_NewError(ctx);
    if (JS_IsException(error))
        return error;
    JS_SetPropertyStr(ctx, error, "name", JS_NewString(ctx, name ? name : "Error"));
    JS_SetPropertyStr(ctx, error, "message", JS_NewString(ctx, message ? message : "fetch failed"));
    return error;
}

static void settle(JSContext *ctx, JSValue func, JSValue value)
{
    JSValue result = JS_Call(ctx, func, JS_UNDEFINED, 1, &value);
    if (JS_IsException(result))
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, value);
}

static void reject_fetch(JSContext *ctx, JSValue reject, const char *name, const char *message)
{
    JSValue error = make_error(ctx, name, message);
    if (JS_IsException(error)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeValue(ctx, reject);
        return;
    }
    settle(ctx, reject, error);
}

static void reject_pair(JSContext *ctx, JSValue *resolving, const char *name, const char *message)
{
    /* fetch() не будет резолвиться: освобождаем resolve, чтобы не течь на каждый отказ */
    JS_FreeValue(ctx, resolving[0]);
    resolving[0] = JS_UNDEFINED;
    reject_pair(ctx, resolving, name, message);
}

static int job_alloc(void)
{
    for (int i = 0; i < FETCH_JOBS; ++i)
        if (jobs[i].state == JOB_FREE)
            return i;
    return -1;
}

static JSValue js_fetch(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(ctx, resolving);
    if (JS_IsException(promise))
        return promise;

    if (argc < 1) {
        reject_pair(ctx, resolving, "TypeError", "fetch: URL is required");
        return promise;
    }
    size_t url_length = 0;
    const char *url_text = JS_ToCStringLen(ctx, &url_length, argv[0]);
    if (!url_text) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        reject_pair(ctx, resolving, "TypeError", "fetch: URL must be a string");
        return promise;
    }
    if (url_length == 0 || url_length >= FETCH_URL_MAX) {
        JS_FreeCString(ctx, url_text);
        reject_pair(ctx, resolving, "TypeError", "fetch: URL is too long");
        return promise;
    }

    int index = job_alloc();
    if (index < 0) {
        JS_FreeCString(ctx, url_text);
        reject_pair(ctx, resolving, "TypeError", "fetch: too many pending requests");
        return promise;
    }

    struct fetch_job *job = &jobs[index];
    memset(job, 0, sizeof(*job));
    memcpy(job->url, url_text, url_length + 1);
    JS_FreeCString(ctx, url_text);
    strcpy(job->method, "GET");
    xsdk_log_write("js: fetch %s", job->url);

    const char *failure = NULL;
    if (argc > 1 && JS_IsObject(argv[1])) {
        JSValue method = JS_GetPropertyStr(ctx, argv[1], "method");
        if (JS_IsString(method)) {
            size_t length = 0;
            const char *text = JS_ToCStringLen(ctx, &length, method);
            if (text) {
                if (length > 0 && length < FETCH_METHOD_MAX) {
                    for (size_t i = 0; i < length; ++i)
                        job->method[i] = (char)(text[i] >= 'a' && text[i] <= 'z' ? text[i] - 32 : text[i]);
                    job->method[length] = 0;
                } else {
                    failure = "fetch: unsupported method";
                }
                JS_FreeCString(ctx, text);
            }
        }
        JS_FreeValue(ctx, method);

        JSValue body = JS_GetPropertyStr(ctx, argv[1], "body");
        if (!failure && JS_IsString(body)) {
            size_t length = 0;
            const char *text = JS_ToCStringLen(ctx, &length, body);
            if (!text) {
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else if (length > FETCH_BODY_LIMIT) {
                failure = "fetch: request body exceeds 4 MiB";
            } else if (length) {
                job->body = malloc(length);
                if (!job->body) {
                    failure = "fetch: out of memory";
                } else {
                    memcpy(job->body, text, length);
                    job->body_size = length;
                }
            }
            if (text)
                JS_FreeCString(ctx, text);
        } else if (!failure && !JS_IsUndefined(body) && !JS_IsNull(body)) {
            failure = "fetch: request body must be a string";
        }
        JS_FreeValue(ctx, body);

        if (!failure) {
            JSValue headers = JS_GetPropertyStr(ctx, argv[1], "headers");
            if (JS_IsObject(headers)) {
                JSPropertyEnum *table = NULL;
                uint32_t count = 0;
                if (JS_GetOwnPropertyNames(ctx, &table, &count, headers,
                                           JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
                    for (uint32_t i = 0; i < count && job->header_count < FETCH_HEADERS; ++i) {
                        const char *name = JS_AtomToCString(ctx, table[i].atom);
                        JSValue value = JS_GetProperty(ctx, headers, table[i].atom);
                        const char *text = JS_IsUndefined(value) ? NULL : JS_ToCString(ctx, value);
                        if (name && text) {
                            snprintf(job->headers[job->header_count], FETCH_HEADER_MAX,
                                     "%s: %s", name, text);
                            ++job->header_count;
                        }
                        if (text)
                            JS_FreeCString(ctx, text);
                        if (name)
                            JS_FreeCString(ctx, name);
                        JS_FreeValue(ctx, value);
                    }
                    JS_FreePropertyEnum(ctx, table, count);
                }
            }
            JS_FreeValue(ctx, headers);
        }
    }

    if (failure) {
        free(job->body);
        job->body = NULL;
        memset(job, 0, sizeof(*job));
        reject_pair(ctx, resolving, "TypeError", failure);
        return promise;
    }

    if (!ensure_worker()) {
        free(job->body);
        memset(job, 0, sizeof(*job));
        reject_pair(ctx, resolving, "TypeError", "fetch: could not start worker");
        return promise;
    }

    pthread_mutex_lock(&lock);
    job->resolve = resolving[0];
    job->reject = resolving[1];
    job->state = JOB_PENDING;
    unsigned pending = 0;
    for (int i = 0; i < FETCH_JOBS; ++i)
        if (jobs[i].state == JOB_PENDING || jobs[i].state == JOB_RUNNING)
            ++pending;
    atomic_store(&pending_now, pending);
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
    return promise;
}

/* ------------------------------------------------------------------ */
/* public                                                             */
/* ------------------------------------------------------------------ */

void fetch_init(void)
{
    memset(jobs, 0, sizeof(jobs));
    memset(resps, 0, sizeof(resps));
    resp_next = 0;
    pending_now = 0;
    js_busy = 0;
}

bool fetch_register(JSContext *ctx, JSRuntime *rt)
{
    if (!ctx || !rt)
        return false;
    g_ctx = ctx;
    g_rt = rt;
    xsdk_log_write("js: fetch registered");
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "fetch",
                      JS_NewCFunction(ctx, js_fetch, "fetch", 2));
    JS_FreeValue(ctx, global);
    return true;
}

void fetch_unregister(void)
{
    fetch_cancel_all("page closed");
    g_ctx = NULL;
    g_rt = NULL;
}

void fetch_note_js_busy(int busy)
{
    atomic_store(&js_busy, busy ? 1 : 0);
}

unsigned fetch_pending_count(void)
{
    return (unsigned)atomic_load(&pending_now);
}

bool fetch_is_busy(void)
{
    unsigned pending = (unsigned)atomic_load(&pending_now);
    return pending > 0;
}

void fetch_cancel_all(const char *reason)
{
    (void)reason;
    JSContext *ctx = g_ctx;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < FETCH_JOBS; ++i) {
        if (jobs[i].state == JOB_PENDING) {
            /* заявку ещё не взял worker: освобождаем здесь */
            jobs[i].state = JOB_FREE;
            free(jobs[i].body);
            jobs[i].body = NULL;
            if (ctx) {
                if (!JS_IsUndefined(jobs[i].resolve))
                    settle(ctx, jobs[i].reject, make_error(ctx, "AbortError", "fetch aborted by navigation"));
                JS_FreeValue(ctx, jobs[i].resolve);
                JS_FreeValue(ctx, jobs[i].reject);
                jobs[i].resolve = JS_UNDEFINED;
                jobs[i].reject = JS_UNDEFINED;
            }
        } else if (jobs[i].state == JOB_RUNNING) {
            jobs[i].state = JOB_CANCELLED;
        }
    }
    atomic_store(&pending_now, 0u);
    pthread_mutex_unlock(&lock);
}

static void pump_jobs(JSRuntime *rt)
{
    if (!rt)
        return;
    for (unsigned i = 0; i < 32; ++i) {
        JSContext *job_ctx = NULL;
        int result = JS_ExecutePendingJob(rt, &job_ctx);
        if (result < 0 && job_ctx)
            JS_FreeValue(job_ctx, JS_GetException(job_ctx));
        if (result <= 0)
            break;
    }
}

void fetch_poll(void)
{
    JSContext *ctx = g_ctx;
    JSRuntime *rt = g_rt;
    if (!ctx || !rt || atomic_load(&js_busy))
        return;
    JS_UpdateStackTop(rt);

    for (;;) {
        int index = -1;
        pthread_mutex_lock(&lock);
        for (int i = 0; i < FETCH_JOBS; ++i) {
            if (jobs[i].state == JOB_DONE || jobs[i].state == JOB_FAILED ||
                jobs[i].state == JOB_CANCELLED) {
                index = i;
                break;
            }
        }
        if (index < 0) {
            pthread_mutex_unlock(&lock);
            break;
        }
        struct fetch_job *job = &jobs[index];
        int state = job->state;
        xsdk_log_write("js: poll state=%d status=%ld bytes=%zu", state, job->status, job->result_size);
        JSValue resolve = job->resolve;
        JSValue reject = job->reject;
        char *body = job->result;
        size_t size = job->result_size;
        long status = job->status;
        char url[512];
        snprintf(url, sizeof(url), "%s", job->effective);
        char error[160];
        snprintf(error, sizeof(error), "%s", job->error);
        job->state = JOB_FREE;
        job->resolve = JS_UNDEFINED;
        job->reject = JS_UNDEFINED;
        job->result = NULL;
        job->result_size = 0;
        pthread_mutex_unlock(&lock);

        if (JS_IsUndefined(resolve)) {
            free(body);
            JS_FreeValue(ctx, resolve);
            JS_FreeValue(ctx, reject);
            continue;
        }
        if (state == JOB_DONE) {
            /* владение телом переходит в слот Response (даже если объект не создался) */
            JSValue response = make_response(ctx, body, size, status, url);
            if (JS_IsException(response)) {
                JS_FreeValue(ctx, JS_GetException(ctx));
                reject_fetch(ctx, reject, "Error", "fetch: could not build Response");
            } else {
                settle(ctx, resolve, response);
            }
        } else if (state == JOB_CANCELLED) {
            free(body);
            reject_fetch(ctx, reject, "AbortError", "fetch aborted");
        } else {
            free(body);
            reject_fetch(ctx, reject, "TypeError",
                         error[0] ? error : "fetch: network error");
        }
        JS_FreeValue(ctx, resolve);
        JS_FreeValue(ctx, reject);
    }

    pump_jobs(rt);
}

void fetch_shutdown(void)
{
    pthread_mutex_lock(&lock);
    shutdown_worker = true;
    pthread_cond_broadcast(&wake);
    bool join = worker_started;
    pthread_mutex_unlock(&lock);
    if (join)
        pthread_join(worker, NULL);
    worker_started = false;
    fetch_unregister();
}
