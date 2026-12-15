/* SPDX-License-Identifier: GPL-2.0-only */
#include "transport.h"
#include "renderer.h"
#include "charset.h"
#include "gate.h"
#include "storage_device.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <unistd.h>
#include <curl/curl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <strings.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#ifdef __XSDK__
#include <xsdk/log.h>
/* Тайминги одного запроса — короткая строка, но писать её сразу нельзя:
 * xsdk_log_write синхронный (NtWriteFile), на 30 запросов это полсекунды.
 * Копим в памяти и сбрасываем одной записью из transport_flush_timings(). */
static char timing_bytes[8 * 1024];
static size_t timing_used;
static pthread_mutex_t timing_mutex = PTHREAD_MUTEX_INITIALIZER;
#endif

static void timing_note(const char *format, ...) __attribute__((format(printf, 1, 2)));

static void timing_note(const char *format, ...)
{
#ifdef __XSDK__
    char line[256];
    va_list args;
    va_start(args, format);
    const int written = vsnprintf(line, sizeof(line) - 2, format, args);
    va_end(args);
    if (written < 0)
        return;
    size_t size = (size_t)written;
    if (size > sizeof(line) - 2)
        size = sizeof(line) - 2;
    line[size++] = '\n';
    pthread_mutex_lock(&timing_mutex);
    if (size > sizeof(timing_bytes) - timing_used) {
        xsdk_log_write_bytes(timing_bytes, timing_used);
        timing_used = 0;
    }
    memcpy(timing_bytes + timing_used, line, size);
    timing_used += size;
    pthread_mutex_unlock(&timing_mutex);
#else
    (void)format;
#endif
}

void transport_flush_timings(void)
{
#ifdef __XSDK__
    pthread_mutex_lock(&timing_mutex);
    if (timing_used) {
        xsdk_log_write_bytes(timing_bytes, timing_used);
        timing_used = 0;
    }
    pthread_mutex_unlock(&timing_mutex);
#endif
}

/* Крупнее буферы сокета: на Xenon 64 КБ не хватало на 1 МБ HTML с CDN, приём
 * шёл рывками и упирался в низкую скорость. xsdk может ограничить значение. */
static int tune_socket(void *clientp, curl_socket_t fd, curlsocktype purpose)
{
    (void)clientp;
    (void)purpose;
    int bytes = 256 * 1024;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bytes, sizeof bytes);
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &bytes, sizeof bytes);
    return CURL_SOCKOPT_OK;
}

static CURLSH *shared_curl;
static pthread_mutex_t share_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t cookie_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t dns_mutex = PTHREAD_MUTEX_INITIALIZER;

static pthread_mutex_t *share_mutex_for(curl_lock_data data)
{
    switch (data) {
    case CURL_LOCK_DATA_COOKIE: return &cookie_mutex;
    case CURL_LOCK_DATA_DNS: return &dns_mutex;
    default: return &share_mutex;
    }
}

static void share_lock(CURL *handle, curl_lock_data data, curl_lock_access access, void *user)
{
    (void)handle; (void)access; (void)user;
    pthread_mutex_lock(share_mutex_for(data));
}

static void share_unlock(CURL *handle, curl_lock_data data, void *user)
{
    (void)handle; (void)user;
    pthread_mutex_unlock(share_mutex_for(data));
}

/* ---------- постоянный cookie-jar (этап A1) ----------
 * Загрузка: CURLOPT_COOKIEFILE = путь к cookies.txt на отдельном handle
 * cookie_jar_handle, cookie-движок общий через CURLSH (CURL_LOCK_DATA_COOKIE).
 * Запись: CURLOPT_COOKIEJAR на этой прошивке не работает — libcurl пишет jar
 * атомарно через <каталог>/<40 случайных>.tmp, а FATX не принимает имена
 * длиннее 42 символов (NtCreateFile 0xC0000033). Поэтому выгружаем тот же
 * список libcurl (CURLINFO_COOKIELIST, строки уже в формате Netscape) сами.
 * Общий CURLSH-lock не тронут: cookie_mutex остаётся в share_lock/share_unlock. */

/* A7/A10: прокси из settings.ini (строки proxy=, http_proxy=, https_proxy=).
 * A10: socks5h://host:port — DNS разрешает прокси (локальной утечки нет),
 * socks5://host:port, socks4a://, http:// и https://; строка без схемы
 * считается http://. Один и тот же settings_proxy ставится CURLOPT_PROXY
 * каждому новому handle в configure_easy() — страницы, fetch, CSS и картинки. */
static char settings_proxy[256];
static char proxy_mode[16];      /* socks5h | socks5 | socks4a | socks4 | http | https */
static char proxy_host[128];     /* только для лога и проверки связи */
static char proxy_port[8];

static unsigned short proxy_default_port(const char *mode)
{
    if (!strcmp(mode, "socks5h") || !strcmp(mode, "socks5") ||
        !strcmp(mode, "socks4a") || !strcmp(mode, "socks4"))
        return 1080;
    return 80;
}

/* Разбор proxy-URL: mode, host, port. Схема не из списка → false. */
static bool proxy_parse(const char *value)
{
    proxy_mode[0] = proxy_host[0] = proxy_port[0] = 0;
    const char *at = value;
    const char *sep = strstr(value, "://");
    if (sep) {
        const size_t n = (size_t)(sep - value);
        if (!n || n >= sizeof(proxy_mode))
            return false;
        for (size_t i = 0; i < n; ++i) {
            char c = value[i];
            if (c >= 'A' && c <= 'Z')
                c = (char)(c - 'A' + 'a');
            proxy_mode[i] = c;
        }
        proxy_mode[n] = 0;
        if (strcmp(proxy_mode, "socks5h") && strcmp(proxy_mode, "socks5") &&
            strcmp(proxy_mode, "socks4a") && strcmp(proxy_mode, "socks4") &&
            strcmp(proxy_mode, "http") && strcmp(proxy_mode, "https"))
            return false;
        at = sep + 3;
    } else {
        snprintf(proxy_mode, sizeof(proxy_mode), "http");
    }
    const char *userinfo = strrchr(at, '@');
    if (userinfo)
        at = userinfo + 1;
    const char *host_start = at;
    const char *host_end = NULL;
    const char *port_start = NULL;
    if (*at == '[') {
        host_start = at + 1;
        host_end = strchr(host_start, ']');
        if (!host_end)
            return false;
        if (host_end[1] == ':')
            port_start = host_end + 2;
    } else {
        host_end = at + strcspn(at, ":/?#");
        if (*host_end == ':')
            port_start = host_end + 1;
    }
    const size_t host_length = (size_t)(host_end - host_start);
    if (!host_length || host_length >= sizeof(proxy_host))
        return false;
    memcpy(proxy_host, host_start, host_length);
    proxy_host[host_length] = 0;
    if (port_start) {
        const size_t port_length = strcspn(port_start, "/?#");
        if (!port_length || port_length >= sizeof(proxy_port))
            return false;
        for (size_t i = 0; i < port_length; ++i)
            if (port_start[i] < '0' || port_start[i] > '9')
                return false;
        memcpy(proxy_port, port_start, port_length);
        proxy_port[port_length] = 0;
    } else {
        snprintf(proxy_port, sizeof(proxy_port), "%u", proxy_default_port(proxy_mode));
    }
    return true;
}

/* A10: быстрая проверка связи с прокси для лога (неблокирующая: 1,5 с). */
static bool proxy_probe(int timeout_ms)
{
    if (!proxy_host[0] || !proxy_port[0])
        return false;
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *list = NULL;
    if (getaddrinfo(proxy_host, proxy_port, &hints, &list) != 0 || !list)
        return false;
    bool connected = false;
    for (struct addrinfo *ai = list; ai && !connected; ai = ai->ai_next) {
        const int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        const int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0)
            (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            connected = true;
        } else if (errno == EINPROGRESS) {
            fd_set writable;
            FD_ZERO(&writable);
            FD_SET(fd, &writable);
            struct timeval wait;
            wait.tv_sec = timeout_ms / 1000;
            wait.tv_usec = (timeout_ms % 1000) * 1000;
            if (select(fd + 1, NULL, &writable, NULL, &wait) > 0) {
                int error = 0;
                socklen_t length = sizeof(error);
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) == 0 && error == 0)
                    connected = true;
            }
        }
        close(fd);
    }
    freeaddrinfo(list);
    return connected;
}

/* A10: строка в лог: proxy: mode=<mode> host=<host> status=connected|unreachable
 * либо proxy: disabled (причина — только при ошибке в настройке). */
static void proxy_log_state(const char *disabled_reason)
{
    if (!settings_proxy[0]) {
        if (disabled_reason)
            timing_note("proxy: disabled reason=%s", disabled_reason);
        else
            timing_note("proxy: disabled");
        transport_flush_timings();
        return;
    }
    const bool connected = proxy_probe(1500);
    timing_note("proxy: mode=%s host=%s status=%s", proxy_mode, proxy_host,
                connected ? "connected" : "unreachable");
    transport_flush_timings();
}

static void settings_load_proxy(void)
{
    settings_proxy[0] = 0;
    proxy_mode[0] = proxy_host[0] = proxy_port[0] = 0;
    /* A8: settings.ini лежит на выбранном накопителе; game: и HDD — запасные. */
    char chosen[160] = {0};
    const char *paths[3] = {0};
    unsigned count = 0;
    if (storage_device_path(chosen, sizeof(chosen), "settings.ini"))
        paths[count++] = chosen;
    if (count == 0 || strcmp(chosen, "game:/settings.ini"))
        paths[count++] = "game:/settings.ini";
    paths[count++] = "hdd:/TrickWeb360/settings.ini";
    for (unsigned p = 0; p < count && !settings_proxy[0]; ++p) {
        FILE *file = fopen(paths[p], "rb");
        if (!file)
            continue;
        char line[256];
        while (fgets(line, sizeof(line), file)) {
            char *at = line;
            while (*at == ' ' || *at == '\t')
                ++at;
            if (!*at || *at == '#' || *at == ';' || *at == '[')
                continue;
            char *eq = strchr(at, '=');
            if (!eq)
                continue;
            *eq = 0;
            char *key_end = eq;
            while (key_end > at && (key_end[-1] == ' ' || key_end[-1] == '\t'))
                --key_end;
            *key_end = 0;
            if (strcmp(at, "proxy") && strcmp(at, "http_proxy") && strcmp(at, "https_proxy"))
                continue;
            char *value = eq + 1;
            while (*value == ' ' || *value == '\t' || *value == '"')
                ++value;
            char *end = value + strlen(value);
            while (end > value && (end[-1] == '\n' || end[-1] == '\r' ||
                                   end[-1] == ' ' || end[-1] == '\t' || end[-1] == '"'))
                --end;
            *end = 0;
            if (value[0] && strlen(value) < sizeof(settings_proxy)) {
                snprintf(settings_proxy, sizeof(settings_proxy), "%s", value);
                timing_note("settings: proxy=%s", settings_proxy);
                transport_flush_timings();
                break;
            }
        }
        fclose(file);
    }
    /* A10: разобрать схему/хост и один раз написать состояние прокси. */
    if (settings_proxy[0]) {
        if (!proxy_parse(settings_proxy)) {
            settings_proxy[0] = 0;
            proxy_log_state("scheme");
            return;
        }
        proxy_log_state(NULL);
    } else {
        proxy_log_state(NULL);
    }
}

static char cookie_jar_path[128];
static bool cookie_jar_ready;
static CURL *cookie_jar_handle;
static unsigned cookie_request_count;

/* Число записей и байт в Netscape cookies.txt. Строки-комментарии не считаем,
 * кроме #HttpOnly_ — это тоже cookie. */
