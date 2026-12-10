#ifndef XB360_MARKUP_PRUNE_H
#define XB360_MARKUP_PRUNE_H

#include <stdbool.h>
#include <stddef.h>

struct markup_prune_stats {
    unsigned scripts;
    unsigned comments;
    unsigned attributes;
};

/* Вырезает из разметки то, что рендер никогда не увидит: теги script/noscript/
 * template, комментарии, обработчики on-*, aria- и data-атрибуты и пустые
 * пробелы между тегами.  Возвращает буфер (malloc) и его размер, либо NULL,
 * если чистка невозможна/не выгодна.  Память освобождает вызывающий. */
char *markup_prune(const char *html, size_t length, size_t *out_size,
                   struct markup_prune_stats *stats, bool drop_scripts);

#endif
