/* SPDX-License-Identifier: GPL-2.0-only */
#include "markup_prune.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ════════════════════════ Test71: санитайзер CSS ════════════════════════ */

static size_t css_block_end(const char *text, size_t length, size_t at)
{
    size_t brace = at;
    while (brace < length && text[brace] != '{')
        ++brace;
    if (brace >= length)
        return length;
    size_t depth = 1, k = brace + 1;
    while (k < length && depth) {
        if (text[k] == '{')
            ++depth;
        else if (text[k] == '}')
            --depth;
        ++k;
    }
    return k;
}

static bool css_at_here(const char *text, size_t length, size_t at, const char *name)
{
    size_t want = strlen(name);
    if (at + want > length || memcmp(text + at, name, want))
        return false;
    char next = at + want < length ? text[at + want] : ';';
    return next == ' ' || next == '\t' || next == '\n' || next == '\r' || next == '{' || next == ';';
}

/* drop_contents = true: выбросить блок целиком; false: развернуть (содержимое
 * остаётся правилами верхнего уровня).  text — изменяемый буфер с нулём на конце. */
static void css_transform_at(char *text, size_t *length, const char *name, bool drop_contents)
{
    size_t size = *length, out = 0, at = 0;
    while (at < size) {
        if (text[at] == '@' && css_at_here(text, size, at + 1, name)) {
            size_t end = css_block_end(text, size, at);
            if (drop_contents) {
                at = end;
                continue;
            }
            size_t brace = at;
            while (brace < size && text[brace] != '{')
                ++brace;
            if (brace >= size) {
                at = end;
                continue;
            }
            memcpy(text + out, text + at, brace - at);
            out += brace - at;
            text[out++] = ' ';
            size_t inner = end - brace - 2;          /* без '{' и '}' */
            memmove(text + out, text + brace + 1, inner);
            out += inner;
            text[out++] = ' ';
            at = end;
            continue;
        }
        text[out++] = text[at++];
    }
    text[out] = 0;
    *length = out;
}

/* Объявления `--имя: значение;` litehtml не вычисляет, но правила с ними
 * перебирают всё дерево. */
static void css_strip_custom_properties(char *text, size_t *length)
{
    size_t size = *length, out = 0, at = 0;
    while (at < size) {
        bool start = text[at] == '-' && at + 1 < size && text[at + 1] == '-';
        if (start) {
            char before = out ? text[out - 1] : ';';
            if (before == '{' || before == ';' || isspace((unsigned char)before)) {
                while (out && isspace((unsigned char)text[out - 1]))
                    --out;
                size_t end = at;
                while (end < size && text[end] != ';' && text[end] != '}')
                    ++end;
                at = end < size && text[end] == ';' ? end + 1 : end;
                continue;
            }
        }
        text[out++] = text[at++];
    }
    text[out] = 0;
    *length = out;
}


/* Test73: блоки @media print на экране не рендерятся никогда, но litehtml их
 * парсит и применяет к дереву.  Консервативно удаляем только те, где запрос
 * начинается с "print" (или "only print") и не содержит screen/all через
 * запятую — смешанные списки не трогаем. */
static void css_drop_media_print(char *text, size_t *length)
{
    size_t size = *length, out = 0, at = 0;
    while (at < size) {
        if (text[at] == '@' && css_at_here(text, size, at + 1, "media")) {
            size_t brace = at;
            while (brace < size && text[brace] != '{' && text[brace] != ';')
                ++brace;
            if (brace < size && text[brace] == '{') {
                /* прелюдия между "@media" и '{' */
                const char *p = text + at + 6, *endp = text + brace;
                while (p < endp && isspace((unsigned char)*p))
                    ++p;
                if (endp - p >= 5 && !strncmp(p, "only", 4) &&
                    (p[4] == ' ' || p[4] == '\t')) {
                    p += 4;
                    while (p < endp && isspace((unsigned char)*p))
                        ++p;
                }
                bool is_print = endp - p >= 5 && !strncmp(p, "print", 5) &&
                    (p + 5 == endp || isspace((unsigned char)p[5]) || p[5] == '(' || p[5] == ',');
                bool has_screen = false;
                if (is_print) {
                    /* смешанный список «print, screen …» не трогаем целиком */
                    const char *q = p;
                    while ((q = strstr(q, "screen")) && q < endp) {
                        has_screen = true;
                        break;
                    }
                }
                if (is_print && !has_screen) {
                    at = css_block_end(text, size, at);
                    continue;
                }
            }
        }
        text[out++] = text[at++];
    }
    text[out] = 0;
    *length = out;
}

/* Test74: ЗАПРЕТЕ АСана поймал здесь heap-buffer-overflow.  Буфер css приходит
 * из css-загрузчика (layout_litehtml.cpp: load()) размером ровно size байт,
 * без завершающего 0.  Четыре strstr ниже сканируют его как C-строку: если
 * маркер не найден (или найден у самого конца), скан читает за концом кучи.
 * На x86 это «невидно» (попадаем в соседний блок), на Xenon — фатал: Wikipedia
 * с её 207 916-байтовым load.php падала ровно здесь, до первой картинки.
 * Поэтому сканируем только NUL-терминированную копию. */