static unsigned cookie_jar_count(const char *path, size_t *bytes_out)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        if (bytes_out)
            *bytes_out = 0;
        return 0;
    }
    unsigned entries = 0;
    size_t bytes = 0;
    char line[1024];
    while (fgets(line, sizeof(line), file)) {
        bytes += strlen(line);
        char *at = line;
        while (*at == ' ' || *at == '\t')
            ++at;
        if (*at == '\0' || *at == '\r' || *at == '\n')
            continue;
        if (*at == '#' && strncmp(at, "#HttpOnly_", 10) != 0)
            continue;
        ++entries;
    }
    fclose(file);
    if (bytes_out)
        *bytes_out = bytes;
    return entries;
}

/* Каталог данных на выбранном накопителе; HDD/USB — запасные. */
static void cookie_jar_open(void)
{
    char chosen_dir[160] = {0};
    char chosen_file[192] = {0};
    const char *dirs[3];
    const char *files[3];
    unsigned count = 0;
    const char *data_dir = storage_device_data_dir();
    if (data_dir && *data_dir) {
        snprintf(chosen_dir, sizeof(chosen_dir), "%s", data_dir);
        size_t length = strlen(chosen_dir);
        while (length > 1 && chosen_dir[length - 1] == '/')
            chosen_dir[--length] = 0;
        snprintf(chosen_file, sizeof(chosen_file), "%scookies.txt", data_dir);
        dirs[count] = chosen_dir;
        files[count] = chosen_file;
        ++count;
    }
    dirs[count] = "hdd:/TrickWeb360";
    files[count] = "hdd:/TrickWeb360/cookies.txt";
    ++count;
    dirs[count] = "usb:/TrickWeb360";
    files[count] = "usb:/TrickWeb360/cookies.txt";
    ++count;
    for (unsigned i = 0; i < count; ++i) {
        if (mkdir(dirs[i], 0777) != 0) {
            struct stat st;
            if (stat(dirs[i], &st) != 0 || !S_ISDIR(st.st_mode))
                continue;
        }
        FILE *probe = fopen(files[i], "ab");
        if (!probe)
            continue;
        fclose(probe);
        snprintf(cookie_jar_path, sizeof(cookie_jar_path), "%s", files[i]);
        cookie_jar_ready = true;
        break;
    }
    if (!cookie_jar_ready) {
        timing_note("cookies: jar=none entries=0 loaded=0");
        transport_flush_timings();
        return;
    }
    cookie_jar_handle = curl_easy_init();
    if (cookie_jar_handle) {
        curl_easy_setopt(cookie_jar_handle, CURLOPT_SHARE, shared_curl);
        curl_easy_setopt(cookie_jar_handle, CURLOPT_COOKIEFILE, cookie_jar_path);
    }
    const unsigned entries = cookie_jar_count(cookie_jar_path, NULL);
    timing_note("cookies: jar=%s entries=%u loaded=%u", cookie_jar_path, entries, entries);
    transport_flush_timings();
}

/* Записать общий jar на диск в формате Netscape. Возвращает число записей;
 * файл содержит шапку и строки ровно в том виде, как их отдаёт libcurl. */
static unsigned cookie_jar_save(void)
{
    if (!cookie_jar_ready || !cookie_jar_handle)
        return 0;
    struct curl_slist *list = NULL;
    if (curl_easy_getinfo(cookie_jar_handle, CURLINFO_COOKIELIST, &list) != CURLE_OK || !list)
        return 0;
    FILE *file = fopen(cookie_jar_path, "wb");
    if (!file) {
        curl_slist_free_all(list);
        return 0;
    }
    fputs("# Netscape HTTP Cookie File\n"
          "# https://curl.se/docs/http-cookies.html\n"
          "# This file was generated by libcurl! Edit at your own risk.\n\n", file);
    unsigned entries = 0;
    for (struct curl_slist *node = list; node; node = node->next) {
        if (!node->data || !*node->data)
            continue;
        fputs(node->data, file);
        fputc('\n', file);
        ++entries;
    }
    fclose(file);
    curl_slist_free_all(list);
    return entries;
}


int transport_start(void)
{
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
        return 1;
    shared_curl = curl_share_init();
    if (!shared_curl ||
        curl_share_setopt(shared_curl, CURLSHOPT_LOCKFUNC, share_lock) != CURLSHE_OK ||
        curl_share_setopt(shared_curl, CURLSHOPT_UNLOCKFUNC, share_unlock) != CURLSHE_OK ||
        curl_share_setopt(shared_curl, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE) != CURLSHE_OK ||
        curl_share_setopt(shared_curl, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS) != CURLSHE_OK ||
        /* Общий кеш соединений и TLS-сессий. Без него каждая картинка статьи
         * открывала новое TCP+TLS (по строке transport: tcp≈80 tls≈320 мс):
         * 19 картинок = 7–8 с только на рукопожатия. */
        curl_share_setopt(shared_curl, CURLSHOPT_SHARE, CURL_LOCK_DATA_CONNECT) != CURLSHE_OK ||
        curl_share_setopt(shared_curl, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION) != CURLSHE_OK) {
        transport_stop();
        return 1;
    }
    settings_load_proxy();
    cookie_jar_open();
    return 0;
}

void transport_stop(void)
{
    if (cookie_jar_handle) {
        if (cookie_jar_ready)
            (void)cookie_jar_save();
        curl_easy_cleanup(cookie_jar_handle);
        cookie_jar_handle = NULL;
    }
    if (cookie_jar_ready) {
        size_t bytes = 0;
        const unsigned entries = cookie_jar_count(cookie_jar_path, &bytes);
        timing_note("cookies: saved entries=%u bytes=%zu", entries, bytes);
        transport_flush_timings();
        cookie_jar_ready = false;
    }
    if (shared_curl) {
        curl_share_cleanup(shared_curl);
        shared_curl = NULL;
    }
    curl_global_cleanup();
}

enum { MAX_BODY = 8 * 1024 * 1024 };

enum request_kind { REQUEST_PAGE, REQUEST_BROWSER, REQUEST_CA, REQUEST_RESOURCE, REQUEST_CSS, REQUEST_MODULE,
                   REQUEST_IMAGE, REQUEST_GATE_INIT, REQUEST_GATE_CHALLENGE };

struct response_body {
    struct page *page;
    size_t limit;
    bool allow_video_file;
    const char *failure;
    atomic_size_t *downloaded;
    size_t received;          /* сколько уже пришло: повторяем только при нуле */
};

/* ------------------------------------------------------------------------- */
/* Resource cache: keeps fetched CSS/JS/images in RAM so a page that asks for
 * the same URL twice (prefetch pass + litehtml layout) does not hit the net.  */
/* Страницы должны открываться ЦЕЛИКОМ: кэш 8 МБ не вмещал CSS+картинки
 * современных сайтов, и всё reloading шло в сеть.  64 МБ при 450 МБ кучи —
 * пятая часть, зато второй визит почти не требует сети. */
enum { CACHE_BUDGET = 64 * 1024 * 1024, CACHE_SLOTS = 768, CACHE_URL = 512 };

struct cache_slot {
    char *url;
    char *data;
    size_t size;
    unsigned long long used;
};

static struct cache_slot cache_slots[CACHE_SLOTS];
static size_t cache_bytes;
static unsigned long long cache_tick;
static unsigned cache_hits, cache_misses;
static pthread_mutex_t cache_lock = PTHREAD_MUTEX_INITIALIZER;

enum { BLOCK_SLOTS = 32 };
static char *blocked_urls[BLOCK_SLOTS];
static unsigned block_next;
static unsigned blocked_count;
static unsigned prefetch_stored, prefetch_incomplete, prefetch_http_bad, prefetch_body_bad;

static int cache_find(const char *url)
{
    for (int i = 0; i < CACHE_SLOTS; ++i)
        if (cache_slots[i].url && !strcmp(cache_slots[i].url, url))
            return i;
    return -1;
}

static bool cache_contains(const char *url)
{
    if (!url)
        return false;
    pthread_mutex_lock(&cache_lock);
    int index = cache_find(url);
    if (index >= 0)
        cache_slots[index].used = ++cache_tick;
    pthread_mutex_unlock(&cache_lock);
    return index >= 0;
}

static char *cache_lookup(const char *url, size_t *size)
{
    if (!url)
        return NULL;
    pthread_mutex_lock(&cache_lock);
    int index = cache_find(url);
    char *copy = NULL;
    if (index >= 0) {
        copy = malloc(cache_slots[index].size + 1);
        if (copy) {
            memcpy(copy, cache_slots[index].data, cache_slots[index].size);
            copy[cache_slots[index].size] = 0;
            *size = cache_slots[index].size;
            cache_slots[index].used = ++cache_tick;
            ++cache_hits;
        }
    } else {
        ++cache_misses;
    }
    pthread_mutex_unlock(&cache_lock);
    return copy;
}

static void cache_evict(void)
{
    while (cache_bytes > CACHE_BUDGET) {
        int oldest = -1;
        unsigned long long age = ~0ull;
        for (int i = 0; i < CACHE_SLOTS; ++i)
            if (cache_slots[i].url && cache_slots[i].used < age) {
                age = cache_slots[i].used;
                oldest = i;
            }
        if (oldest < 0)
            break;
        cache_bytes -= cache_slots[oldest].size;
        free(cache_slots[oldest].url);
        free(cache_slots[oldest].data);
        cache_slots[oldest] = (struct cache_slot){0};
    }
}

static void cache_store(const char *url, const char *data, size_t size)
{
    if (!url || !data || !size || size > CACHE_BUDGET || strlen(url) >= CACHE_URL)
        return;
    pthread_mutex_lock(&cache_lock);
    int index = cache_find(url);
    if (index >= 0) {
        cache_bytes -= cache_slots[index].size;
    } else {
        for (int i = 0; i < CACHE_SLOTS; ++i)
            if (!cache_slots[i].url) {
                index = i;
                break;
            }
        if (index < 0) {
            int oldest = 0;
            for (int i = 1; i < CACHE_SLOTS; ++i)
                if (cache_slots[i].used < cache_slots[oldest].used)
                    oldest = i;
            cache_bytes -= cache_slots[oldest].size;
            free(cache_slots[oldest].url);
            free(cache_slots[oldest].data);
            cache_slots[oldest] = (struct cache_slot){0};
            index = oldest;
        }
        cache_slots[index].url = malloc(strlen(url) + 1);
        if (!cache_slots[index].url) {
            pthread_mutex_unlock(&cache_lock);
            return;
        }
        strcpy(cache_slots[index].url, url);
    }
    char *copy = malloc(size);
    if (!copy) {
        if (cache_slots[index].url) {
            free(cache_slots[index].url);
            cache_slots[index] = (struct cache_slot){0};
        }
        pthread_mutex_unlock(&cache_lock);
        return;
    }
    memcpy(copy, data, size);
    free(cache_slots[index].data);
    cache_slots[index].data = copy;
    cache_slots[index].size = size;
    cache_slots[index].used = ++cache_tick;
    cache_bytes += size;
    cache_evict();
    pthread_mutex_unlock(&cache_lock);
}

void transport_cache_report(unsigned *hits, unsigned *misses, unsigned *entries, size_t *bytes)
{
    pthread_mutex_lock(&cache_lock);
    if (hits)
        *hits = cache_hits;
    if (misses)
        *misses = cache_misses;
    if (entries) {
        unsigned count = 0;
        for (int i = 0; i < CACHE_SLOTS; ++i)
            count += cache_slots[i].url ? 1 : 0;
        *entries = count;
    }
    if (bytes)
        *bytes = cache_bytes;
    pthread_mutex_unlock(&cache_lock);
}

void transport_cache_reset_page(void)
{
    pthread_mutex_lock(&cache_lock);
    cache_hits = cache_misses = 0;
    for (int i = 0; i < BLOCK_SLOTS; ++i) {
        free(blocked_urls[i]);
        blocked_urls[i] = NULL;
    }
    block_next = 0;
    blocked_count = 0;
    pthread_mutex_unlock(&cache_lock);
}

