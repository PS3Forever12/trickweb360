// SPDX-License-Identifier: GPL-2.0-only
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <curl/curl.h>
#include "transport.h"
#include "utils/errors.h"
#include "utils/nsurl.h"
#include "content/fetch.h"
#include "content/fetchers.h"
#include "http_bridge.h"
#include "cache_log.h"

#ifdef L1_XENON
#include "xsdk/log.h"
#define http_log xsdk_log_write
#else
#define http_log(...) do { printf(__VA_ARGS__); puts(""); } while (0)
#endif

enum { WORKERS = 3, MAX_HEADER_COUNT = 64, MAX_HEADER_BYTES = 16384 };
struct job {
    struct job *next;
    struct fetch *parent;
    char *url, *post, *location;
    char *headers[MAX_HEADER_COUNT + 1];
    struct page page;
    atomic_bool cancelled, done;
    atomic_size_t received;
    size_t last_progress;
    uint64_t elapsed;
    bool started, abandoned, only_2xx, unsupported;
    bool can_retry;
    int result;
    char error[256];
};

static struct {
    pthread_mutex_t mutex;
    pthread_cond_t available;
    pthread_t workers[WORKERS];
    unsigned count;
    bool stopping;
    struct job *pending, *tail;
    const char *ca_file;
} service = { .mutex = PTHREAD_MUTEX_INITIALIZER, .available = PTHREAD_COND_INITIALIZER };

/* Only the NetSurf thread reads or changes the pending navigation URL. */
static struct nsurl *main_document;

void netsurf_http_main_document(struct nsurl *url)
{
    if (url)
        nsurl_ref(url);
    if (main_document)
        nsurl_unref(main_document);
    main_document = url;
}