char *markup_css_sanitize(const char *css, size_t length, size_t *out_size)
{
    if (!css || length < 64)
        return NULL;
    /* Проверять «css[length] == 0» нельзя — это ровно тот же выход за границу.
     * Ищем терминатор в границах: memchr гарантированно остановится на length.
     * Встроенный 0 встречаем так же: копия терминируется по первому NUL, как и
     * прежде, — за пределы буфера при этом ничего не читается. */
    const char *scan = css;
    char *terminated = NULL;
    if (!memchr(css, 0, length)) {
        terminated = malloc(length + 1);
        if (!terminated)
            return NULL;
        memcpy(terminated, css, length);
        terminated[length] = 0;
        scan = terminated;
    }
    const char *marker = strstr(scan, "@supports");
    const char *marker2 = strstr(scan, "@layer");
    const char *marker3 = strstr(scan, "--");
    const char *marker4 = strstr(scan, "@media print");
    if (!marker && !marker2 && !marker3 && !marker4) {
        free(terminated);
        return NULL;
    }
    free(terminated);
    char *work = malloc(length + 1);
    if (!work)
        return NULL;
    memcpy(work, css, length);
    work[length] = 0;
    size_t size = length;

    css_drop_media_print(work, &size);

    static const char *const dropped[] = {
        "@supports", "@property", "@counter-style", "@keyframes",
        "@font-palette-values", "@font-feature-values"
    };
    static const char *const unwrapped[] = { "@layer", "@container", "@scope" };
    for (size_t i = 0; i < sizeof(dropped) / sizeof(*dropped); ++i) {
        /* имена без '@' — css_transform_at сам проверяет '@' перед именем */
        css_transform_at(work, &size, dropped[i] + 1, true);
    }
    for (size_t i = 0; i < sizeof(unwrapped) / sizeof(*unwrapped); ++i)
        css_transform_at(work, &size, unwrapped[i] + 1, false);
    css_strip_custom_properties(work, &size);

    /* Странная защита: если съедено больше 7/8 файла, вероятно мы что-то
     * спутали — оставляем исходный текст, но без @supports. */
    if (size < length / 8) {
        memcpy(work, css, length);
        work[length] = 0;
        size = length;
        css_transform_at(work, &size, "supports", true);
    }
    if (size + 1024 >= length) {
        free(work);
        return NULL;
    }
    *out_size = size;
    return work;
}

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
    /* Пробелы значимы только здесь: в HTML <code>/<kbd>/<samp> whitespace не
     * сохраняют, а <pre>/<textarea> сохраняют, <style> — raw text. */
    static const char *const kept[] = {"pre", "textarea", "style"};
    for (size_t i = 0; i < sizeof(kept) / sizeof(*kept); ++i)
        if (token_equals(name, length, kept[i]))
            return true;
    return false;
}

/* Открывает ли тег зону, где текст нельзя трогать?  Копируем имя, чтобы
 * закрывающий тег сопоставлялся с конкретным открытым. */
static bool verbatim_push(char stack[8][12], int *depth, const char *name, size_t length)
{
    if (!verbatim_element(name, length) || length >= 12 || *depth >= 8)
        return false;
    memcpy(stack[*depth], name, length);
    stack[*depth][length] = 0;
    ++*depth;
    return true;
}

/* </pre> закрывает и незакрытые вложенные <code>/<span> внутри него. */
static void verbatim_pop(char stack[8][12], int *depth, const char *name, size_t length)
{
    if (!*depth)
        return;
    while (*depth > 0 &&
           !token_equals_token(name, length, stack[*depth - 1], strlen(stack[*depth - 1])))
        --*depth;
    if (*depth > 0)
        --*depth;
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
        return true;                                   /* onclick=… — значения огромные, JS всё равно не исполняется */
    if (length > 5 && !strncasecmp(name, "data-", 5))
        return !data_attribute_wanted(name, length);   /* data-* бывают мегабайтными JSON-блобами */
    /* aria-*, slot, part, role, tabindex, popover, inert, contenteditable БОЛЬШЕ не
     * вырезаются: на них висят селекторы состояний современных сайтов. Пример из
     * практики (Test78/80): правило MDN
     *   mdn-dropdown:not([loaded],:focus-within) [slot=dropdown]{display:none}
     * не совпадало, потому что атрибут slot стирался до парсера, и скрытая панель
     * (а в вики — оглавление) разворачивалась на весь экран и наезжала на текст. */
    static const char *const junk[] = {
        "fetchpriority", "decoding", "integrity", "crossorigin",
        "referrerpolicy", "enterkeyhint", "inputmode", "autocapitalize",
        "autocorrect", "autocomplete", "autofocus",
        "draggable", "spellcheck", "itemscope", "itemtype", "itemprop",
        "nonce", "ping", "writingsuggestions",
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
    /* Test71: <pre><code>…</code>…</pre> раньше снимал единственный флаг на
     * </code>, и остаток блока терял переносы строк.  Держим стек открытых
     * verbatim-тегов. */
    char verbatim_stack[8][12];
    int verbatim_depth = 0;
    memset(verbatim_stack, 0, sizeof(verbatim_stack));
    while (at < length) {
        if (html[at] != '<') {
            if (written + 2 > capacity)
                goto overflow;
            char c = html[at];
            if (verbatim_depth) {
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
            verbatim_pop(verbatim_stack, &verbatim_depth, html + name_at, name_length);
            memcpy(out + written, html + at, end);
            written += end;
            at += end;
            continue;
        }
        if (!verbatim_depth && drop_scripts && invisible_element(html + name_at, name_length)) {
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
        if (verbatim_depth) {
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
        verbatim_push(verbatim_stack, &verbatim_depth, html + name_at, name_length);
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