/* URLs that already failed (403, bot checks, unsupported format such as AVIF)
 * are remembered for the current page, so litehtml does not pay for the same
 * dead request again during layout.  That is where the long stalls came from. */
static bool block_contains(const char *url)
{
    if (!url)
        return false;
    pthread_mutex_lock(&cache_lock);
    bool found = false;
    for (int i = 0; i < BLOCK_SLOTS && !found; ++i)
        found = blocked_urls[i] && !strcmp(blocked_urls[i], url);
    pthread_mutex_unlock(&cache_lock);
    return found;
}

static void block_add(const char *url)
{
    if (!url || strlen(url) >= CACHE_URL)
        return;
    pthread_mutex_lock(&cache_lock);
    for (int i = 0; i < BLOCK_SLOTS; ++i)
        if (blocked_urls[i] && !strcmp(blocked_urls[i], url)) {
            pthread_mutex_unlock(&cache_lock);
            return;
        }
    int slot = -1;
    for (int i = 0; i < BLOCK_SLOTS; ++i)
        if (!blocked_urls[i]) {
            slot = i;
            break;
        }
    if (slot < 0) {
        slot = (int)(block_next % BLOCK_SLOTS);
        ++block_next;
        free(blocked_urls[slot]);
    } else {
        ++blocked_count;
    }
    blocked_urls[slot] = malloc(strlen(url) + 1);
    if (blocked_urls[slot])
        strcpy(blocked_urls[slot], url);
    else
        blocked_urls[slot] = NULL;
    pthread_mutex_unlock(&cache_lock);
}

unsigned transport_blocked_count(void)
{
    pthread_mutex_lock(&cache_lock);
    unsigned count = blocked_count;
    pthread_mutex_unlock(&cache_lock);
    return count;
}

/* ------------------------------------------------------------------------- */

#ifdef XB360_VIDEO
enum { VIDEO_FILE_LIMIT = 32 * 1024 * 1024 };

bool browser_video_cache_open(struct page *page)
{
    static atomic_uint sequence;
    for (unsigned i = 0; i < 128; ++i) {
        char path[sizeof(page->video_path)];
        snprintf(path, sizeof(path), "game:/xbw-video-%08x.tmp",
                 atomic_fetch_add_explicit(&sequence, 1, memory_order_relaxed));
        int fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
        if (fd < 0) {
            if (errno == EEXIST)
                continue;
            return false;
        }
        FILE *file = fdopen(fd, "w+b");
        if (!file) {
            close(fd);
            remove(path);
            return false;
        }
        page->video_file = file;
        strcpy(page->video_path, path);
        return true;
    }
    return false;
}

static bool spill_video(struct page *page)
{
    if (!browser_video_cache_open(page) ||
        fwrite(page->body, 1, page->size, page->video_file) != page->size)
        return false;
    free(page->body);
    page->body = NULL;
    return true;
}
#endif

static size_t append_body(char *data, size_t size, size_t count, void *context)
{
    struct response_body *response = context;
    struct page *page = response->page;
    if (!size || !count || count > SIZE_MAX / size)
        return 0;
    size_t bytes = size * count;
    response->received += bytes;
#ifdef XB360_VIDEO
    if (!page->video_file && response->allow_video_file && bytes > response->limit - page->size &&
        page->size >= 8 && !memcmp(page->body + 4, "ftyp", 4)) {
        if (!spill_video(page)) {
            response->failure = "Could not write video cache in the application folder.";
            return 0;
        }
        response->limit = VIDEO_FILE_LIMIT;
    }
#endif
    if (bytes > response->limit - page->size) {
        response->failure = page->video_file ? "Video exceeds the 32 MiB disk cache limit." :
                                              "Response exceeds the download limit.";
        return 0;
    }
    if (page->video_file) {
        if (fwrite(data, 1, bytes, page->video_file) != bytes) {
            response->failure = "Could not write video cache.";
            return 0;
        }
        page->size += bytes;
        if (response->downloaded)
            atomic_store_explicit(response->downloaded, page->size, memory_order_relaxed);
        return bytes;
    }
    char *body = realloc(page->body, page->size + bytes + 1);
    if (!body)
        return 0;
    memcpy(body + page->size, data, bytes);
    page->size += bytes;
    body[page->size] = 0;
    page->body = body;
    if (response->downloaded)
        atomic_store_explicit(response->downloaded, page->size, memory_order_relaxed);
    return bytes;
}

static const char *accept_header(enum request_kind kind)
{
    switch (kind) {
    /* A3: страничные запросы шли без Accept; pspx.ru отвечает 401 Security Check
     * на Chrome-UA без Accept. Заголовок как у настоящего браузера. */
    case REQUEST_PAGE:
    case REQUEST_BROWSER:
        return "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,image/avif,image/webp,*/*;q=0.8";
    case REQUEST_IMAGE:
        return "Accept: image/webp,image/png,image/jpeg,image/gif,image/svg+xml,image/*;q=0.8,*/*;q=0.5";
    case REQUEST_CSS:
        return "Accept: text/css,*/*;q=0.1";
    case REQUEST_MODULE:
        return "Accept: text/javascript,application/javascript,*/*;q=0.1";
    case REQUEST_RESOURCE:
        return "Accept: */*";
    case REQUEST_GATE_INIT:
        return "Accept: application/json";
    case REQUEST_GATE_CHALLENGE:
        return "Accept: text/plain";
    default:
        return NULL;
    }
}

static CURLcode configure_easy(CURL *curl, const char *url, const char *ca_file, enum request_kind kind,
                               struct page *page, struct response_body *response, char *details,
                               struct curl_slist **headers_out)
{
    CURLcode status;
    bool resource = kind >= REQUEST_RESOURCE;
    size_t path_length = strcspn(url, "?#");
    bool direct_video = kind == REQUEST_BROWSER && path_length >= 4 &&
                        !strncasecmp(url + path_length - 4, ".mp4", 4);
    struct curl_slist *headers = NULL;
    *headers_out = NULL;
#define OPTION(key, value) do { \
    status = curl_easy_setopt(curl, key, value); \
    if (status != CURLE_OK) { \
        snprintf(details, CURL_ERROR_SIZE, "%s: %s", #key, curl_easy_strerror(status)); \
        goto fail; \
    } \
} while (0)
    OPTION(CURLOPT_ERRORBUFFER, details);
    OPTION(CURLOPT_URL, url);
    if (ca_file)
        OPTION(CURLOPT_CAINFO, ca_file);
    if (settings_proxy[0])
        OPTION(CURLOPT_PROXY, settings_proxy);
    OPTION(CURLOPT_PROTOCOLS_STR, kind == REQUEST_CA ? "https" : "http,https");
    OPTION(CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    OPTION(CURLOPT_FOLLOWLOCATION, 1L);
    OPTION(CURLOPT_MAXREDIRS, 8L);
    OPTION(CURLOPT_TIMEOUT, resource ? 10L : kind == REQUEST_CA ? 15L : direct_video ? 240L : 30L);
    OPTION(CURLOPT_CONNECTTIMEOUT, 8L);
    OPTION(CURLOPT_SOCKOPTFUNCTION, tune_socket);
    /* Оборванную передачу режем по скорости, а не по общему таймауту: мёртвый
     * CDN отваливается за 4 с, живой медленный сервер успевает докачаться. */
    if (resource) {
        OPTION(CURLOPT_LOW_SPEED_LIMIT, 8L * 1024);
        OPTION(CURLOPT_LOW_SPEED_TIME, 4L);
    }
    OPTION(CURLOPT_ACCEPT_ENCODING, "");
    OPTION(CURLOPT_USERAGENT, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36 Edg/120.0.0.0");
    const char *accept = accept_header(kind);
    if (accept)
        headers = curl_slist_append(headers, accept);
    if (resource) {
        // Client hints let CDNs serve a 1280x720-friendly, lighter asset.
        headers = curl_slist_append(headers, "DPR: 1");
        headers = curl_slist_append(headers, "Viewport-Width: 1280");
        headers = curl_slist_append(headers, "Save-Data: on");
    }
    if (headers)
        OPTION(CURLOPT_HTTPHEADER, headers);
    if (kind != REQUEST_CA && shared_curl) {
        OPTION(CURLOPT_SHARE, shared_curl);
        /* A1: постоянный cookie-jar на диске. Первый handle загружает файл в
         * общий CURLSH-движок; дальше cookie общие для всех потоков. */
        OPTION(CURLOPT_COOKIEFILE, cookie_jar_ready ? cookie_jar_path : "");
        if (cookie_jar_ready && cookie_jar_handle &&
            ++cookie_request_count % 10u == 0u)
            (void)cookie_jar_save();
    }
    OPTION(CURLOPT_WRITEFUNCTION, append_body);
    OPTION(CURLOPT_WRITEDATA, response);
    if (curl_version_info(CURLVERSION_NOW)->features & CURL_VERSION_HTTP2)
        OPTION(CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2TLS);
#undef OPTION
    *headers_out = headers;
    (void)page;
    return CURLE_OK;
fail:
    curl_slist_free_all(headers);
    return status;
}

static bool same_origin(const char *document, const char *resource);

static bool serialize_origin(const char *url, char *out, size_t capacity)
{
    CURLU *handle = curl_url();
    char *scheme = NULL, *host = NULL, *port = NULL;
    bool ok = handle && curl_url_set(handle, CURLUPART_URL, url, CURLU_DISALLOW_USER) == CURLUE_OK &&
              curl_url_get(handle, CURLUPART_SCHEME, &scheme, 0) == CURLUE_OK &&
              curl_url_get(handle, CURLUPART_HOST, &host, 0) == CURLUE_OK &&
              (!strcasecmp(scheme, "http") || !strcasecmp(scheme, "https"));
    if (ok) {
        CURLUcode result = curl_url_get(handle, CURLUPART_PORT, &port, CURLU_NO_DEFAULT_PORT);
        ok = result == CURLUE_OK || result == CURLUE_NO_PORT;
    }
    if (ok) {
        int n = snprintf(out, capacity, "%s://%s%s%s", scheme, host, port ? ":" : "", port ? port : "");
        ok = n > 0 && (size_t)n < capacity;
        if (ok)
            for (char *p = out; *p; ++p)
                *p = (char)tolower((unsigned char)*p);
    }
    curl_free(scheme);
    curl_free(host);
    curl_free(port);
    if (handle)
        curl_url_cleanup(handle);
    return ok;
}

static bool cors_header_equals(CURL *curl, const char *name, const char *value)
{
    struct curl_header *header = NULL;
    if (curl_easy_header(curl, name, 0, CURLH_HEADER, -1, &header) != CURLHE_OK ||
        header->amount != 1)
        return false;
    return !strcmp(header->value, value);
}

static bool cors_response_header(const char *name)
{
    static const char *const exposed[] = {
        "Cache-Control", "Content-Language", "Content-Length", "Content-Type",
        "Expires", "Last-Modified", "Pragma"
    };
    for (size_t i = 0; i < sizeof(exposed) / sizeof(*exposed); ++i)
        if (!strcasecmp(name, exposed[i]))
            return true;
    return false;
}

static bool script_header_allowed(const char *name, size_t length)
{
    static const char *const forbidden[] = {
        "accept-charset", "accept-encoding", "access-control-request-headers",
        "access-control-request-method", "connection", "content-length", "cookie",
        "cookie2", "date", "dnt", "expect", "host", "keep-alive", "origin",
        "referer", "te", "trailer", "transfer-encoding", "upgrade", "via"
    };
    if (!length || (length >= 4 && !strncasecmp(name, "sec-", 4)) ||
        (length >= 6 && !strncasecmp(name, "proxy-", 6)))
        return false;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char c = (unsigned char)name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || strchr("!#$%&'*+-.^_`|~", c)))
            return false;
    }
    for (size_t i = 0; i < sizeof(forbidden) / sizeof(*forbidden); ++i)
        if (length == strlen(forbidden[i]) && !strncasecmp(name, forbidden[i], length))
            return false;
    return true;
}

