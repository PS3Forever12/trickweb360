#include "markup_prune.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Test69: 20-45 % байт современных страниц layout никогда не увидит: <script>,
 * комментарии, on-атрибуты, aria-/data-атрибуты и пустые пробелы.  Всё это
 * вырезается ДО парсинга, поэтому выигрыш получают оба парсера: и lexbor
 * (prepass), и litehtml (layout: parse) — на консоли это те самые 6-13 с.
 * Внутри <pre>/<textarea>/<style> текст остаётся как есть. */

static size_t token_length(const char *text, size_t length)
{
    size_t at = 0;
    while (at < length) {
        char c = text[at];
        if (isspace((unsigned char)c) || c == '=' || c == '>' || c == '/')
            break;
        ++at;
    }
    return at;
}

static bool token_equals(const char *text, size_t length, const char *word)
{
    size_t want = strlen(word);
    return length == want && !strncasecmp(text, word, want);
}

/* Сравнение двух имён тегов, оба — без терминатора (word указывает в буфер). */
static bool token_equals_token(const char *left, size_t left_length,
                               const char *right, size_t right_length)
{
    return left_length == right_length && !strncasecmp(left, right, left_length);
}

static bool invisible_element(const char *name, size_t length)
{
    static const char *const hidden[] = {"script", "noscript", "template"};
    for (size_t i = 0; i < sizeof(hidden) / sizeof(*hidden); ++i)
        if (token_equals(name, length, hidden[i]))
            return true;
    return false;
}

static bool verbatim_element(const char *name, size_t length)
{
    /* Пробелы значимы только здесь: в HTML <code>/<kbd>/<samp> whitespace
     * не сохраняют, а <pre>/<textarea> — сохраняют.  <style> — raw text. */
    static const char *const kept[] = {"pre", "textarea", "style"};
    for (size_t i = 0; i < sizeof(kept) / sizeof(*kept); ++i)
        if (token_equals(name, length, kept[i]))
            return true;
    return false;
}

static bool data_attribute_wanted(const char *name, size_t length)
{
    static const char *const wanted[] = {
        "data-src", "data-srcset", "data-original", "data-lazy-src", "data-lazy",
        "data-xbw-node", "data-id", "data-hid"
    };
    for (size_t i = 0; i < sizeof(wanted) / sizeof(*wanted); ++i)
        if (token_equals(name, length, wanted[i]))
            return true;
    return false;
}

static bool attribute_dropped(const char *name, size_t length)
{
    if (length > 2 && tolower((unsigned char)name[0]) == 'o' && tolower((unsigned char)name[1]) == 'n')
        return true;                                   /* onclick=… */
    if (length > 5 && !strncasecmp(name, "aria-", 5))
        return true;
    if (length > 5 && !strncasecmp(name, "data-", 5))
        return !data_attribute_wanted(name, length);
    static const char *const junk[] = {
        "fetchpriority", "decoding", "loading", "integrity", "crossorigin",
        "referrerpolicy", "tabindex", "translate", "role", "slot", "part",
        "popover", "inert", "enterkeyhint", "inputmode", "autocapitalize",
        "autocorrect", "autocomplete", "autofocus", "contenteditable",
        "draggable", "spellcheck", "itemscope", "itemtype", "itemprop",
        "exportparts", "nonce", "ping", "popovertarget", "writingsuggestions",
        "onerror", "onload"
    };
    for (size_t i = 0; i < sizeof(junk) / sizeof(*junk); ++i)
        if (token_equals(name, length, junk[i]))
            return true;
    return false;
}

/* Длина тега, начинающегося в text[0] == '<', с учётом кавычек. */
static size_t tag_length_to_close(const char *text, size_t length)
{
    char quote = 0;
    for (size_t at = 1; at < length; ++at) {
        char c = text[at];
        if (quote) {
            if (c == quote)
                quote = 0;
        } else if (c == '"' || c == '\'')
            quote = c;
        else if (c == '>')
            return at + 1;
    }
    return length;
}

/* Переписывает тег без лишних атрибутов.  Возвращает (size_t)-1, если не
 * помещается — вызывающий тогда оставляет исходный фрагмент. */
