import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
state = {'text': ''}

def open_file(name, tag):
    pc = NATIVE / name
    bak = pc.with_suffix(pc.suffix + '.bak-' + tag + '-' + ts)
    shutil.copy(pc, bak)
    print('backup:', bak.name)
    state['path'] = pc
    state['text'] = pc.read_text(encoding='utf-8')
    return pc

def sub(label, old, new):
    text = state['text']
    n = text.count(old)
    if n != 1:
        print(f'FAIL [{label}]: найдено {n}')
        sys.exit(1)
    state['text'] = text.replace(old, new, 1)
    print('ok:', label)

def save():
    state['path'].write_text(state['text'], encoding='utf-8')

# ══════════════════════════════ markup_prune.h ══════════════════════════════
open_file('markup_prune.h', 'csssanitize')
sub('header decl',
    '''char *markup_prune(const char *html, size_t length, size_t *out_size,
                   struct markup_prune_stats *stats, bool drop_scripts);''',
    '''char *markup_prune(const char *html, size_t length, size_t *out_size,
                   struct markup_prune_stats *stats, bool drop_scripts);

/* Test71: CSS-полифиллы, которые litehtml всё равно не понимает, стоят ему
 * кратных секунд парса.  На MDN один файл styles-global.css поднимал
 * layout: parse ms со 120 до 870 мс (на Xenon это ×22 — ~16 с на один файл):
 * внутри @supports сидят правила вида `:root * { --color-…: var(…) }`,
 * которые движок применяет к каждому узлу.  Санитайзер выбрасывает @supports
 * целиком и объявления --переменных, а @layer/@container/@scope разворачивает,
 * оставляя их содержимое обычными правилами.  Возвращает новый буфер (malloc)
 * и его размер либо NULL, если менять почти нечего. */
char *markup_css_sanitize(const char *css, size_t length, size_t *out_size);''')
save()

# ══════════════════════════════ markup_prune.c ══════════════════════════════
open_file('markup_prune.c', 'csssanitize')
sub('stdio include',
    '''#include <ctype.h>''',
    '''#include <ctype.h>
#include <stdio.h>''')

IMPL = r'''/* ════════════════════════ Test71: санитайзер CSS ════════════════════════ */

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

char *markup_css_sanitize(const char *css, size_t length, size_t *out_size)
{
    if (!css || length < 64)
        return NULL;
    const char *marker = strstr(css, "@supports");
    const char *marker2 = strstr(css, "@layer");
    const char *marker3 = strstr(css, "--");
    if (!marker && !marker2 && !marker3)
        return NULL;
    char *work = malloc(length + 1);
    if (!work)
        return NULL;
    memcpy(work, css, length);
    work[length] = 0;
    size_t size = length;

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

'''
anchor = '/* Test69: 20-45 % байт современных страниц'
sub('impl inserted', anchor, IMPL + anchor)
save()

# ════════════════════════ layout_litehtml.cpp ════════════════════════
open_file('layout_litehtml.cpp', 'csssanitize')
sub('include markup_prune',
    '''#include "stb_truetype.h"''',
    '''#include "stb_truetype.h"
#include "markup_prune.h"''')

sub('sanitize in import_css',
    '''        if (css && size && size <= 256 * 1024) {
            // Count only stylesheets that were actually applied.
            ++stylesheet_count;
            css_bytes += size;
            css_base = absolute;
            text.assign(css.get(), size);''',
    '''        if (css && size && size <= 256 * 1024) {
            // Count only stylesheets that were actually applied.
            ++stylesheet_count;
            css_bytes += size;
            css_base = absolute;
            /* Test71: см. markup_css_sanitize — полифиллы @supports/:root * с
             * --переменными умножали время парса на MDN в 7 раз. */
            size_t clean_size = 0;
            char *cleaned = markup_css_sanitize(css.get(), size, &clean_size);
            if (cleaned) {
                text.assign(cleaned, clean_size);
                std::free(cleaned);
            } else {
                text.assign(css.get(), size);
            }''')
save()
print('DONE')
