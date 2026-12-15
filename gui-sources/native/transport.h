/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef IE360_TRANSPORT_H
#define IE360_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdatomic.h>
#include <stdio.h>

struct page {
    long status;
    long http_version;
    size_t size;
    char *body;
    FILE *video_file;
    char video_path[64];
    char media_type[64];
    char effective_url[512];
    char content_encoding[32];
    char *response_headers;
};

int transport_start(void);
void transport_stop(void);
/* A JavaScript caller must supply its document URL as script_origin.
 * Web form navigation supplies NULL and uses one of the POST encodings. */
enum web_request_method {
    WEB_REQUEST_GET,
    WEB_REQUEST_POST_URLENCODED,
    WEB_REQUEST_POST_MULTIPART
};

struct web_form_field {
    const char *name;
    const char *value;
    size_t size;
};

enum web_request_credentials { WEB_CREDENTIALS_SAME_ORIGIN, WEB_CREDENTIALS_OMIT, WEB_CREDENTIALS_INCLUDE };

struct web_request {
    enum web_request_method method;
    enum web_request_credentials credentials;
    const char *script_origin;
    const atomic_bool *cancel;
    const char *headers; /* LF-separated validated field lines */
    const char *body;
    size_t body_size;
    const struct web_form_field *fields;
    size_t field_count;
};

int transport_web_request(const char *url, const char *ca_file,
                          const struct web_request *request, struct page *page,
                          char *error, size_t error_size);
/* One HTTP transaction for NetSurf. Call from a worker. llcache owns
 * redirects, validation and response caching. The caller owns location. */
#define TRANSPORT_HTTP_TIMEOUT_MS 20000
int transport_fetch_http(const char *url, const char *ca_file, const char *referer,
    const char *post, const char *const *headers, const atomic_bool *cancel,
    atomic_size_t *downloaded, struct page *page, char **location,
    char *error, size_t error_size);
int fetch_page(const char *url, const char *ca_file, struct page *page, char *error, size_t error_size);
int fetch_browser_page(char *url, size_t url_capacity, bool try_www, const char *ca_file,
                       struct page *page, char *error, size_t error_size, atomic_size_t *downloaded);
int fetch_ca_bundle(const char *bootstrap_ca, struct page *page, char *error, size_t error_size);
int normalize_page_url(const char *input, char *url, size_t length);
int resolve_page_link(const char *base, const char *href, char *url, size_t length);
struct browser_form;
int browser_form_url(const char *document, const char *base, const struct browser_form *form,
                     const char *value, char *url, size_t capacity);
char *fetch_layout_resource(const char *document, const char *href, const char *ca_file,
                            size_t *size, bool image, long timeout_ms);
/* A12: документ вложенного <iframe> — HTML без MIME-фильтра CSS/картинки;
   возвращает тело (UTF-8), конечный URL и HTTP-статус. */
char *fetch_layout_frame(const char *document, const char *href, const char *ca_file,
                         size_t *size, char *final_url, size_t final_capacity,
                         long *status_out, long timeout_ms);
char *fetch_stylesheet(const char *document, const char *href, const char *ca_file, size_t *size);
char *fetch_module_source(const char *document, const char *url, const char *ca_file,
                          size_t *size, long timeout_ms, char *final_url, size_t final_capacity);
char *fetch_script(const char *document, const char *href, const char *ca_file, size_t *size);
char *fetch_layout_image(const char *document, const char *href, const char *ca_file, size_t *size);
void transport_prefetch(const char *document, const char *ca_file, const char *const *urls, unsigned count);
void transport_cache_report(unsigned *hits, unsigned *misses, unsigned *entries, size_t *bytes);
void transport_cache_reset_page(void);
unsigned transport_blocked_count(void);
int transport_gate_solve(const char *url, const char *ca_file, char *error, size_t error_size);
void transport_prefetch_report(unsigned *stored, unsigned *incomplete,
                               unsigned *http_bad, unsigned *body_bad);
/* Сетевые тайминги копятся в памяти и пишутся одной пачкой: каждая строка
 * xsdk_log_write — синхронная запись на флешку (~17 мс), по строке на запрос
 * это стоило бы полсекунды на страницу. */
void transport_flush_timings(void);
#ifdef XB360_VIDEO
bool browser_video_cache_open(struct page *page);
#endif
void free_page(struct page *page);

#endif