static CURLcode append_script_headers(struct curl_slist **list, const char *input)
{
    if (!input)
        return CURLE_OK;
    if (strnlen(input, 4097) > 4096)
        return CURLE_BAD_FUNCTION_ARGUMENT;
    while (*input) {
        const size_t size = strcspn(input, "\n");
        const char *colon = memchr(input, ':', size);
        if (!colon || !script_header_allowed(input, (size_t)(colon - input)) || size > 1024)
            return CURLE_BAD_FUNCTION_ARGUMENT;
        for (const char *p = colon + 1; p < input + size; ++p)
            if (((unsigned char)*p < 32 && *p != '\t') || (unsigned char)*p == 127)
                return CURLE_BAD_FUNCTION_ARGUMENT;
        char line[1025];
        memcpy(line, input, size);
        line[size] = 0;
        struct curl_slist *added = curl_slist_append(*list, line);
        if (!added)
            return CURLE_OUT_OF_MEMORY;
        *list = added;
        input += size + (input[size] == '\n');
    }
    return CURLE_OK;
}

static int web_request_progress(void *opaque, curl_off_t total, curl_off_t now,
                                curl_off_t upload_total, curl_off_t upload_now)
{
    (void)total; (void)now; (void)upload_total; (void)upload_now;
    return atomic_load((const atomic_bool *)opaque) ? 1 : 0;
}

static CURLcode configure_web_request(CURL *curl, const struct web_request *request, curl_mime **mime)
{
    CURLcode status = CURLE_OK;
    if (request->cancel) {
        status = curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, web_request_progress);
        if (status == CURLE_OK)
            status = curl_easy_setopt(curl, CURLOPT_XFERINFODATA, request->cancel);
        if (status == CURLE_OK)
            status = curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        if (status != CURLE_OK)
            return status;
    }
    if (request->script_origin)
        status = curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    if (status != CURLE_OK || request->method == WEB_REQUEST_GET)
        return status;
    if (request->method == WEB_REQUEST_POST_URLENCODED) {
        status = curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)request->body_size);
        if (status == CURLE_OK)
            status = curl_easy_setopt(curl, CURLOPT_POSTFIELDS, request->body ? request->body : "");
        return status;
    }

    *mime = curl_mime_init(curl);
    if (!*mime)
        return CURLE_OUT_OF_MEMORY;
    for (size_t i = 0; i < request->field_count; ++i) {
        const struct web_form_field *field = &request->fields[i];
        curl_mimepart *part = curl_mime_addpart(*mime);
        if (!part)
            return CURLE_OUT_OF_MEMORY;
        status = curl_mime_name(part, field->name);
        if (status == CURLE_OK)
            status = curl_mime_data(part, field->value ? field->value : "", field->size);
        if (status != CURLE_OK)
            return status;
    }
    return curl_easy_setopt(curl, CURLOPT_MIMEPOST, *mime);
}

static bool cors_list_contains(CURL *curl, const char *header_name, const char *name,
                               size_t size, bool wildcard)
{
    struct curl_header *header = NULL;
    for (size_t index = 0;
         curl_easy_header(curl, header_name, index, CURLH_HEADER, -1, &header) == CURLHE_OK; ++index) {
        const char *token = header->value;
        while (*token) {
            token += strspn(token, " \t,");
            const size_t span = strcspn(token, ",");
            size_t len = span;
            while (len && (token[len - 1] == ' ' || token[len - 1] == '\t'))
                --len;
            if ((len == size && !strncasecmp(token, name, size)) ||
                (wildcard && len == 1 && *token == '*'))
                return true;
            token += span;
        }
    }
    return false;
}

static bool cors_response_allowed(CURL *curl, const char *origin, bool include)
{
    return (cors_header_equals(curl, "Access-Control-Allow-Origin", origin) ||
            (!include && cors_header_equals(curl, "Access-Control-Allow-Origin", "*"))) &&
           (!include || cors_header_equals(curl, "Access-Control-Allow-Credentials", "true"));
}

static CURLcode cors_preflight(const char *url, const char *ca_file, const char *origin,
                               const struct web_request *request, long timeout_ms)
{
    CURL *curl = curl_easy_init();
    if (!curl)
        return CURLE_FAILED_INIT;
    char names[4128] = "Access-Control-Request-Headers: ";
    size_t used = strlen(names);
    const char *method = request->method == WEB_REQUEST_GET ? "GET" : "POST";
    for (const char *line = request->headers; line && *line;) {
        const size_t len = strcspn(line, "\n");
        const char *colon = memchr(line, ':', len);
        const size_t length = colon ? (size_t)(colon - line) : 0;
        if (!length || used + length + 2 >= sizeof(names)) {
            curl_easy_cleanup(curl);
            return CURLE_BAD_FUNCTION_ARGUMENT;
        }
        if (names[used - 1] != ' ')
            names[used++] = ',';
        for (size_t i = 0; i < length; ++i)
            names[used++] = (char)tolower((unsigned char)line[i]);
        line += len + (line[len] == '\n');
    }
    names[used] = 0;

    struct page page = {0};
    struct response_body response = {.page = &page, .limit = 8192};
    struct curl_slist *headers = NULL;
    char details[CURL_ERROR_SIZE] = {0}, origin_line[522], method_line[64];
    snprintf(origin_line, sizeof(origin_line), "Origin: %s", origin);
    snprintf(method_line, sizeof(method_line), "Access-Control-Request-Method: %s", method);
    CURLcode status = configure_easy(curl, url, ca_file, REQUEST_PAGE, &page, &response, details, &headers);
    const char *const fields[] = {origin_line, method_line, names};
    for (unsigned i = 0; i < 3 && status == CURLE_OK; ++i) {
        struct curl_slist *added = curl_slist_append(headers, fields[i]);
        if (added)
            headers = added;
        else
            status = CURLE_OUT_OF_MEMORY;
    }
#define PREFLIGHT_OPTION(key, value) do { \
    if (status == CURLE_OK) status = curl_easy_setopt(curl, key, value); \
} while (0)
    PREFLIGHT_OPTION(CURLOPT_HTTPHEADER, headers);
    PREFLIGHT_OPTION(CURLOPT_CUSTOMREQUEST, "OPTIONS");
    PREFLIGHT_OPTION(CURLOPT_FOLLOWLOCATION, 0L);
    PREFLIGHT_OPTION(CURLOPT_SHARE, NULL);
    PREFLIGHT_OPTION(CURLOPT_TIMEOUT_MS, timeout_ms);
    if (request->cancel) {
        PREFLIGHT_OPTION(CURLOPT_XFERINFOFUNCTION, web_request_progress);
        PREFLIGHT_OPTION(CURLOPT_XFERINFODATA, request->cancel);
        PREFLIGHT_OPTION(CURLOPT_NOPROGRESS, 0L);
    }
#undef PREFLIGHT_OPTION
    if (status == CURLE_OK)
        status = curl_easy_perform(curl);
    if (status == CURLE_OK)
        status = curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &page.status);
    const bool include = request->credentials == WEB_CREDENTIALS_INCLUDE;
    if (status == CURLE_OK && (page.status < 200 || page.status >= 300 ||
        !cors_response_allowed(curl, origin, include) ||
        !cors_list_contains(curl, "Access-Control-Allow-Methods", method, strlen(method), !include)))
        status = CURLE_REMOTE_ACCESS_DENIED;
    for (const char *line = request->headers; status == CURLE_OK && line && *line;) {
        const size_t len = strcspn(line, "\n");
        const size_t name_len = (size_t)((const char *)memchr(line, ':', len) - line);
        const bool authorization = name_len == 13 && !strncasecmp(line, "authorization", 13);
        if (!cors_list_contains(curl, "Access-Control-Allow-Headers", line, name_len, !include && !authorization))
            status = CURLE_REMOTE_ACCESS_DENIED;
        line += len + (line[len] == '\n');
    }
    curl_easy_cleanup(curl);
    curl_slist_free_all(headers);
    free_page(&page);
    return status;
}