static uint64_t now_ms(void)
{
    struct timespec time = {0};
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (uint64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

static void *worker(void *opaque)
{
    (void)opaque;
#ifdef L1_XENON
    http_log("L4 worker: entered");
    bool first = true;
#endif
    for (;;) {
        pthread_mutex_lock(&service.mutex);
        while (!service.pending && !service.stopping)
            pthread_cond_wait(&service.available, &service.mutex);
        struct job *job = service.pending;
        if (!job) {
            pthread_mutex_unlock(&service.mutex);
            break;
        }
        service.pending = job->next;
        if (!service.pending)
            service.tail = NULL;
        pthread_mutex_unlock(&service.mutex);

        const uint64_t start = now_ms();
        if (job->unsupported) {
            job->result = CURLE_UNSUPPORTED_PROTOCOL;
            snprintf(job->error, sizeof(job->error), "multipart or TLS downgrade unsupported");
        } else if (atomic_load_explicit(&job->cancelled, memory_order_relaxed)) {
            job->result = CURLE_ABORTED_BY_CALLBACK;
        } else {
#ifdef L1_XENON
            if (first)
                http_log("L4 worker: entering transport_fetch_http");
#endif
            for (;;) {
                job->result = transport_fetch_http(job->url, service.ca_file, NULL, job->post,
                    (const char *const *)job->headers, &job->cancelled, &job->received,
                    &job->page, &job->location, job->error, sizeof(job->error));
                if (job->result != CURLE_OPERATION_TIMEDOUT || !job->can_retry ||
                    atomic_load_explicit(&job->cancelled, memory_order_relaxed))
                    break;
                job->can_retry = false;
                http_log("L4 transport: main document timeout, retry=1 timeout_ms=%d",
                         TRANSPORT_HTTP_TIMEOUT_MS);
                job->error[0] = '\0';
                atomic_store_explicit(&job->received, 0, memory_order_relaxed);
            }
#ifdef L1_XENON
            if (first) {
                http_log("L4 worker: transport returned code=%d status=%ld", job->result, job->page.status);
                first = false;
            }
#endif
        }
        job->elapsed = now_ms() - start;
        atomic_store_explicit(&job->done, true, memory_order_release);
    }
    return NULL;
}

static void release_job(void *opaque)
{
    struct job *job = opaque;
    free_page(&job->page);
    for (size_t i = 0; job->headers[i]; ++i)
        free(job->headers[i]);
    free(job->url);
    free(job->post);
    free(job->location);
    free(job);
}

static bool initialise(lwc_string *scheme) { (void)scheme; return true; }
static void finalise(lwc_string *scheme) { (void)scheme; }

static bool acceptable(const struct nsurl *url)
{
    const char *value = nsurl_access(url);
    return !strncasecmp(value, "http://", 7) || !strncasecmp(value, "https://", 8);
}

static void *setup(struct fetch *parent, struct nsurl *url, bool only_2xx, bool downgrade_tls,
                   const char *post, const struct fetch_multipart_data *multipart,
                   const char **headers)
{
    struct job *job = calloc(1, sizeof(*job));
    if (!job)
        return NULL;
    atomic_init(&job->cancelled, false);
    atomic_init(&job->done, false);
    atomic_init(&job->received, 0);
    job->parent = parent;
    job->only_2xx = only_2xx;
    job->unsupported = downgrade_tls || multipart != NULL;
    job->url = strdup(nsurl_access(url));
    if (!job->url || (post && !(job->post = strdup(post))))
        goto fail;
    size_t total = 0;
    for (size_t i = 0; headers && headers[i]; ++i) {
        const size_t size = strcspn(headers[i], "\r\n");
        if (i == MAX_HEADER_COUNT || size + 1 > MAX_HEADER_BYTES - total ||
            headers[i][size + strspn(headers[i] + size, "\r\n")])
            goto fail;
        job->headers[i] = strndup(headers[i], size);
        if (!job->headers[i])
            goto fail;
        total += size + 1;
    }
    if (!post && main_document && nsurl_compare(url, main_document, NSURL_COMPLETE)) {
        job->can_retry = true;
        netsurf_http_main_document(NULL);
    }
    return job;

fail:
    release_job(job);
    return NULL;
}

/* The worker queue has independent linkage from the main-thread active list. */
struct active_job { struct active_job *next; struct job *job; };
static struct active_job *active;

unsigned netsurf_http_pending(void)
{
    unsigned count = 0;
    for (struct active_job *entry = active; entry; entry = entry->next)
        ++count;
    return count;
}


static bool start(void *opaque)
{
    struct job *job = opaque;
    if (service.stopping)
        return false;
    struct active_job *entry = malloc(sizeof(*entry));
    if (!entry)
        return false;
    *entry = (struct active_job){ active, job };
    active = entry;
    job->started = true;
    pthread_mutex_lock(&service.mutex);
    if (service.tail)
        service.tail->next = job;
    else
        service.pending = job;
    service.tail = job;
    pthread_cond_signal(&service.available);
    pthread_mutex_unlock(&service.mutex);
    return true;
}

static void abort_job(void *opaque)
{
    struct job *job = opaque;
    job->abandoned = true;
    atomic_store_explicit(&job->cancelled, true, memory_order_relaxed);
    if (!job->started) {
        fetch_remove_from_queues(job->parent);
        fetch_free(job->parent);
    }
}

static void send_header(struct job *job, const char *bytes, size_t length)
{
    const fetch_msg msg = { .type = FETCH_HEADER,
        .data.header_or_data = { (const uint8_t *)bytes, length } };
    fetch_send_callback(&msg, job->parent);
}

static void deliver(struct job *job)
{
    fetch_msg msg;
    int has_query;
    char query[9];
    netsurf_query_log(job->url, &has_query, query);
    if (job->result != CURLE_OK) {
        http_log("netsurf: fetch error url=%.*s reason=%s has_query=%d q=%s",
                 (int)strcspn(job->url, "?#"), job->url, job->error, has_query, query);
        msg = (fetch_msg){ .type = job->result == CURLE_OPERATION_TIMEDOUT ? FETCH_TIMEDOUT : FETCH_ERROR,
                           .data.error = job->error };
        fetch_send_callback(&msg, job->parent);
        return;
    }

    const long status = job->page.status;
    http_log("netsurf: fetch url=%.*s status=%ld bytes=%zu ms=%llu has_query=%d q=%s",
             (int)strcspn(job->url, "?#"), job->url, status, job->page.size,
             (unsigned long long)job->elapsed, has_query, query);
#ifdef L1_XENON
    if (status == 304)
        http_log("L4 revalidate: begin headers");
#endif
    fetch_set_http_code(job->parent, status);
    char status_line[32];
    snprintf(status_line, sizeof(status_line), "HTTP/%s %ld",
             job->page.http_version == CURL_HTTP_VERSION_2_0 ? "2" : "1.1", status);
    send_header(job, status_line, strlen(status_line));
    bool has_etag = false, has_cache_control = false, has_last_modified = false;
    bool conditional = false;
    for (size_t i = 0; job->headers[i]; ++i) {
        conditional |= strncasecmp(job->headers[i], "If-None-Match:", 14) == 0 ||
                       strncasecmp(job->headers[i], "If-Modified-Since:", 18) == 0;
    }
    for (const char *line = job->page.response_headers;
         *line && !atomic_load_explicit(&job->cancelled, memory_order_relaxed);) {
        const size_t length = strcspn(line, "\n");
        has_etag |= strncasecmp(line, "ETag:", 5) == 0;
        has_cache_control |= strncasecmp(line, "Cache-Control:", 14) == 0;
        has_last_modified |= strncasecmp(line, "Last-Modified:", 14) == 0;
        send_header(job, line, length);
        line += length + (line[length] == '\n');
    }
    if (atomic_load_explicit(&job->cancelled, memory_order_relaxed))
        return;

    http_log("llcache: http url=%.*s status=%ld conditional=%d cache_control=%d etag=%d last_modified=%d has_query=%d q=%s",
             (int)strcspn(job->url, "?#"), job->url, status, conditional,
             has_cache_control, has_etag, has_last_modified, has_query, query);

    if (job->location && status >= 300 && status < 400 && status != 304) {
        if (job->can_retry) {
            struct nsurl *destination = NULL;
            if (nsurl_create(job->location, &destination) == NSERROR_OK) {
                netsurf_http_main_document(destination);
                nsurl_unref(destination);
            }
        }
        msg = (fetch_msg){ .type = FETCH_REDIRECT, .data.redirect = job->location };
    } else if (status == 304) {
        msg = (fetch_msg){ .type = FETCH_NOTMODIFIED };
    } else if (job->only_2xx && (status < 200 || status >= 300)) {
        msg = (fetch_msg){ .type = FETCH_ERROR, .data.error = status_line };
    } else {
        if (job->page.size) {
            msg = (fetch_msg){ .type = FETCH_DATA,
                .data.header_or_data = { (const uint8_t *)job->page.body, job->page.size } };
            fetch_send_callback(&msg, job->parent);
        }
        if (atomic_load_explicit(&job->cancelled, memory_order_relaxed))
            return;
        msg = (fetch_msg){ .type = FETCH_FINISHED };
    }
#ifdef L1_XENON
    if (msg.type == FETCH_NOTMODIFIED)
        http_log("L4 revalidate: enter llcache callback");
#endif
    fetch_send_callback(&msg, job->parent);
#ifdef L1_XENON
    if (msg.type == FETCH_NOTMODIFIED)
        http_log("L4 revalidate: llcache callback returned");
#endif
}

static void poll(lwc_string *scheme)
{
    (void)scheme;
    for (struct active_job **link = &active; *link;) {
        struct active_job *entry = *link;
        struct job *job = entry->job;
        if (atomic_load_explicit(&job->done, memory_order_acquire)) {
            *link = entry->next;
            free(entry);
            if (!job->abandoned) {
                if (service.stopping) {
                    const fetch_msg cancelled = { .type = FETCH_ERROR, .data.error = "Transport stopped" };
                    fetch_send_callback(&cancelled, job->parent);
                } else {
                    deliver(job);
                }
            }
            fetch_remove_from_queues(job->parent);
#ifdef L1_XENON
            const bool revalidated = job->page.status == 304;
#endif
            fetch_free(job->parent);
#ifdef L1_XENON
            if (revalidated)
                http_log("L4 revalidate: fetch released");
#endif
            /* A redirect callback may add a new fetch at the head. */
            link = &active;
        } else {
            const size_t bytes = atomic_load_explicit(&job->received, memory_order_relaxed);
            if (bytes != job->last_progress &&
                !atomic_load_explicit(&job->cancelled, memory_order_relaxed)) {
                job->last_progress = bytes;
                char progress[64];
                snprintf(progress, sizeof(progress), "%zu bytes", bytes);
                const fetch_msg msg = { .type = FETCH_PROGRESS, .data.progress = progress };
                fetch_send_callback(&msg, job->parent);
            }
            link = &entry->next;
        }
    }
}

nserror netsurf_http_open(const char *ca_file)
{
    static const struct fetcher_operation_table ops = {
        .initialise = initialise, .acceptable = acceptable, .setup = setup,
        .start = start, .abort = abort_job, .free = release_job, .poll = poll,
        .finalise = finalise,
    };
    http_log("L4 transport: init connect_timeout_ms=%d timeout_ms=%d",
             TRANSPORT_HTTP_TIMEOUT_MS, TRANSPORT_HTTP_TIMEOUT_MS);
    if (transport_start() != 0)
        return NSERROR_INIT_FAILED;
    service.ca_file = ca_file;
    service.stopping = false;
    pthread_attr_t attributes;
    int status = pthread_attr_init(&attributes);
    if (status != 0) {
        netsurf_http_close();
        return NSERROR_INIT_FAILED;
    }
    /* Use the same stack budget as the existing native browser network worker. */
    status = pthread_attr_setstacksize(&attributes, 4 * 1024 * 1024);
    for (unsigned i = 0; status == 0 && i < WORKERS; ++i) {
        http_log("L4 transport: creating worker %u", i + 1);
        status = pthread_create(&service.workers[i], &attributes, worker, NULL);
        if (status == 0)
            ++service.count;
    }
    pthread_attr_destroy(&attributes);
    if (status != 0) {
        http_log("L4 transport: pthread setup failed (%d)", status);
        netsurf_http_close();
        return NSERROR_INIT_FAILED;
    }
    static const char *const names[] = { "http", "https" };
    for (unsigned i = 0; i < sizeof(names) / sizeof(*names); ++i) {
        lwc_string *scheme = NULL;
        if (lwc_intern_string(names[i], strlen(names[i]), &scheme) != lwc_error_ok) {
            netsurf_http_close();
            return NSERROR_NOMEM;
        }
        const nserror error = fetcher_add(scheme, &ops);
        if (error != NSERROR_OK) {
            lwc_string_unref(scheme);
            netsurf_http_close();
            return error;
        }
    }
    return NSERROR_OK;
}

void netsurf_http_close(void)
{
    netsurf_http_main_document(NULL);
    for (struct active_job *entry = active; entry; entry = entry->next)
        atomic_store_explicit(&entry->job->cancelled, true, memory_order_relaxed);
    pthread_mutex_lock(&service.mutex);
    service.stopping = true;
    pthread_cond_broadcast(&service.available);
    pthread_mutex_unlock(&service.mutex);
    while (service.count)
        pthread_join(service.workers[--service.count], NULL);
    poll(NULL);
    transport_stop();
}
