#include "video_range.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

enum { CACHE_BYTES = 64 * 1024, STREAM_LIMIT = 256 * 1024 * 1024 };

struct video_range {
    CURL *curl;
    struct curl_slist *conditional;
    size_t size, offset, received;
    atomic_size_t transferred;
    char validator[128], url[512];
    unsigned char cache[CACHE_BYTES];
};

static size_t append_range(char *data, size_t size, size_t count, void *opaque)
{
    struct video_range *source = opaque;
    if (!size || count > (CACHE_BYTES - source->received) / size)
        return 0;
    size_t bytes = size * count;
    memcpy(source->cache + source->received, data, bytes);
    source->received += bytes;
    atomic_fetch_add_explicit(&source->transferred, bytes, memory_order_relaxed);
    return bytes;
}

static const char *response_header(CURL *curl, const char *name)
{
    struct curl_header *header = NULL;
    return curl_easy_header(curl, name, 0, CURLH_HEADER, -1, &header) == CURLHE_OK ? header->value : NULL;
}

static int read_window(struct video_range *source, size_t first)
{
    char range[48];
    size_t last = first + CACHE_BYTES - 1;
    if (source->size && last >= source->size)
        last = source->size - 1;
    snprintf(range, sizeof(range), "%lu-%lu", (unsigned long)first, (unsigned long)last);
    if (curl_easy_setopt(source->curl, CURLOPT_RANGE, range) != CURLE_OK)
        goto fail;
    for (unsigned attempt = 0; ; ++attempt) {
        source->received = 0;
        CURLcode transfer = curl_easy_perform(source->curl);
        if (transfer == CURLE_OK)
            break;
        if (attempt || (transfer != CURLE_PARTIAL_FILE && transfer != CURLE_RECV_ERROR &&
                        transfer != CURLE_SEND_ERROR && transfer != CURLE_OPERATION_TIMEDOUT))
            goto fail;
    }

    long status = 0;
    unsigned long start, end, size;
    char extra;
    const char *content_range = response_header(source->curl, "Content-Range");
    const char *encoding = response_header(source->curl, "Content-Encoding");
    const char *etag = response_header(source->curl, "ETag");
    if (curl_easy_getinfo(source->curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK || status != 206 ||
        !content_range || sscanf(content_range, "bytes %lu-%lu/%lu%c", &start, &end, &size, &extra) != 3 ||
        (encoding && strcmp(encoding, "identity")) ||
        start != first || end < start || end > last || size > STREAM_LIMIT || end >= size ||
        end - start + 1 != source->received ||
        !etag || etag[0] != '"' || strlen(etag) >= sizeof(source->validator))
        goto fail;
    if (source->size && (size != source->size || strcmp(etag, source->validator)))
        goto fail;

    if (!source->size) {
        char *url = NULL;
        if (curl_easy_getinfo(source->curl, CURLINFO_EFFECTIVE_URL, &url) != CURLE_OK ||
            !url || strlen(url) >= sizeof(source->url))
            goto fail;
        strcpy(source->url, url);
        strcpy(source->validator, etag);
        char header[144];
        snprintf(header, sizeof(header), "If-Range: %s", source->validator);
        source->conditional = curl_slist_append(NULL, header);
        if (!source->conditional ||
            curl_easy_setopt(source->curl, CURLOPT_HTTPHEADER, source->conditional) != CURLE_OK ||
            curl_easy_setopt(source->curl, CURLOPT_URL, source->url) != CURLE_OK ||
            curl_easy_setopt(source->curl, CURLOPT_FOLLOWLOCATION, 0L) != CURLE_OK)
            goto fail;
        source->size = (size_t)size;
    }
    source->offset = first;
    return 0;
fail:
    source->received = 0;
    return 1;
}

struct video_range *video_range_open(const char *url, const char *ca_file)
{
    struct video_range *source = calloc(1, sizeof(*source));
    if (!source)
        return NULL;
    source->curl = curl_easy_init();
    if (!source->curl)
        goto fail;
#define SET(option, value) do { \
    if (curl_easy_setopt(source->curl, option, value) != CURLE_OK) goto fail; \
} while (0)
    SET(CURLOPT_URL, url);
    SET(CURLOPT_PROTOCOLS_STR, "http,https");
    SET(CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    SET(CURLOPT_FOLLOWLOCATION, 1L);
    SET(CURLOPT_MAXREDIRS, 4L);
    SET(CURLOPT_TIMEOUT, 6L);
    SET(CURLOPT_CONNECTTIMEOUT, 4L);
    SET(CURLOPT_ACCEPT_ENCODING, "identity");
    SET(CURLOPT_WRITEFUNCTION, append_range);
    SET(CURLOPT_WRITEDATA, source);
    if (ca_file)
        SET(CURLOPT_CAINFO, ca_file);
#undef SET
    if (read_window(source, 0))
        goto fail;
    return source;
fail:
    video_range_close(source);
    return NULL;
}

size_t video_range_received(const struct video_range *source)
{
    return atomic_load_explicit(&source->transferred, memory_order_relaxed);
}

size_t video_range_size(const struct video_range *source) { return source->size; }

int video_range_read(struct video_range *source, size_t offset, void *out, size_t count)
{
    if (offset > source->size || count > source->size - offset)
        return 1;
    unsigned char *target = out;
    while (count) {
        if (offset < source->offset || offset - source->offset >= source->received)
            if (read_window(source, offset))
                return 1;
        size_t local = offset - source->offset;
        size_t bytes = source->received - local;
        if (bytes > count)
            bytes = count;
        memcpy(target, source->cache + local, bytes);
        target += bytes;
        offset += bytes;
        count -= bytes;
    }
    return 0;
}

void video_range_close(struct video_range *source)
{
    if (!source)
        return;
    if (source->curl)
        curl_easy_cleanup(source->curl);
    curl_slist_free_all(source->conditional);
    free(source);
}
