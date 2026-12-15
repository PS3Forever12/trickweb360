/* SPDX-License-Identifier: GPL-2.0-only */
#include "storage.h"
#include "storage_device.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <curl/curl.h>

#ifdef __XSDK__
#include <xsdk/log.h>
#endif

/* A8: 2 МБ на origin, LRU по последнему обращению. */
enum {
    STORAGE_LIMIT = 2 * 1024 * 1024,
    STORAGE_ORIGIN = 256,
    STORAGE_PATH = 640,
    STORAGE_LOAD_LIMIT = 16 * 1024 * 1024
};

struct storage_item {
    char *key, *value;
    size_t bytes;
    unsigned long long used;
};

struct browser_storage {
    struct storage_item *items;
    size_t count, capacity, bytes;
    unsigned long long clock;
    char origin[STORAGE_ORIGIN];
    char path[STORAGE_PATH];
    bool persistent, disabled, dirty;
};

static void storage_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void storage_log(const char *format, ...)
{
    char line[512];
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

static unsigned long long storage_ms(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return 0;
    return (unsigned long long)time.tv_sec * 1000 + (unsigned long long)time.tv_nsec / 1000000;
}

static char *storage_strdup(const char *text, size_t length)
{
    char *copy = malloc(length + 1);
    if (!copy)
        return NULL;
    memcpy(copy, text, length);
    copy[length] = 0;
    return copy;
}

/* host[:port] в нижнем регистре; спецсимволы в имени файла заменяются на '_'. */
static void storage_origin(const char *address, char *origin, size_t capacity,
                           char *filename, size_t file_capacity)
{
    char host[STORAGE_ORIGIN] = "local";
    char port[16] = "";
    if (address && *address) {
        CURLU *url = curl_url();
        if (url) {
            char *found_host = NULL, *found_port = NULL;
            if (curl_url_set(url, CURLUPART_URL, address, 0) == CURLUE_OK &&
                curl_url_get(url, CURLUPART_HOST, &found_host, 0) == CURLUE_OK &&
                found_host && *found_host) {
                size_t used = 0;
                for (const char *at = found_host; *at && used + 1 < sizeof(host); ++at)
                    host[used++] = (char)tolower((unsigned char)*at);
                host[used] = 0;
                if (curl_url_get(url, CURLUPART_PORT, &found_port, 0) == CURLUE_OK &&
                    found_port && *found_port)
                    snprintf(port, sizeof(port), ":%s", found_port);
            }
            curl_free(found_host);
            curl_free(found_port);
            curl_url_cleanup(url);
        }
    }
    snprintf(origin, capacity, "%s%s", host, port);
    size_t used = 0;
    for (const char *at = origin; *at && used + 1 < file_capacity; ++at) {
        const unsigned char c = (unsigned char)*at;
        filename[used++] = (isalnum(c) || c == '.' || c == '-' || c == '_') ? (char)c : '_';
    }
    if (!used)
        filename[used++] = 'l';
    filename[used] = 0;
    const size_t left = file_capacity - used;
    if (left > 6)
        memcpy(filename + used, ".json", 6);
    else if (left)
        filename[used] = 0;
}

static bool storage_mkdir(const char *path)
{
    if (mkdir(path, 0777) == 0)
        return true;
    struct stat status;
    return stat(path, &status) == 0 && S_ISDIR(status.st_mode);
}

static void storage_free_item(struct storage_item *item)
{
    free(item->key);
    free(item->value);
}

static void storage_free_items(struct browser_storage *storage)
{
    for (size_t i = 0; i < storage->count; ++i)
        storage_free_item(&storage->items[i]);
    free(storage->items);
    storage->items = NULL;
    storage->count = storage->capacity = storage->bytes = 0;
}

static void storage_remove_at(struct browser_storage *storage, size_t index)
{
    storage->bytes -= storage->items[index].bytes;
    storage_free_item(&storage->items[index]);
    memmove(&storage->items[index], &storage->items[index + 1],
            (storage->count - index - 1) * sizeof(*storage->items));
    --storage->count;
}

static size_t storage_find(const struct browser_storage *storage, const char *key)
{
    for (size_t i = 0; i < storage->count; ++i)
        if (!strcmp(storage->items[i].key, key))
            return i;
    return (size_t)-1;
}

static size_t storage_lru(const struct browser_storage *storage, size_t skip)
{
    size_t result = (size_t)-1;
    unsigned long long oldest = 0;
    for (size_t i = 0; i < storage->count; ++i) {
        if (i == skip)
            continue;
        if (result == (size_t)-1 || storage->items[i].used < oldest) {
            result = i;
            oldest = storage->items[i].used;
        }
    }
    return result;
}

/* dirty=false — загрузка с диска: не помечать файл изменённым. */
static int storage_put(struct browser_storage *storage, const char *key, const char *value, bool dirty)
{
    if (storage->disabled)
        return 2;
    const size_t key_length = strlen(key), value_length = strlen(value);
    if (key_length + value_length > STORAGE_LIMIT)
        return 1;
    const size_t index = storage_find(storage, key);
    const size_t old_bytes = index == (size_t)-1 ? 0 : storage->items[index].bytes;
    const size_t needed = key_length + value_length;
    while (storage->bytes - old_bytes + needed > STORAGE_LIMIT) {
        const size_t victim = storage_lru(storage, index);
        if (victim == (size_t)-1)
            return 1;
        storage_remove_at(storage, victim);
    }
    char *new_key = storage_strdup(key, key_length);
    char *new_value = storage_strdup(value, value_length);
    if (!new_key || !new_value) {
        free(new_key);
        free(new_value);
        return 1;
    }
    if (index != (size_t)-1) {
        storage_free_item(&storage->items[index]);
        storage->items[index].key = new_key;
        storage->items[index].value = new_value;
        storage->items[index].bytes = needed;
        storage->items[index].used = ++storage->clock;
    } else {
        if (storage->count == storage->capacity) {
            const size_t capacity = storage->capacity ? storage->capacity * 2 : 16;
            struct storage_item *items = realloc(storage->items, capacity * sizeof(*items));
            if (!items) {
                free(new_key);
                free(new_value);
                return 1;
            }
            storage->items = items;
            storage->capacity = capacity;
        }
        struct storage_item *item = &storage->items[storage->count++];
        item->key = new_key;
        item->value = new_value;
        item->bytes = needed;
        item->used = ++storage->clock;
    }
    storage->bytes = storage->bytes - old_bytes + needed;
    if (dirty)
        storage->dirty = true;
    return 0;
}

/* --- JSON: файл {"version":1,"origin":"...","entries":[["k","v"],...]} --- */

static int storage_hex(unsigned char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static size_t storage_utf8(char *out, unsigned codepoint)
{
    if (codepoint < 0x80) {
        out[0] = (char)codepoint;
        return 1;
    }
    if (codepoint < 0x800) {
        out[0] = (char)(0xc0 | (codepoint >> 6));
        out[1] = (char)(0x80 | (codepoint & 0x3f));
        return 2;
    }
    if (codepoint < 0x10000) {
        out[0] = (char)(0xe0 | (codepoint >> 12));
        out[1] = (char)(0x80 | ((codepoint >> 6) & 0x3f));
        out[2] = (char)(0x80 | (codepoint & 0x3f));
        return 3;
    }
    out[0] = (char)(0xf0 | (codepoint >> 18));
    out[1] = (char)(0x80 | ((codepoint >> 12) & 0x3f));
    out[2] = (char)(0x80 | ((codepoint >> 6) & 0x3f));
    out[3] = (char)(0x80 | (codepoint & 0x3f));
    return 4;
}

static const char *storage_skip_space(const char *at, const char *end)
{
    while (at < end && (*at == ' ' || *at == '\t' || *at == '\r' || *at == '\n'))
        ++at;
    return at;
}

static bool storage_parse_string(const char **cursor, const char *end, char **out)
{
    const char *at = storage_skip_space(*cursor, end);
    if (at >= end || *at != '"')
        return false;
    ++at;
    size_t capacity = 64, used = 0;
    char *text = malloc(capacity);
    if (!text)
        return false;
    while (at < end) {
        const unsigned char c = (unsigned char)*at++;
        if (c == '"') {
            text[used] = 0;
            *cursor = at;
            *out = text;
            return true;
        }
        char decoded[4];
        size_t decoded_length = 1;
        if (c == '\\') {
            if (at >= end)
                break;
            const unsigned char escape = (unsigned char)*at++;
            switch (escape) {
            case '"': decoded[0] = '"'; break;
            case '\\': decoded[0] = '\\'; break;
            case '/': decoded[0] = '/'; break;
            case 'b': decoded[0] = '\b'; break;
            case 'f': decoded[0] = '\f'; break;
            case 'n': decoded[0] = '\n'; break;
            case 'r': decoded[0] = '\r'; break;
            case 't': decoded[0] = '\t'; break;
            case 'u': {
                if (end - at < 4)
                    goto fail;
                unsigned codepoint = 0;
                for (int i = 0; i < 4; ++i) {
                    const int digit = storage_hex((unsigned char)at[i]);
                    if (digit < 0)
                        goto fail;
                    codepoint = codepoint * 16 + (unsigned)digit;
                }
                at += 4;
                if (codepoint >= 0xd800 && codepoint <= 0xdbff && end - at >= 6 &&
                    at[0] == '\\' && at[1] == 'u') {
                    unsigned low = 0;
                    bool valid = true;
                    for (int i = 0; i < 4; ++i) {
                        const int digit = storage_hex((unsigned char)at[2 + i]);
                        if (digit < 0) {
                            valid = false;
                            break;
                        }
                        low = low * 16 + (unsigned)digit;
                    }
                    if (valid && low >= 0xdc00 && low <= 0xdfff) {
                        codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (low - 0xdc00);
                        at += 6;
                    }
                }
                decoded_length = storage_utf8(decoded, codepoint);
                break;
            }
            default:
                goto fail;
            }
        } else {
            decoded[0] = (char)c;
        }
        if (used + decoded_length + 1 > capacity) {
            while (used + decoded_length + 1 > capacity)
                capacity *= 2;
            char *grown = realloc(text, capacity);
            if (!grown)
                goto fail;
            text = grown;
        }
        memcpy(text + used, decoded, decoded_length);
        used += decoded_length;
    }
fail:
    free(text);
    return false;
}

static void storage_load(struct browser_storage *storage)
{
    FILE *file = fopen(storage->path, "rb");
    if (!file)
        return;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return;
    }
    const long size = ftell(file);
    if (size <= 0 || size > STORAGE_LOAD_LIMIT || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return;
    }
    char *data = malloc((size_t)size + 1);
    if (!data) {
        fclose(file);
        return;
    }
    const size_t read = fread(data, 1, (size_t)size, file);
    fclose(file);
    data[read] = 0;
    const char *end = data + read;
    const char *entries = strstr(data, "\"entries\"");
    if (entries) {
        const char *at = storage_skip_space(entries + 9, end);
        if (at < end && *at == ':')
            at = storage_skip_space(at + 1, end);
        if (at < end && *at == '[') {
            ++at;
            for (;;) {
                at = storage_skip_space(at, end);
                while (at < end && *at == ',')
                    at = storage_skip_space(at + 1, end);
                if (at >= end || *at != '[')
                    break;
                ++at;
                char *key = NULL, *value = NULL;
                if (!storage_parse_string(&at, end, &key))
                    break;
                at = storage_skip_space(at, end);
                if (at >= end || *at != ',') {
                    free(key);
                    break;
                }
                ++at;
                if (!storage_parse_string(&at, end, &value)) {
                    free(key);
                    break;
                }
                at = storage_skip_space(at, end);
                if (at >= end || *at != ']') {
                    free(key);
                    free(value);
                    break;
                }
                ++at;
                const int status = storage_put(storage, key, value, false);
                free(key);
                free(value);
                if (status == 2)
                    break;
            }
        }
    }
    free(data);
    storage->dirty = false;
}

static bool storage_json_write(FILE *file, const char *text)
{
    if (fputc('"', file) == EOF)
        return false;
    for (const unsigned char *at = (const unsigned char *)text; *at; ++at) {
        switch (*at) {
        case '"': if (fputs("\\\"", file) < 0) return false; break;
        case '\\': if (fputs("\\\\", file) < 0) return false; break;
        case '\b': if (fputs("\\b", file) < 0) return false; break;
        case '\f': if (fputs("\\f", file) < 0) return false; break;
        case '\n': if (fputs("\\n", file) < 0) return false; break;
        case '\r': if (fputs("\\r", file) < 0) return false; break;
        case '\t': if (fputs("\\t", file) < 0) return false; break;
        default:
            if (*at < 0x20) {
                if (fprintf(file, "\\u%04x", *at) < 0)
                    return false;
            } else if (fputc(*at, file) == EOF) {
                return false;
            }
        }
    }
    return fputc('"', file) != EOF;
}

static int storage_order(const void *left, const void *right)
{
    const struct storage_item *a = *(const struct storage_item *const *)left;
    const struct storage_item *b = *(const struct storage_item *const *)right;
    if (a->used < b->used)
        return -1;
    if (a->used > b->used)
        return 1;
    return 0;
}

static bool storage_save(struct browser_storage *storage, unsigned long long *elapsed, size_t *bytes)
{
    const unsigned long long started = storage_ms();
    FILE *file = fopen(storage->path, "wb");
    if (!file) {
        storage->disabled = true;
        storage_log("storage: disabled reason=fs");
        return false;
    }
    struct storage_item **order = malloc((storage->count ? storage->count : 1) * sizeof(*order));
    if (!order) {
        fclose(file);
        storage->disabled = true;
        storage_log("storage: disabled reason=fs");
        return false;
    }
    for (size_t i = 0; i < storage->count; ++i)
        order[i] = &storage->items[i];
    qsort(order, storage->count, sizeof(*order), storage_order);
    bool ok = fputs("{\"version\":1,\"origin\":", file) >= 0;
    if (ok)
        ok = storage_json_write(file, storage->origin);
    if (ok)
        ok = fputs(",\"entries\":[", file) >= 0;
    for (size_t i = 0; ok && i < storage->count; ++i) {
        if (i && fputc(',', file) == EOF)
            ok = false;
        if (ok && fputc('[', file) == EOF)
            ok = false;
        if (ok)
            ok = storage_json_write(file, order[i]->key);
        if (ok && fputc(',', file) == EOF)
            ok = false;
        if (ok)
            ok = storage_json_write(file, order[i]->value);
        if (ok && fputc(']', file) == EOF)
            ok = false;
    }
    if (ok && fputs("]}\n", file) < 0)
        ok = false;
    const long written = ftell(file);
    if (fclose(file) != 0)
        ok = false;
    free(order);
    *elapsed = storage_ms() - started;
    *bytes = written > 0 ? (size_t)written : 0;
    if (!ok) {
        storage->disabled = true;
        storage_log("storage: disabled reason=fs");
        return false;
    }
    storage->dirty = false;
    return true;
}

struct browser_storage *browser_storage_open(const char *address, bool persistent)
{
    struct browser_storage *storage = calloc(1, sizeof(*storage));
    if (!storage)
        return NULL;
    storage->persistent = persistent;
    char filename[STORAGE_ORIGIN + 8];
    storage_origin(address, storage->origin, sizeof(storage->origin), filename, sizeof(filename));
    if (!persistent)
        return storage;
    /* A8: выбранный пользователем накопитель. Если конфигурация ещё не
     * инициализирована (host-тесты), работает прежний HDD/USB-поиск. */
    const char *chosen = storage_device_data_dir();
    const bool chosen_device = chosen && *chosen;
    if (chosen_device) {
        char base[STORAGE_PATH];
        snprintf(base, sizeof(base), "%s", chosen);
        size_t length = strlen(base);
        while (length > 1 && base[length - 1] == '/')
            base[--length] = 0;
        (void)storage_mkdir(base);
        char directory[STORAGE_PATH];
        snprintf(directory, sizeof(directory), "%sls", chosen);
        if (storage_mkdir(directory)) {
            snprintf(storage->path, sizeof(storage->path), "%s/%s", directory, filename);
            FILE *probe = fopen(storage->path, "ab");
            if (probe)
                fclose(probe);
            else
                storage->path[0] = 0;
        }
    }
    if (!chosen_device && !storage->path[0]) {
        static const char *const bases[2] = { "hdd:/TrickWeb360", "usb:/TrickWeb360" };
        for (int i = 0; i < 2; ++i) {
            /* На хосте "hdd:" — обычный каталог в текущем каталоге; на
             * приставке это корень диска, его создание не требуется. */
            char root[STORAGE_PATH];
            const char *separator = strstr(bases[i], ":/");
            if (separator && (size_t)(separator - bases[i]) + 2 < sizeof(root)) {
                const size_t root_length = (size_t)(separator - bases[i]) + 1;
                memcpy(root, bases[i], root_length);
                root[root_length] = 0;
                (void)storage_mkdir(root);
            }
            char directory[STORAGE_PATH];
            snprintf(directory, sizeof(directory), "%s/ls", bases[i]);
            if (!storage_mkdir(bases[i]) || !storage_mkdir(directory))
                continue;
            snprintf(storage->path, sizeof(storage->path), "%s/%s", directory, filename);
            FILE *probe = fopen(storage->path, "ab");
            if (!probe)
                continue;
            fclose(probe);
            break;
        }
    }
    if (!storage->path[0]) {
        storage->disabled = true;
        storage_log("storage: disabled reason=fs");
        return storage;
    }
    storage_load(storage);
    return storage;
}

void browser_storage_close(struct browser_storage *storage)
{
    if (!storage)
        return;
    if (storage->persistent && !storage->disabled) {
        unsigned long long elapsed = 0;
        size_t bytes = 0;
        bool ok = true;
        struct stat status;
        const bool exists = stat(storage->path, &status) == 0 && status.st_size > 0;
        if (storage->dirty || !exists)
            ok = storage_save(storage, &elapsed, &bytes);
        else
            bytes = (size_t)status.st_size;
        if (ok)
            storage_log("storage: origin=%s ls=%zu bytes=%zu flush=%llums",
                        storage->origin, storage->count, bytes, elapsed);
    }
    storage_free_items(storage);
    free(storage);
}

size_t browser_storage_count(const struct browser_storage *storage)
{
    return storage ? storage->count : 0;
}

const char *browser_storage_key(const struct browser_storage *storage, size_t index)
{
    if (!storage || index >= storage->count)
        return NULL;
    return storage->items[index].key;
}

const char *browser_storage_get(struct browser_storage *storage, const char *key)
{
    if (!storage || storage->disabled || !key)
        return NULL;
    const size_t index = storage_find(storage, key);
    if (index == (size_t)-1)
        return NULL;
    storage->items[index].used = ++storage->clock;
    if (storage->persistent)
        storage->dirty = true;
    return storage->items[index].value;
}

int browser_storage_set(struct browser_storage *storage, const char *key, const char *value)
{
    if (!storage)
        return 2;
    return storage_put(storage, key ? key : "", value ? value : "", true);
}

void browser_storage_remove(struct browser_storage *storage, const char *key)
{
    if (!storage || storage->disabled || !key)
        return;
    const size_t index = storage_find(storage, key);
    if (index == (size_t)-1)
        return;
    storage_remove_at(storage, index);
    storage->dirty = true;
}

void browser_storage_clear(struct browser_storage *storage)
{
    if (!storage || storage->disabled)
        return;
    if (storage->count)
        storage->dirty = true;
    storage_free_items(storage);
}

bool browser_storage_disabled(const struct browser_storage *storage)
{
    return !storage || storage->disabled;
}