static CURLcode fetch_request(const char *url, const char *ca_file, const char *referer,
                              enum request_kind kind, const struct web_request *request,
                              struct page *page, char *error, size_t error_size, atomic_size_t *downloaded,
                              char *redirect, size_t redirect_capacity, long remaining_ms)
{
    *page = (struct page){0};
    CURL *curl = curl_easy_init();
    if (!curl) {
        snprintf(error, error_size, "curl_easy_init failed");
        return CURLE_FAILED_INIT;
    }

    char details[CURL_ERROR_SIZE] = {0};
    CURLcode status;
    const bool cross_origin = request && request->script_origin &&
                              !same_origin(request->script_origin, url);
    char origin[512] = {0};
    bool resource = kind >= REQUEST_RESOURCE;
    struct response_body response = {.page = page,
        /* Один CSS современного сайта легко весит больше 256 КБ (Vite/webpack-бандлы),
         * а картинка-герой — больше 1 МБ.  Обрезка превращала страницу в огрызок. */
        .limit = kind == REQUEST_CSS ? 2 * 1024 * 1024 : kind == REQUEST_IMAGE ? 4 * 1024 * 1024 :
                 resource ? 256 * 1024 : (request && request->script_origin) ? 4 * 1024 * 1024 : MAX_BODY,
        .allow_video_file = kind == REQUEST_BROWSER, .downloaded = downloaded};
    struct curl_slist *headers = NULL;
    curl_mime *mime = NULL;
    status = configure_easy(curl, url, ca_file, kind, page, &response, details, &headers);
    if (status == CURLE_OK && request)
        status = configure_web_request(curl, request, &mime);
    if (status == CURLE_OK && request && !request->script_origin &&
        !strncasecmp(url, "https://", 8))
        status = curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    if (status == CURLE_OK && request && request->headers) {
        status = append_script_headers(&headers, request->headers);
        if (status == CURLE_OK)
            status = curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    }
    if (status == CURLE_OK && request && request->script_origin &&
        (request->credentials == WEB_CREDENTIALS_OMIT ||
         (cross_origin && request->credentials != WEB_CREDENTIALS_INCLUDE))) {
        status = curl_easy_setopt(curl, CURLOPT_SHARE, NULL);
        if (status == CURLE_OK)
            status = curl_easy_setopt(curl, CURLOPT_COOKIEFILE, "");
    }
    if (status == CURLE_OK && cross_origin) {
        char line[sizeof(origin) + 10];
        if (!serialize_origin(request->script_origin, origin, sizeof(origin))) {
            status = CURLE_BAD_FUNCTION_ARGUMENT;
        } else {
            snprintf(line, sizeof(line), "Origin: %s", origin);
            struct curl_slist *added = curl_slist_append(headers, line);
            if (!added)
                status = CURLE_OUT_OF_MEMORY;
            else {
                headers = added;
                status = curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
            }
        }
    }
    if (status == CURLE_OK && referer && referer[0])
        status = curl_easy_setopt(curl, CURLOPT_REFERER, referer);
    if (status != CURLE_OK)
        goto finish;
    if (cross_origin && request->headers && request->headers[0]) {
        const unsigned long long started = gate_now_ms();
        status = cors_preflight(url, ca_file, origin, request, remaining_ms);
        if (status != CURLE_OK) {
            response.failure = "CORS preflight failed";
            goto finish;
        }
        const unsigned long long elapsed = gate_now_ms() - started;
        if (elapsed >= (unsigned long long)remaining_ms) {
            status = CURLE_OPERATION_TIMEDOUT;
            goto finish;
        }
        remaining_ms -= (long)elapsed;
    }
    if (remaining_ms > 0) {
        status = curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, remaining_ms);
        if (status != CURLE_OK)
            goto finish;
    }
    /* Повторы с бэкоффом. Повторяем только идемпотентные запросы и только если
     * от сервера ещё не пришло ни байта: частичное тело докачивать нельзя,
     * а буфер уже смешан с прошлой попыткой. Вторая попытка идёт с TLS 1.2 —
     * на части путей 1.3 не проходит (см. E.21). */
    const bool idempotent = !request || request->method == WEB_REQUEST_GET;
    for (int attempt = 1;; ++attempt) {
        response.received = 0;
        status = curl_easy_perform(curl);
        if (status == CURLE_OK)
            break;
        const bool retryable = status == CURLE_OPERATION_TIMEDOUT || status == CURLE_COULDNT_CONNECT ||
                               status == CURLE_RECV_ERROR || status == CURLE_SEND_ERROR ||
                               status == CURLE_GOT_NOTHING || status == CURLE_SSL_CONNECT_ERROR ||
                               status == CURLE_PARTIAL_FILE;
        if (!idempotent || !retryable || attempt >= 3 || response.received != 0)
            break;
        const long delay_ms = attempt == 1 ? 200L : 600L;
        if (remaining_ms > 0 && remaining_ms < delay_ms + 1000)
            break;
        timing_note("transport: retry kind=%d attempt=%d delay=%ldms curl=%d tls12=%d",
                    (int)kind, attempt, delay_ms, (int)status, attempt == 1 ? 1 : 0);
        const struct timespec pause = {.tv_sec = delay_ms / 1000,
                                       .tv_nsec = (delay_ms % 1000) * 1000000L};
        nanosleep(&pause, NULL);
        if (attempt == 1)
            (void)curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
        (void)curl_easy_setopt(curl, CURLOPT_FRESH_CONNECT, 1L);
        if (remaining_ms > 0) {
            remaining_ms -= delay_ms;
            (void)curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, remaining_ms);
        }
    }
    if (status == CURLE_OK && cross_origin) {
        const bool include = request->credentials == WEB_CREDENTIALS_INCLUDE;
        if (!cors_response_allowed(curl, origin, include)) {
            status = CURLE_REMOTE_ACCESS_DENIED;
            response.failure = "CORS denied the response";
        }
    }

    if (status == CURLE_OK && page->video_file &&
        (fflush(page->video_file) != 0 || fseek(page->video_file, 0, SEEK_SET) != 0)) {
        status = CURLE_WRITE_ERROR;
        response.failure = "Could not finalize video cache.";
    }
    if (status == CURLE_OK)
        status = curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &page->status);

    if (status == CURLE_OK)
        status = curl_easy_getinfo(curl, CURLINFO_HTTP_VERSION, &page->http_version);

    {
        /* Разложение запроса по фазам: без него таймаут не отличить от
         * медленного DNS, от отказа TCP и от зависшего TLS. */
        double dns = 0.0, connect = 0.0, tls = 0.0, first = 0.0, total = 0.0;
        long connects = 0, os_error = 0;
        (void)curl_easy_getinfo(curl, CURLINFO_NAMELOOKUP_TIME, &dns);
        (void)curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME, &connect);
        (void)curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME, &tls);
        (void)curl_easy_getinfo(curl, CURLINFO_STARTTRANSFER_TIME, &first);
        (void)curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME, &total);
        (void)curl_easy_getinfo(curl, CURLINFO_NUM_CONNECTS, &connects);
        (void)curl_easy_getinfo(curl, CURLINFO_OS_ERRNO, &os_error);
        const char *phase = status == CURLE_OK ? "done"
                          : tls > 0.0 ? "http_wait"
                          : connect > 0.0 ? "tls"
                          : dns > 0.0 ? "tcp"
                          : "dns";
        char detail[120] = "-";
        if (status != CURLE_OK && details[0]) {
            /* В тексте curl бывает и код mbedTLS вида -0x…: по нему видно,
             * сертификат это, версия протокола или обрыв. */
            snprintf(detail, sizeof detail, "%.110s", details);
            for (char *c = detail; *c; ++c)
                if (*c == '\n' || *c == '\r' || *c == ' ')
                    *c = '_';
        }
        timing_note("transport: fetch kind=%d curl=%d status=%ld phase=%s dns=%.0f tcp=%.0f "
                    "tls=%.0f first=%.0f total=%.0f conns=%ld os=%ld detail=%s",
                    (int)kind, (int)status, page->status, phase,
                    dns > 0.0 ? dns * 1000.0 : 0.0,
                    connect > dns ? (connect - dns) * 1000.0 : 0.0,
                    tls > connect ? (tls - connect) * 1000.0 : 0.0,
                    first > 0.0 ? first * 1000.0 : 0.0, total * 1000.0, connects, os_error,
                    detail);
    }

    if (status == CURLE_OK) {
        char *type = NULL;
        status = curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &type);
        if (type) {
            size_t length = strcspn(type, "; ");
            if (length < sizeof(page->media_type)) {
                memcpy(page->media_type, type, length);
                page->media_type[length] = 0;
            }
        }
    }

    if (status == CURLE_OK) {
        char *effective = NULL;
        status = curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effective);
        if (effective && strlen(effective) < sizeof(page->effective_url))
            strcpy(page->effective_url, effective);
    }

    if (status == CURLE_OK && redirect) {
        char *location = NULL;
        status = curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &location);
        if (status == CURLE_OK && location) {
            if (strlen(location) >= redirect_capacity)
                status = CURLE_URL_MALFORMAT;
            else
                strcpy(redirect, location);
        }
    }

    if (status == CURLE_OK && request && request->script_origin) {
        enum { HEADERS_LIMIT = 8192 };
        page->response_headers = calloc(1, HEADERS_LIMIT);
        if (!page->response_headers)
            status = CURLE_OUT_OF_MEMORY;
        else {
            size_t used = 0;
            struct curl_header *header = NULL;
            while ((header = curl_easy_nextheader(curl, CURLH_HEADER, -1, header))) {
                if ((cross_origin && !cors_response_header(header->name)) ||
                    !strcasecmp(header->name, "Set-Cookie") || !strcasecmp(header->name, "Set-Cookie2"))
                    continue;
                size_t name = strlen(header->name), value = strlen(header->value);
                if (name + value + 3 >= HEADERS_LIMIT - used)
                    break;
                memcpy(page->response_headers + used, header->name, name);
                used += name;
                page->response_headers[used++] = ':';
                memcpy(page->response_headers + used, header->value, value);
                used += value;
                page->response_headers[used++] = '\n';
            }
        }
    }

    if (status == CURLE_OK) {
        struct curl_header *encoding = NULL;
        if (curl_easy_header(curl, "Content-Encoding", 0, CURLH_HEADER, -1, &encoding) == CURLHE_OK)
            snprintf(page->content_encoding, sizeof(page->content_encoding), "%s", encoding->value);
    }

finish:
    curl_easy_cleanup(curl);
    curl_mime_free(mime);
    curl_slist_free_all(headers);
    if (status != CURLE_OK) {
        snprintf(error, error_size, "curl %d: %s", (int)status, response.failure ? response.failure : (*details ? details : curl_easy_strerror(status)));
        free_page(page);
    }
    return status;
}

static CURLcode transport_multi_fetch(CURL *easy, const atomic_bool *cancel)
{
    CURLM *multi = curl_multi_init();
    if (!multi)
        return CURLE_OUT_OF_MEMORY;
    const bool added = curl_multi_add_handle(multi, easy) == CURLM_OK;
    CURLcode code = CURLE_FAILED_INIT;
    if (added) {
        int running;
        CURLMcode result = curl_multi_perform(multi, &running);
        while (result == CURLM_OK && running) {
            if (atomic_load_explicit(cancel, memory_order_relaxed)) {
                code = CURLE_ABORTED_BY_CALLBACK;
                break;
            }
            result = curl_multi_poll(multi, NULL, 0, 100, NULL);
            if (result == CURLM_OK)
                result = curl_multi_perform(multi, &running);
        }
        if (result == CURLM_OK && !running) {
            int remaining;
            CURLMsg *message = curl_multi_info_read(multi, &remaining);
            if (message && message->msg == CURLMSG_DONE)
                code = message->data.result;
        }
        curl_multi_remove_handle(multi, easy);
    }
    curl_multi_cleanup(multi);
    return code;
}

static CURLcode transport_http_headers(CURL *easy, struct page *page)
{
    enum { max_headers = 64 * 1024 };
    char *lines = malloc(max_headers);
    if (!lines)
        return CURLE_OUT_OF_MEMORY;
    size_t used = 0;
    struct curl_header *header = NULL;
    while ((header = curl_easy_nextheader(easy, CURLH_HEADER, -1, header))) {
        /* libcurl already decoded the body. Raw lengths and encodings would
         * describe a different byte stream. Cookie storage lives in CURLSH. */
        if (!strcasecmp(header->name, "Content-Length") ||
            !strcasecmp(header->name, "Content-Encoding") ||
            !strcasecmp(header->name, "Transfer-Encoding") ||
            !strcasecmp(header->name, "Set-Cookie") ||
            !strcasecmp(header->name, "Set-Cookie2"))
            continue;
        const int length = snprintf(lines + used, max_headers - used,
                                    "%s: %s\n", header->name, header->value);
        if (length < 0 || (size_t)length >= max_headers - used) {
            free(lines);
            return CURLE_FILESIZE_EXCEEDED;
        }
        used += (size_t)length;
    }
    lines[used] = 0;
    page->response_headers = lines;
    return CURLE_OK;
}

int transport_fetch_http(const char *url, const char *ca_file, const char *referer,
    const char *post, const char *const *headers, const atomic_bool *cancel,
    atomic_size_t *downloaded, struct page *page, char **location,
    char *error, size_t error_size)
{
    *page = (struct page){0};
    *location = NULL;
    char details[CURL_ERROR_SIZE] = {0};
    struct response_body response = { .page = page, .limit = MAX_BODY, .downloaded = downloaded };
    struct curl_slist *fields = NULL;
    CURL *easy = curl_easy_init();
    CURLcode code = easy ? configure_easy(easy, url, ca_file, REQUEST_PAGE,
                                          page, &response, details, &fields) : CURLE_FAILED_INIT;
    for (size_t i = 0; code == CURLE_OK && headers && headers[i]; ++i) {
        struct curl_slist *entry = curl_slist_append(fields, headers[i]);
        if (entry)
            fields = entry;
        else
            code = CURLE_OUT_OF_MEMORY;
    }
#define HTTP_OPTION(key, value) do { \
    if (code == CURLE_OK) code = curl_easy_setopt(easy, key, value); \
} while (0)
    HTTP_OPTION(CURLOPT_HTTPHEADER, fields);
    HTTP_OPTION(CURLOPT_FOLLOWLOCATION, 0L);
    HTTP_OPTION(CURLOPT_CONNECTTIMEOUT_MS, (long)TRANSPORT_HTTP_TIMEOUT_MS);
    HTTP_OPTION(CURLOPT_TIMEOUT_MS, (long)TRANSPORT_HTTP_TIMEOUT_MS);
    HTTP_OPTION(CURLOPT_NOSIGNAL, 1L);
    HTTP_OPTION(CURLOPT_MAXFILESIZE_LARGE, (curl_off_t)MAX_BODY);
    HTTP_OPTION(CURLOPT_XFERINFOFUNCTION, web_request_progress);
    HTTP_OPTION(CURLOPT_XFERINFODATA, cancel);
    HTTP_OPTION(CURLOPT_NOPROGRESS, 0L);
    if (referer)
        HTTP_OPTION(CURLOPT_REFERER, referer);
    if (post)
        HTTP_OPTION(CURLOPT_POSTFIELDS, post);
