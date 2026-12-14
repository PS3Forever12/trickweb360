import re, sys
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
src = NATIVE / 'html_preprocess.c'
c = src.read_text(encoding='utf-8')

start = c.index('/* Test69: 20-45 % байт современных страниц')
end = c.index('static lxb_status_t append_output(')
pruner = c[start:end]
c = c[:start] + c[end:]

header = '''#ifndef XB360_MARKUP_PRUNE_H
#define XB360_MARKUP_PRUNE_H

#include <stdbool.h>
#include <stddef.h>

struct markup_prune_stats {
    unsigned scripts;
    unsigned comments;
    unsigned attributes;
};

/* Вырезает из разметки то, что рендер никогда не увидит: <script>/<noscript>/
 * <template>, комментарии, on*/aria-/data-атрибуты и пустые пробелы между
 * тегами.  Возвращает new-буфер (malloc) и его размер, либо NULL, если чистка
 * не возможна/не выгодна.  Вызывающий отвечает за free(). */
char *markup_prune(const char *html, size_t length, size_t *out_size,
                   struct markup_prune_stats *stats, bool drop_scripts);

#endif
'''
(NATIVE / 'markup_prune.h').write_text(header, encoding='utf-8')

body = pruner
# переименовываем входные точки и убираем зависимость от struct html_prepass
body = body.replace('struct html_prepass *prepass, bool drop_scripts',
                    'struct markup_prune_stats *stats, bool drop_scripts')
body = body.replace('prepass->pruned_comments', 'stats->comments')
body = body.replace('prepass->pruned_scripts', 'stats->scripts')
body = body.replace('prepass->pruned_attrs', 'stats->attributes')
body = body.replace('static char *prune_markup(', 'char *markup_prune(')
impl = '#include "markup_prune.h"\n\n#include <ctype.h>\n#include <stdlib.h>\n#include <string.h>\n#include <strings.h>\n\n' + body

(NATIVE / 'markup_prune.c').write_text(impl, encoding='utf-8')

# вызов из html_preprocess.c
old_call = '''    const char *source = html;
    size_t source_length = length;
    char *pruned = NULL;
    size_t pruned_length = 0;
    bool drop_scripts = length >= 256 * 1024;
    if (length >= 64 * 1024) {
        pruned = prune_markup(html, length, &pruned_length, prepass, drop_scripts);
        if (pruned && pruned_length + 4096 < length) {
            source = pruned;
            source_length = pruned_length;
            prepass->pruned_bytes = length - pruned_length;
        } else {
            free(pruned);
            pruned = NULL;
        }
    }'''
new_call = '''    const char *source = html;
    size_t source_length = length;
    char *pruned = NULL;
    size_t pruned_length = 0;
    bool drop_scripts = length >= 256 * 1024;
    if (length >= 64 * 1024) {
        struct markup_prune_stats stats = {0};
        pruned = markup_prune(html, length, &pruned_length, &stats, drop_scripts);
        prepass->pruned_scripts = stats.scripts;
        prepass->pruned_comments = stats.comments;
        prepass->pruned_attrs = stats.attributes;
        if (pruned && pruned_length + 4096 < length) {
            source = pruned;
            source_length = pruned_length;
            prepass->pruned_bytes = length - pruned_length;
        } else {
            free(pruned);
            pruned = NULL;
        }
    }'''
assert c.count(old_call) == 1
c = c.replace(old_call, new_call, 1)
c = c.replace('#include "html_preprocess.h"', '#include "html_preprocess.h"\n#include "markup_prune.h"', 1)
src.write_text(c, encoding='utf-8')
print('markup_prune.c/h созданы, html_preprocess.c обновлён')