static size_t copy_tag(const char *tag, size_t length, char *out, size_t capacity,
                       unsigned *dropped)
{
    size_t at = 1, written = 0;
    size_t name = token_length(tag + at, length - at);
    if (!name || name + 2 > capacity)
        return (size_t)-1;
    memcpy(out, tag, name + 1);
    written = name + 1;
    at += name;
    while (at < length) {
        while (at < length && isspace((unsigned char)tag[at]))
            ++at;
        if (at >= length)
            return (size_t)-1;
        if (tag[at] == '>') {
            if (written + 1 > capacity)
                return (size_t)-1;
            out[written++] = '>';
            out[written] = 0;
            return written;
        }
        if (tag[at] == '/' && at + 1 < length && tag[at + 1] == '>') {
            if (written + 3 > capacity)
                return (size_t)-1;
            out[written++] = ' ';
            out[written++] = '/';
            out[written++] = '>';
            out[written] = 0;
            return written;
        }
        size_t token = token_length(tag + at, length - at);
        if (!token) {                       /* символ вне имени атрибута */
            if (written + 2 > capacity)
                return (size_t)-1;
            out[written++] = tag[at++];
            continue;
        }
        size_t name_end = at + token;
        size_t value_end = name_end;
        size_t probe = name_end;
        while (probe < length && isspace((unsigned char)tag[probe]))
            ++probe;
        if (probe < length && tag[probe] == '=') {
            ++probe;
            while (probe < length && isspace((unsigned char)tag[probe]))
                ++probe;
            if (probe < length && (tag[probe] == '"' || tag[probe] == '\'')) {
                char quote = tag[probe++];
                value_end = probe;
                while (value_end < length && tag[value_end] != quote)
                    ++value_end;
                if (value_end < length)
                    ++value_end;
            } else {
                value_end = probe + token_length(tag + probe, length - probe);
            }
        }
        if (attribute_dropped(tag + at, token)) {
            ++*dropped;
            at = value_end;
            continue;
        }
        size_t need = (value_end > name_end ? value_end : name_end) - at + 2;
        if (written + need > capacity)
            return (size_t)-1;
        if (written && out[written - 1] != ' ')
            out[written++] = ' ';
        memcpy(out + written, tag + at, (value_end > name_end ? value_end : name_end) - at);
        written += (value_end > name_end ? value_end : name_end) - at;
        at = value_end;
    }
    return (size_t)-1;
}

char *markup_prune(const char *html, size_t length, size_t *out_size,
                          struct markup_prune_stats *stats, bool drop_scripts)
{
    size_t capacity = length + 4096;
    char *out = malloc(capacity);
    if (!out)
        return NULL;
    size_t written = 0, at = 0;
    bool verbatim = false;
    while (at < length) {
        if (html[at] != '<') {
            if (written + 2 > capacity)
                goto overflow;
            char c = html[at];
            if (verbatim) {
                out[written++] = c;
                ++at;
                continue;
            }
            if (isspace((unsigned char)c)) {
                size_t run = 1;
                while (at + run < length && isspace((unsigned char)html[at + run]))
                    ++run;
                out[written++] = ' ';
                at += run;
                continue;
            }
            out[written++] = c;
            ++at;
            continue;
        }
        if (at + 3 < length && !memcmp(html + at, "<!--", 4)) {
            size_t end = at + 4;
            while (end + 3 <= length && memcmp(html + end, "-->", 3))
                ++end;
            at = end + 3 <= length ? end + 3 : length;
            ++stats->comments;
            continue;
        }
        if (at + 1 < length && (html[at + 1] == '!' || html[at + 1] == '?')) {
            size_t end = tag_length_to_close(html + at, length - at);
            if (written + end + 1 > capacity)
                goto overflow;
            memcpy(out + written, html + at, end);
            written += end;
            at += end;
            continue;
        }
        size_t end = tag_length_to_close(html + at, length - at);
        if (end < 2) {
            if (written + 2 > capacity)
                goto overflow;
            out[written++] = html[at++];
            continue;
        }
        bool closing = html[at + 1] == '/';
        size_t name_at = at + (closing ? 2 : 1);
        size_t name_length = token_length(html + name_at, at + end - name_at);
        if (written + end + 1 > capacity)
            goto overflow;
        if (closing) {
            if (verbatim && verbatim_element(html + name_at, name_length))
                verbatim = false;
            memcpy(out + written, html + at, end);
            written += end;
            at += end;
            continue;
        }
        if (!verbatim && drop_scripts && invisible_element(html + name_at, name_length)) {
            size_t cursor = at + end, stop = length;
            while (cursor + name_length + 2 < length) {
                if (html[cursor] == '<' && html[cursor + 1] == '/' &&
                    token_equals_token(html + cursor + 2, name_length,
                                       html + name_at, name_length)) {
                    stop = cursor + tag_length_to_close(html + cursor, length - cursor);
                    break;
                }
                ++cursor;
            }
            at = stop;
            ++stats->scripts;
            continue;
        }
        if (verbatim) {
            memcpy(out + written, html + at, end);
            written += end;
            at += end;
            continue;
        }
        size_t kept = copy_tag(html + at, end, out + written, capacity - written,
                               &stats->attributes);
        if (kept == (size_t)-1) {
            memcpy(out + written, html + at, end);
            written += end;
        } else {
            written += kept;
        }
        verbatim = verbatim_element(html + name_at, name_length);
        at += end;
        continue;
    overflow:
        free(out);
        *out_size = 0;
        return NULL;
    }
    out[written] = 0;
    *out_size = written;
    return out;
}