#undef HTTP_OPTION

    if (code == CURLE_OK)
        code = atomic_load_explicit(cancel, memory_order_relaxed)
            ? CURLE_ABORTED_BY_CALLBACK : transport_multi_fetch(easy, cancel);
    if (code == CURLE_OK)
        code = curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &page->status);
    if (code == CURLE_OK)
        code = curl_easy_getinfo(easy, CURLINFO_HTTP_VERSION, &page->http_version);
    if (code == CURLE_OK)
        code = transport_http_headers(easy, page);
    if (code == CURLE_OK) {
        char *redirect = NULL;
        code = curl_easy_getinfo(easy, CURLINFO_REDIRECT_URL, &redirect);
        if (code == CURLE_OK && redirect) {
            if (strncasecmp(redirect, "http://", 7) && strncasecmp(redirect, "https://", 8))
                code = CURLE_UNSUPPORTED_PROTOCOL;
            else if (!(*location = strdup(redirect)))
                code = CURLE_OUT_OF_MEMORY;
        }
    }

    curl_easy_cleanup(easy);
    curl_slist_free_all(fields);
    if (code != CURLE_OK) {
        snprintf(error, error_size, "curl %d: %s", (int)code,
                 response.failure ? response.failure : (*details ? details : curl_easy_strerror(code)));
        free_page(page);
    }
    return code;
}

static CURLcode fetch(const char *url, const char *ca_file, const char *referer, enum request_kind kind,
                      struct page *page, char *error, size_t error_size, atomic_size_t *downloaded)
{
    return fetch_request(url, ca_file, referer, kind, NULL, page, error, error_size, downloaded, NULL, 0, 0);
}

int transport_web_request(const char *url, const char *ca_file,
                          const struct web_request *request, struct page *page,
                          char *error, size_t error_size)
{
    enum { BODY_LIMIT = 256 * 1024, FIELD_LIMIT = 64 };
    *page = (struct page){0};
    if (!url || !request || request->method < WEB_REQUEST_GET ||
        request->method > WEB_REQUEST_POST_MULTIPART ||
        request->body_size > BODY_LIMIT || (request->body_size && !request->body) ||
        (request->method != WEB_REQUEST_POST_URLENCODED && request->body_size) ||
        (request->method != WEB_REQUEST_POST_MULTIPART && request->field_count) ||
        request->field_count > FIELD_LIMIT || (request->field_count && !request->fields) ||
        (strncasecmp(url, "http://", 7) && strncasecmp(url, "https://", 8)) ||
        !same_origin(url, url) || request->credentials < WEB_CREDENTIALS_SAME_ORIGIN ||
        request->credentials > WEB_CREDENTIALS_INCLUDE) {
        snprintf(error, error_size, "Invalid web request or origin");
        return 1;
    }
    if (request->script_origin) {
        char origin[512];
        if (!serialize_origin(request->script_origin, origin, sizeof(origin)) ||
            (!strncmp(origin, "https://", 8) && strncasecmp(url, "https://", 8)) ||
            (!same_origin(request->script_origin, url) &&
             request->method == WEB_REQUEST_POST_MULTIPART)) {
            snprintf(error, error_size, "Unsupported cross-origin request");
            return 1;
        }
    }
    size_t remaining = BODY_LIMIT;
    for (size_t i = 0; i < request->field_count; ++i) {
        const struct web_form_field *field = &request->fields[i];
        const size_t name_size = field->name ? strnlen(field->name, 1025) : 0;
        if (!name_size || name_size > 1024 || strpbrk(field->name, "\r\n") ||
            name_size > remaining || field->size > remaining - name_size ||
            (field->size && !field->value)) {
            snprintf(error, error_size, "Invalid multipart field");
            return 1;
        }
        remaining -= name_size + field->size;
    }
    if (!request->script_origin)
        return fetch_request(url, ca_file, NULL, REQUEST_PAGE, request,
                             page, error, error_size, NULL, NULL, 0, 0) != CURLE_OK;

    char target[512];
    if (strlen(url) >= sizeof(target)) {
        snprintf(error, error_size, "Request URL too long");
        return 1;
    }
    strcpy(target, url);
    struct web_request current = *request;
    char headers_without_body[4097] = {0};
    const unsigned long long started = gate_now_ms();
    for (unsigned hop = 0; hop <= 8; ++hop) {
        unsigned long long elapsed = gate_now_ms() - started;
        if (elapsed >= 30000 || (current.cancel && atomic_load(current.cancel))) {
            snprintf(error, error_size, "Request timed out or canceled");
            return 1;
        }
        char redirect[sizeof(target)] = {0};
        if (fetch_request(target, ca_file, NULL, REQUEST_PAGE, &current, page, error,
                          error_size, NULL, redirect, sizeof(redirect), (long)(30000 - elapsed)) != CURLE_OK)
            return 1;
        const long status = page->status;
        if (!redirect[0] || (status != 301 && status != 302 && status != 303 && status != 307 && status != 308))
            return 0;
        free_page(page);
        // Keep the entire chain within its first origin. This avoids
        // forwarding authorization, cookies, or a preserved POST to another host.
        if (hop == 8 || !same_origin(target, redirect)) {
            snprintf(error, error_size, "Redirect crossed origin or exceeded hop limit");
            return 1;
        }
        if (current.method != WEB_REQUEST_GET && (status == 301 || status == 302 || status == 303)) {
            current.method = WEB_REQUEST_GET;
            current.body = NULL;
            current.body_size = 0;
            current.fields = NULL;
            current.field_count = 0;
            // Keep unrelated headers, but remove headers describing the discarded body.
            size_t used = 0;
            for (const char *line = current.headers; line && *line;) {
                size_t n = strcspn(line, "\n");
                if (!(n >= 8 && !strncasecmp(line, "content-", 8))) {
                    memcpy(headers_without_body + used, line, n);
                    used += n;
                    if (line[n] == '\n')
                        headers_without_body[used++] = '\n';
                }
                line += n + (line[n] == '\n');
            }
            headers_without_body[used] = 0;
            current.headers = headers_without_body;
        }
        strcpy(target, redirect);
    }
    return 1;
}

int fetch_page(const char *url, const char *ca_file, struct page *page, char *error, size_t error_size)
{
    return fetch(url, ca_file, NULL, REQUEST_PAGE, page, error, error_size, NULL) != CURLE_OK;
}

static bool add_www(const char *url, char *out, size_t capacity)
{
    CURLU *handle = curl_url();
    char *host = NULL, *expanded = NULL, *port = NULL;
    bool ok = false;

    if (handle && curl_url_set(handle, CURLUPART_URL, url, CURLU_DISALLOW_USER) == CURLUE_OK &&
        curl_url_get(handle, CURLUPART_HOST, &host, 0) == CURLUE_OK &&
        curl_url_get(handle, CURLUPART_PORT, &port, 0) == CURLUE_NO_PORT &&
        strncasecmp(host, "www.", 4) != 0) {
        const char *suffix = strrchr(host, '.');
        char with_www[512];
        int length = snprintf(with_www, sizeof(with_www), "www.%s", host);
        if (suffix && suffix[1] && isalpha((unsigned char)suffix[1]) &&
            length > 0 && (size_t)length < sizeof(with_www) &&
            curl_url_set(handle, CURLUPART_HOST, with_www, 0) == CURLUE_OK &&
            curl_url_get(handle, CURLUPART_URL, &expanded, 0) == CURLUE_OK &&
            strlen(expanded) < capacity) {
            strcpy(out, expanded);
            ok = true;
        }
    }

    curl_free(port);
    curl_free(host);
    curl_free(expanded);
    if (handle)
        curl_url_cleanup(handle);
    return ok;
}

int fetch_browser_page(char *url, size_t url_capacity, bool try_www, const char *ca_file,
                       struct page *page, char *error, size_t error_size, atomic_size_t *downloaded)
{
    CURLcode status = fetch(url, ca_file, NULL, REQUEST_BROWSER, page, error, error_size, downloaded);
    char alternate[512];
    if (status == CURLE_COULDNT_RESOLVE_HOST && try_www &&
        add_www(url, alternate, sizeof(alternate)) && strlen(alternate) < url_capacity) {
        status = fetch(alternate, ca_file, NULL, REQUEST_BROWSER, page, error, error_size, downloaded);
        if (status == CURLE_OK)
            strcpy(url, alternate);
    }
    return status != CURLE_OK;
}

int fetch_ca_bundle(const char *bootstrap_ca, struct page *page, char *error, size_t error_size)
{
    return fetch("https://curl.se/ca/cacert.pem", bootstrap_ca, NULL, REQUEST_CA, page, error, error_size, NULL) != CURLE_OK;
}

/* Copy a URL string, percent-encoding bytes that libcurl refuses to parse
 * (spaces, control characters, raw non-ASCII) while keeping existing escapes. */
static void url_sanitize(const char *input, char *output, size_t capacity)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t written = 0;
    if (!capacity)
        return;
    for (const unsigned char *p = (const unsigned char *)input; *p; ++p) {
        unsigned char c = *p;
        bool encode = c <= 0x20 || c >= 0x7F || c == '"' || c == '<' || c == '>' ||
                      c == '^' || c == '`' || c == '{' || c == '|' || c == '}';
        if (encode) {
            if (written + 3 >= capacity)
                break;
            output[written++] = '%';
            output[written++] = hex[c >> 4];
            output[written++] = hex[c & 15];
        } else {
            if (written + 1 >= capacity)
                break;
            output[written++] = (char)c;
        }
    }
    output[written] = 0;
}

static int parse_page_url(const char *base, const char *href, char *url, size_t length)
{
    CURLU *handle = curl_url();
    char *scheme = NULL;
    char *resolved = NULL;
    char safe_base[BROWSER_URL_BYTES];
    char safe_href[BROWSER_URL_BYTES];
    /* Some forums (vBulletin on pspx.ru) put raw spaces and Cyrillic bytes in
     * image links.  curl_url_set rejects those, so percent-encode them first. */
    const char *base_text = base;
    if (base && *base) {
        url_sanitize(base, safe_base, sizeof(safe_base));
        base_text = safe_base;
    }
    url_sanitize(href, safe_href, sizeof(safe_href));
    if (!safe_href[0])
        return 1;
    int success = handle &&
        (!base_text || (*base_text &&
                   curl_url_set(handle, CURLUPART_URL, base_text, CURLU_DISALLOW_USER) == CURLUE_OK)) &&
        curl_url_set(handle, CURLUPART_URL, safe_href,
                     CURLU_DISALLOW_USER | (base ? 0 : CURLU_DEFAULT_SCHEME)) == CURLUE_OK &&
        curl_url_get(handle, CURLUPART_SCHEME, &scheme, 0) == CURLUE_OK &&
        (!strcmp(scheme, "http") || !strcmp(scheme, "https")) &&
        curl_url_get(handle, CURLUPART_URL, &resolved, 0) == CURLUE_OK &&
        strlen(resolved) < length;
    if (success)
        strcpy(url, resolved);
    curl_free(scheme);
    curl_free(resolved);
    if (handle)
        curl_url_cleanup(handle);
    return success ? 0 : 1;
}

int normalize_page_url(const char *input, char *url, size_t length)
{
    return parse_page_url(NULL, input, url, length);
}

int resolve_page_link(const char *base, const char *href, char *url, size_t length)
{
    return parse_page_url(base, href, url, length);
}

static bool same_origin(const char *document, const char *resource)
{
    CURLU *left = curl_url(), *right = curl_url();
    bool matches = left && right &&
        curl_url_set(left, CURLUPART_URL, document, CURLU_DISALLOW_USER) == CURLUE_OK &&
        curl_url_set(right, CURLUPART_URL, resource, CURLU_DISALLOW_USER) == CURLUE_OK;
    const CURLUPart parts[] = {CURLUPART_SCHEME, CURLUPART_HOST, CURLUPART_PORT};
    for (size_t i = 0; matches && i < sizeof(parts) / sizeof(*parts); ++i) {
        char *a = NULL, *b = NULL;
        matches = curl_url_get(left, parts[i], &a, CURLU_DEFAULT_PORT) == CURLUE_OK &&
                  curl_url_get(right, parts[i], &b, CURLU_DEFAULT_PORT) == CURLUE_OK &&
                  !strcasecmp(a, b);
        curl_free(a);
        curl_free(b);
    }
    if (left)
        curl_url_cleanup(left);
    if (right)
        curl_url_cleanup(right);
    return matches;
}

enum resource_kind { RESOURCE_STYLE, RESOURCE_SCRIPT, RESOURCE_IMAGE };

static bool sniff_image(const char *data, size_t size)
{
    if (!data || size < 4)
        return false;
    static const unsigned char png[] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
    static const unsigned char jpeg[] = {255, 216, 255};
    if (size >= sizeof(png) && !memcmp(data, png, sizeof(png)))
        return true;
    if (!memcmp(data, jpeg, sizeof(jpeg)))
        return true;
    if (size >= 6 && (!memcmp(data, "GIF87a", 6) || !memcmp(data, "GIF89a", 6)))
        return true;
    if (size >= 12 && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WEBP", 4))
        return true;
    if (size >= 5) {
        size_t i = size >= 3 && !memcmp(data, "\xef\xbb\xbf", 3) ? 3 : 0;
        while (i < size && isspace((unsigned char)data[i]))
            ++i;
        if (size - i >= 4 && !memcmp(data + i, "<svg", 4))
            return true;
    }
    return false;
}

static bool looks_like_css(const char *data, size_t size)
{
    if (!data || size < 2)
        return false;
    bool brace = false;
    for (size_t i = 0; i < size && i < 4096; ++i)
        if (data[i] == '{') {
            brace = true;
            break;
        }
    return brace;
}

static bool looks_like_script(const char *data, size_t size)
{
    return data && size > 0;
}

static bool mime_supported(const char *mime, enum resource_kind kind)
{
    if (kind == RESOURCE_STYLE)
        return !strcasecmp(mime, "text/css");
    if (kind == RESOURCE_SCRIPT)
        return !strcasecmp(mime, "text/javascript") || !strcasecmp(mime, "application/javascript") ||
               !strcasecmp(mime, "application/x-javascript") || !strcasecmp(mime, "text/ecmascript");
    return !strcasecmp(mime, "image/png") || !strcasecmp(mime, "image/jpeg") ||
           !strcasecmp(mime, "image/jpg") || !strcasecmp(mime, "image/webp") ||
           !strcasecmp(mime, "image/gif") || !strcasecmp(mime, "image/svg+xml");
}

static bool resource_supported(enum resource_kind kind, const char *mime, const char *url,
                               const char *body, size_t size)
{
    if (mime_supported(mime, kind))
        return true;
    bool generic = !mime[0] || !strcasecmp(mime, "application/octet-stream") ||
                   !strcasecmp(mime, "binary/octet-stream");
    if (kind == RESOURCE_IMAGE)
        return sniff_image(body, size);
    if (kind == RESOURCE_STYLE) {
        const char *path = strchr(url, '?');
        size_t length = path ? (size_t)(path - url) : strlen(url);
        bool css_url = length >= 4 && !strncasecmp(url + length - 4, ".css", 4);
        return generic && (css_url || looks_like_css(body, size));
    }
    if (kind == RESOURCE_SCRIPT) {
        const char *path = strchr(url, '?');
        size_t length = path ? (size_t)(path - url) : strlen(url);
        bool js_url = length >= 3 && !strncasecmp(url + length - 3, ".js", 3);
        return js_url && generic && looks_like_script(body, size);
    }
    return false;
}

static char *fetch_resource(const char *document, const char *href, const char *ca_file,
                            size_t *size, enum resource_kind kind, long timeout_ms)
{
    char url[BROWSER_URL_BYTES], error[256];
    struct page resource;
    *size = 0;
    if (resolve_page_link(document, href, url, sizeof(url)))
        return NULL;
    if (kind == RESOURCE_SCRIPT && !same_origin(document, url))
        return NULL;
    char *cached = cache_lookup(url, size);
    if (cached)
        return cached;
    if (timeout_ms < 0 || block_contains(url))
        return NULL;
    enum request_kind request = kind == RESOURCE_STYLE ? REQUEST_CSS :
                                kind == RESOURCE_IMAGE ? REQUEST_IMAGE : REQUEST_RESOURCE;
    if (fetch_request(url, ca_file, document, request, NULL, &resource, error, sizeof(error),
                      NULL, NULL, 0, timeout_ms) != CURLE_OK)
        return NULL;
    if (kind == RESOURCE_SCRIPT && resource.effective_url[0] &&
        !same_origin(document, resource.effective_url)) {
        free_page(&resource);
        return NULL;
    }
    if (resource.status != 200 ||
        !resource_supported(kind, resource.media_type, url, resource.body, resource.size)) {
        free_page(&resource);
        block_add(url);
        return NULL;
    }
    if (kind != RESOURCE_IMAGE && resource.body && resource.size) {
        size_t converted = 0;
        char charset[32] = "";
        char *utf8 = charset_convert_to_utf8(resource.body, resource.size,
                                             resource.media_type, &converted,
                                             charset, sizeof(charset));
        if (utf8) {
            free(resource.body);
            resource.body = utf8;
            resource.size = converted;
        }
    }
    *size = resource.size;
    cache_store(url, resource.body, resource.size);
    return resource.body;
}

char *fetch_layout_resource(const char *document, const char *href, const char *ca_file,
                            size_t *size, bool image, long timeout_ms)
{
    return fetch_resource(document, href, ca_file, size, image ? RESOURCE_IMAGE : RESOURCE_STYLE, timeout_ms);
}

/* A12: документ вложенного <iframe> — обычная HTTP(S)-страница (HTML), а не
 * CSS/картинка: без MIME-фильтра ресурсов, зато с конечным URL и статусом для
 * строки iframe: …; таймаут — тот же, что у ресурсов раскладки. */
char *fetch_layout_frame(const char *document, const char *href, const char *ca_file,
                         size_t *size, char *final_url, size_t final_capacity,
                         long *status_out, long timeout_ms)
{
    char url[BROWSER_URL_BYTES], error[256];
    struct page frame;
    *size = 0;
    if (final_url && final_capacity)
        final_url[0] = 0;
    if (status_out)
        *status_out = 0;
    if (resolve_page_link(document, href, url, sizeof(url)))
        return NULL;
    if (timeout_ms < 0 || block_contains(url))
        return NULL;
    if (fetch_request(url, ca_file, document, REQUEST_PAGE, NULL, &frame, error, sizeof(error),
                      NULL, NULL, 0, timeout_ms) != CURLE_OK)
        return NULL;
    if (status_out)
        *status_out = frame.status;
    if (final_url && final_capacity)
        snprintf(final_url, final_capacity, "%s",
                 frame.effective_url[0] ? frame.effective_url : url);
    if (frame.status != 200 || !frame.body || !frame.size) {
        free_page(&frame);
        return NULL;
    }
    const char *mime = frame.media_type;
    const bool html = !mime[0] || !strncasecmp(mime, "text/html", 9) ||
                      !strcasecmp(mime, "application/xhtml+xml") || !strcasecmp(mime, "text/plain");
    if (!html) {
        free_page(&frame);
        return NULL;
    }
    size_t converted = 0;
    char charset[32] = "";
    char *utf8 = charset_convert_to_utf8(frame.body, frame.size, frame.media_type,
                                         &converted, charset, sizeof(charset));
    if (utf8) {
        free(frame.body);
        frame.body = utf8;
        frame.size = converted;
    }
    *size = frame.size;
    char *body = frame.body;
    frame.body = NULL;
    free_page(&frame);
    return body;
}

char *fetch_stylesheet(const char *document, const char *href, const char *ca_file, size_t *size)
{
    return fetch_resource(document, href, ca_file, size, RESOURCE_STYLE, 0);
}

char *fetch_module_source(const char *document, const char *url, const char *ca_file,
                          size_t *size, long timeout_ms, char *final_url, size_t final_capacity)
{
    *size = 0;
    char origin[BROWSER_URL_BYTES], target[BROWSER_URL_BYTES], error[128];
    if (timeout_ms <= 0 || !serialize_origin(document, origin, sizeof(origin)) ||
        strlen(url) >= sizeof(target) ||
        (!strncmp(origin, "https://", 8) && strncasecmp(url, "https://", 8)))
        return NULL;
    strcpy(target, url);
    const struct web_request request = {
        .method = WEB_REQUEST_GET,
        .credentials = WEB_CREDENTIALS_SAME_ORIGIN,
        .script_origin = document
    };
    const uint64_t started = gate_now_ms();
    enum { MODULE_REDIRECTS = 4 };
    for (unsigned hop = 0; hop <= MODULE_REDIRECTS; ++hop) {
        const uint64_t elapsed = gate_now_ms() - started;
        if (elapsed >= (uint64_t)timeout_ms)
            return NULL;
        char redirect[BROWSER_URL_BYTES] = "";
        struct page page;
        if (fetch_request(target, ca_file, NULL, REQUEST_MODULE, &request, &page, error, sizeof(error),
                          NULL, redirect, sizeof(redirect), timeout_ms - (long)elapsed) != CURLE_OK)
            return NULL;
        if (page.status == 301 || page.status == 302 || page.status == 303 ||
            page.status == 307 || page.status == 308) {
            free_page(&page);
            if (hop == MODULE_REDIRECTS || !redirect[0] || !same_origin(target, redirect))
                return NULL;
            strcpy(target, redirect);
            continue;
        }
        const bool javascript = !strcasecmp(page.media_type, "text/javascript") ||
                                !strcasecmp(page.media_type, "application/javascript") ||
                                !strcasecmp(page.media_type, "application/ecmascript") ||
                                !strcasecmp(page.media_type, "text/ecmascript");
        if (page.status < 200 || page.status >= 300 || !javascript) {
            free_page(&page);
            return NULL;
        }
        const char *resolved = page.effective_url[0] ? page.effective_url : target;
        if (strlen(resolved) >= final_capacity) {
            free_page(&page);
            return NULL;
        }
        strcpy(final_url, resolved);
        char *source = page.body;
        *size = page.size;
        page.body = NULL;
        free_page(&page);
        return source;
    }
    return NULL;
}

char *fetch_script(const char *document, const char *href, const char *ca_file, size_t *size)
{
    return fetch_resource(document, href, ca_file, size, RESOURCE_SCRIPT, 0);
}

char *fetch_layout_image(const char *document, const char *href, const char *ca_file, size_t *size)
{
    return fetch_resource(document, href, ca_file, size, RESOURCE_IMAGE, 0);
}

/* Warm the cache for the most promising images before litehtml asks for them.
 * They are fetched in parallel with curl_multi, but the layout itself stays
 * synchronous: every load_image() call then hits the RAM cache. */
struct prefetch_item {
    CURL *easy;
    struct page page;
    struct response_body response;
    struct curl_slist *headers;
    char url[BROWSER_URL_BYTES];
    char details[CURL_ERROR_SIZE];
    CURLcode result;
    bool ok;
};

void transport_prefetch(const char *document, const char *ca_file, const char *const *urls, unsigned count)
{
    /* 6 с оказались вредными: если пара CDN-хостов молчит, весь бюджет
     * выедается впустую (на Wikipedia: 6,4 с и 5 картинок из 28), а раскладка
     * всё равно качает недостающее сама. 2 с согревают быстрые попадания,
     * а остальное время остаётся первому кадру. */
    enum { PREFETCH_LIMIT = 8, PREFETCH_DEADLINE_MS = 2000 };
    if (!document || !urls || !count)
        return;
    pthread_mutex_lock(&cache_lock);
    prefetch_stored = prefetch_incomplete = prefetch_http_bad = prefetch_body_bad = 0;
    pthread_mutex_unlock(&cache_lock);
    unsigned long long started = 0;
    {
        struct timespec now;
        if (clock_gettime(CLOCK_MONOTONIC, &now) == 0)
            started = (unsigned long long)now.tv_sec * 1000 + (unsigned long long)now.tv_nsec / 1000000;
    }
    /* Fetch every unique URL in batches of 8 so that pages with 60+ images
     * (vBulletin) fill the RAM cache before litehtml starts layout. */
    for (unsigned offset = 0; offset < count; offset += PREFETCH_LIMIT) {
        unsigned batch = count - offset;
        if (batch > PREFETCH_LIMIT)
            batch = PREFETCH_LIMIT;
        struct timespec clock_now;
        if (started && clock_gettime(CLOCK_MONOTONIC, &clock_now) == 0) {
            unsigned long long now = (unsigned long long)clock_now.tv_sec * 1000 +
                                     (unsigned long long)clock_now.tv_nsec / 1000000;
            if (now - started >= PREFETCH_DEADLINE_MS)
                break;
        }
        CURLM *multi = curl_multi_init();
        if (!multi)
            break;
        struct prefetch_item items[PREFETCH_LIMIT];
        memset(items, 0, sizeof(items));
        unsigned active = 0;
        for (unsigned i = 0; i < batch; ++i) {
            struct prefetch_item *item = &items[active];
            if (resolve_page_link(document, urls[offset + i], item->url, sizeof(item->url)))
                continue;
            if (cache_contains(item->url) || block_contains(item->url))
                continue;
            CURL *easy = curl_easy_init();
            if (!easy)
                continue;
            item->easy = easy;
            item->response.page = &item->page;
            item->response.limit = 4 * 1024 * 1024;
            item->response.allow_video_file = false;
            item->response.downloaded = NULL;
            CURLcode status = configure_easy(easy, item->url, ca_file, REQUEST_IMAGE, &item->page,
                                             &item->response, item->details, &item->headers);
            if (status != CURLE_OK) {
                curl_easy_cleanup(easy);
                item->easy = NULL;
                curl_slist_free_all(item->headers);
                item->headers = NULL;
                continue;
            }
            curl_easy_setopt(easy, CURLOPT_REFERER, document);
            if (curl_multi_add_handle(multi, easy) != CURLM_OK) {
                curl_easy_cleanup(easy);
                item->easy = NULL;
                curl_slist_free_all(item->headers);
                item->headers = NULL;
                continue;
            }
            ++active;
        }
        if (!active) {
            curl_multi_cleanup(multi);
            continue;
        }

        int running = 0;
        curl_multi_perform(multi, &running);
        /* Wait until the batch really finishes or the page deadline hits.
         * The old fixed 3 s budget abandoned slow transfers: the cache stayed
         * empty and layout then re-fetched everything synchronously. */
        while (running) {
            struct timespec wait_now;
            if (started && clock_gettime(CLOCK_MONOTONIC, &wait_now) == 0) {
                unsigned long long now = (unsigned long long)wait_now.tv_sec * 1000 +
                                         (unsigned long long)wait_now.tv_nsec / 1000000;
                if (now - started >= PREFETCH_DEADLINE_MS)
                    break;
            }
            int descriptors = 0;
            if (curl_multi_poll(multi, NULL, 0, 200, &descriptors) != CURLM_OK)
                break;
            curl_multi_perform(multi, &running);
        }

        int remaining = 0;
        CURLMsg *message;
        while ((message = curl_multi_info_read(multi, &remaining))) {
            if (message->msg != CURLMSG_DONE)
                continue;
            for (unsigned i = 0; i < active; ++i)
                if (items[i].easy == message->easy_handle) {
                    items[i].result = message->data.result;
                    items[i].ok = true;
                    break;
                }
        }

        for (unsigned i = 0; i < active; ++i) {
            struct prefetch_item *item = &items[i];
            if (!item->easy)
                continue;
            long code = 0;
            curl_easy_getinfo(item->easy, CURLINFO_RESPONSE_CODE, &code);
            bool usable = item->ok && item->result == CURLE_OK && code == 200 && item->page.body &&
                          item->page.size && sniff_image(item->page.body, item->page.size);
            if (usable) {
                cache_store(item->url, item->page.body, item->page.size);
                ++prefetch_stored;
            } else if (!item->ok || item->result != CURLE_OK) {
                /* Timeout or connection trouble: retrying is still worth it,
                 * so this is deliberately not added to the block list. */
                ++prefetch_incomplete;
            } else if (code != 200) {
                block_add(item->url);
                ++prefetch_http_bad;
            } else {
                block_add(item->url);
                ++prefetch_body_bad;
            }
            free_page(&item->page);
            curl_multi_remove_handle(multi, item->easy);
            curl_easy_cleanup(item->easy);
            curl_slist_free_all(item->headers);
        }
        curl_multi_cleanup(multi);
    }
}

void transport_prefetch_report(unsigned *stored, unsigned *incomplete,
                               unsigned *http_bad, unsigned *body_bad)
{
    pthread_mutex_lock(&cache_lock);
    if (stored)
        *stored = prefetch_stored;
    if (incomplete)
        *incomplete = prefetch_incomplete;
    if (http_bad)
        *http_bad = prefetch_http_bad;
    if (body_bad)
        *body_bad = prefetch_body_bad;
    pthread_mutex_unlock(&cache_lock);
}

/* --- Анти-бот страницы, которым нужен JavaScript ------------------------- */

static int gate_post(const char *url, const char *ca_file, const char *referer, const char *body,
                     enum request_kind kind, struct page *page, char *details, size_t details_size)
{
    struct response_body response;
    struct curl_slist *headers = NULL;
    CURL *curl = curl_easy_init();
    if (!curl || details_size < CURL_ERROR_SIZE)
        return 1;
    memset(page, 0, sizeof(*page));
    memset(details, 0, details_size);
    response.page = page;
    response.limit = 256 * 1024;
    response.allow_video_file = false;
    response.downloaded = NULL;
    CURLcode status = configure_easy(curl, url, ca_file, kind, page, &response, details, &headers);
    if (status == CURLE_OK) {
        curl_easy_setopt(curl, CURLOPT_REFERER, referer);
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body ? body : "");
        status = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &page->status);
    }
    if (headers)
        curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return status == CURLE_OK && page->status == 200 && page->body && page->size ? 0 : 1;
}

/* Проходит pspx-подобную «Security Check»: POST /_gate_init -> подбор nonce под
 * sha256(token:nonce) -> POST /_gate_challenge.  После 0 страница пригодна для
 * повторного запроса. */
int transport_gate_solve(const char *url, const char *ca_file, char *error, size_t error_size)
{
    enum { GATE_MIN_DELAY_MS = 5200 };
    char origin[BROWSER_URL_BYTES], endpoint[BROWSER_URL_BYTES];
    char body[GATE_FIELD_MAX * 3];
    char details[CURL_ERROR_SIZE];
    char token[GATE_FIELD_MAX] = "", ts_value[GATE_FIELD_MAX] = "", nonce[24] = "";
    struct page init, answer;
    error[0] = 0;
    if (!url || gate_origin(url, origin, sizeof(origin))) {
        snprintf(error, error_size, "Bad gate address.");
        return 1;
    }
    unsigned long long started = gate_now_ms();
    snprintf(endpoint, sizeof(endpoint), "%s/_gate_init", origin);
    if (gate_post(endpoint, ca_file, url, NULL, REQUEST_GATE_INIT, &init,
                  details, sizeof(details))) {
        snprintf(error, error_size, "gate init: %s", details[0] ? details : "no answer");
        free_page(&init);
        return 1;
    }
    if (!gate_json_text(init.body, init.size, "token", token, sizeof(token)) ||
        !gate_json_text(init.body, init.size, "ts", ts_value, sizeof(ts_value))) {
        snprintf(error, error_size, "gate init: no token/ts in %zu bytes", init.size);
        free_page(&init);
        return 1;
    }
    free_page(&init);
    if (!gate_find_nonce(token, nonce, sizeof(nonce))) {
        snprintf(error, error_size, "gate: proof of work not solved");
        return 1;
    }
    /* Страница ждёт не менее minDelay между init и challenge. */
    if (gate_now_ms() - started < GATE_MIN_DELAY_MS)
        gate_pause_ms(GATE_MIN_DELAY_MS - (gate_now_ms() - started));
    snprintf(body, sizeof(body), "token=%s&ts=%s&nonce=%s", token, ts_value, nonce);
    snprintf(endpoint, sizeof(endpoint), "%s/_gate_challenge", origin);
    if (gate_post(endpoint, ca_file, url, body, REQUEST_GATE_CHALLENGE, &answer,
                  details, sizeof(details))) {
        snprintf(error, error_size, "gate challenge: HTTP %ld", answer.status);
        free_page(&answer);
        return 1;
    }
    free_page(&answer);
    return 0;
}

static bool append_form_component(char **out, const char *end, const char *text, char delimiter)
{
    static const char hex[] = "0123456789ABCDEF";
    while (*text) {
        unsigned char c = (unsigned char)*text++;
        bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                     (c >= '0' && c <= '9') || c == '*' || c == '-' || c == '.' || c == '_';
        if (end - *out < (plain || c == ' ' ? 1 : 3))
            return false;
        if (plain || c == ' ') {
            *(*out)++ = plain ? (char)c : '+';
        } else {
            *(*out)++ = '%';
            *(*out)++ = hex[c >> 4];
            *(*out)++ = hex[c & 15];
        }
    }
    if (*out == end)
        return false;
    *(*out)++ = delimiter;
    return true;
}

int browser_form_url(const char *document, const char *base, const struct browser_form *form,
                     const char *value, char *url, size_t capacity)
{
    char request[BROWSER_URL_BYTES], origin[BROWSER_URL_BYTES];
    if (!form->name[0] || !*value || form->hidden_count > FORM_HIDDEN_LIMIT ||
        normalize_page_url(document, origin, sizeof(origin)))
        return 1;
    if (form->action[0]) {
        char base_url[BROWSER_URL_BYTES];
        if (!base[0] || resolve_page_link(origin, base, base_url, sizeof(base_url)))
            strcpy(base_url, origin);
        if (resolve_page_link(base_url, form->action, request, sizeof(request)))
            return 1;
    } else {
        strcpy(request, origin);
    }

    size_t prefix = strcspn(request, "?#");
    char *next = request + prefix;
    const char *end = request + sizeof(request);
    if (end - next < 2)
        return 1;
    *next++ = '?';
    if (!append_form_component(&next, end, form->name, '=') ||
        !append_form_component(&next, end, value, '&'))
        return 1;
    for (size_t i = 0; i < form->hidden_count; ++i) {
        const struct form_field *field = &form->hidden[i];
        if (!append_form_component(&next, end, field->name, '=') ||
            !append_form_component(&next, end, field->value, '&'))
            return 1;
    }
    *--next = 0;
    if ((size_t)(next - request) >= capacity)
        return 1;
    strcpy(url, request);
    return 0;
}

void free_page(struct page *page)
{
    if (page->video_file) {
        fclose(page->video_file);
        if (page->video_path[0])
            remove(page->video_path);
    }
    free(page->response_headers);
    free(page->body);
    *page = (struct page){0};
}
